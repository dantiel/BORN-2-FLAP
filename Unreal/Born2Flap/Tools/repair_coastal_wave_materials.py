"""Restore the Gerstner-connected curl and wash, without another ocean sheet."""
import ast
import sys
from pathlib import Path
import unreal as u

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from gerstner_hlsl import HEIGHT_INLINE, SHORE_EDGE
from foam_pattern_hlsl import CELLULAR_FOAM

tree = ast.parse((here / 'finish_weather_assets.py').read_text(encoding='utf-8-sig'))
defs = [n for n in tree.body if isinstance(n, (ast.Import, ast.ImportFrom, ast.FunctionDef))]
scope = dict(__file__=str(here / 'finish_weather_assets.py'),
             assets=u.AssetToolsHelpers.get_asset_tools(), lib=u.MaterialEditingLibrary,
             ela=u.EditorAssetLibrary)
exec(compile(ast.Module(body=defs, type_ignores=[]), 'surf_helpers', 'exec'), scope)
node, connect, output, custom = [scope[n] for n in ('node', 'connect', 'output', 'custom')]
code = next(n.value for n in ast.walk(tree) if isinstance(n, ast.Constant)
            and isinstance(n.value, str) and n.value.startswith('float X=WP.x;'))
code = code.replace('float EdgeFade=UV.x;',
                    'float EdgeFade=smoothstep(0.0,0.068,UV.x)*(1.0-smoothstep(0.932,1.0,UV.x));')
code = code.replace('float Collapse=smoothstep(-400.0,1100.0,Front);',
                    'float Collapse=smoothstep(-500.0,350.0,Front);')
code = code.replace('float Shimmer=VC.b*2.0-1.0;','float Shimmer=(VC.b*2.0-1.0)*0.08;')
code = code.replace('float RockH=0.0;', '''
// Band-limited geometry: sub-cell fractal octaves belong in shading, not
// vertices, where they alias into spikes and disconnected paper triangles.
Crest=.60*sin(X*.0027+Wave*2.4+T*.4)*sin(X*.0041-Wave*1.7+T*.6)
     +.28*sin(X*.0091+Wave*.9-T*.5)*sin(X*.0067+Wave*3.3+T*.8)
     +.12*sin(X*.017+Wave*4.1+T*1.1)*sin(X*.021-Wave*2.2-T*1.3);
Claw=.55*sin(X*.0037+Wave*1.9+T*.85)*sin(X*.0071-Wave*3.5-T*1.4)
    +.30*sin(X*.012+Wave*2.7+T*1.6)*sin(X*.017-Wave*4.9-T*2.1)
    +.15*sin(X*.024+Wave*5.3-T*2.6)*sin(X*.029+Wave*1.2+T*3.0);
Jag=BuildUp*(.60*sin(X*.0041+Wave*5.1+T*.7)*sin(X*.0069-Wave*2.3-T*.6)
    +.30*sin(X*.0113+Wave*1.7+T*1.2)*sin(X*.0151-Wave*4.4-T*.9)
    +.10*sin(X*.0217-Wave*2.9+T*1.7)*sin(X*.0289+Wave*5.6-T*1.4));
float RockH=0.0;
''')
code = code.replace('return float4(0.0,Shore+Yoff,finalZ,Alpha);',
                    'if(Kind==1) Alpha*=1-FluidFoamEnabled; return float4(0.0,Shore+Yoff,finalZ,Alpha);')
# The old curl only sampled the first swell and squared the shore falloff.
# Use the complete spectrum and the same single falloff as M_Water.
start = code.index('float ang=radians(WaveDir);')
end = code.index('float finalZ=', start)
code = code[:start] + '''
float3 P=float3(X,Shore+Yoff,0);
float Amp=SwellAmp, WL=SwellLen, CS=SwellSpeed, Sea=SeaState, Dir=WaveDir, WT=T;
''' + HEIGHT_INLINE + '''
float LiquidZ=OceanLevel+max(H*smoothstep(100.0,3000.0,Yoff),-.03*max(0,Yoff));
''' + code[end:]

# The renderer and secondary emitters evaluate this same curl profile.
profile=(here/'surf_profile.hlsl').read_text()
a=code.index('if(Kind==0){'); b=code.index('\nelse{',a)
code=code[:a]+"if(Kind==0){float3 S=Surf.Sample(X,T,float(Wave),V,Strength);Yoff=S.x;Zc=S.y-52+RockH;float3 R=Surf.Runup(X,T,float(Wave));Alpha=EdgeFade*Surf.Coverage(X,T,float(Wave))*smoothstep(0,.1,V)*(1-smoothstep(.95,1,V));}"+code[b:]
code=profile+code

m = scope['material']('M_BreakingSurf')
m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
m.set_editor_property('disable_depth_test', False)
m.set_editor_property('translucency_pass', u.MaterialTranslucencyPass.MTP_BEFORE_DOF)
mpc = u.load_asset('/Game/Shiomori/Materials/MPC_WaterGlobal')
def mp(name): return node(m, 'CollectionParameter', collection=mpc, parameter_name=name)
wp = node(m, 'WorldPosition')
uv = node(m, 'TextureCoordinate')
vc = node(m, 'VertexColor')
rock = node(m, 'TextureObjectParameter', parameter_name='SurfRockTex')
count = node(m, 'ScalarParameter', parameter_name='SurfRockCount', default_value=0)
args = {'WP':wp, 'UV':uv, 'VC':vc, 'T':mp('WaveTime'), 'Strength':mp('ShoreBreakIntensity'),
        'OceanLevel':mp('OceanLevel'), 'WaveDir':mp('PrimaryWaveDirection'), 'SwellAmp':mp('SwellAmplitude'),
        'SwellLen':mp('SwellLength'), 'SwellSpeed':mp('SwellSpeed'), 'SeaState':mp('SeaState'),
        'RockTex':rock, 'RockCount':count,
        'FluidFoamEnabled':node(m,'ScalarParameter',parameter_name='FluidFoamEnabled',default_value=0)}
shape = custom(m, code, args, 4)
xyz = node(m, 'ComponentMask', r=True, g=True, b=True, a=False)
connect(shape, xyz, '')
output(xyz, 'WORLD_POSITION_OFFSET')
alpha = node(m, 'ComponentMask', r=False, g=False, b=False, a=True)
connect(shape, alpha, '')
face = custom(m, '''
float2 q=P.xy*.12+float2(T*.07,-T*.21);
q+=float2(sin(P.y*.0017+T*.13),sin(P.x*.0023-T*.17))*.7;
''' + CELLULAR_FOAM + '''
float crest=smoothstep(0.77,0.96,UV.y);
float white=saturate(lerp(crest*(0.60+0.40*lace),0.08+0.92*lace,VC.r));
white*=1-FluidFoamEnabled;
float3 normal=normalize(cross(ddy(P),ddx(P)));
normal*=normal.z<0?-1:1;
float3 view=normalize(Cam-P);
float fres=pow(1-saturate(abs(dot(normal,view))),4);
float3 water=lerp(float3(0.025,0.17,0.20),float3(0.30,0.53,0.62),0.15+0.7*fres);
float3 color=lerp(water,float3(0.84,0.90,0.92),white);
float opacity=Alpha*lerp(0.82,0.97,white);
return float4(color,saturate(opacity));
''', {'P':wp,'UV':uv,'VC':vc,'T':mp('WaveTime'),
       'Cam':node(m,'CameraPositionWS'),'Alpha':alpha,'FluidFoamEnabled':args['FluidFoamEnabled']},4)
rgb = node(m, 'ComponentMask', r=True, g=True, b=True, a=False)
connect(face,rgb,'')
exposure=node(m,'EyeAdaptation')
divide=node(m,'Divide')
connect(rgb,divide,'A');connect(exposure,divide,'B')
output(divide,'EMISSIVE_COLOR')
opacity=node(m,'ComponentMask',r=False,g=False,b=False,a=True)
connect(face,opacity,'');output(opacity,'OPACITY')
errors=u.MaterialEditingLibrary.recompile_material(m)
assert not errors, errors
assert u.EditorAssetLibrary.save_loaded_asset(m,only_if_is_dirty=False)
u.log('COASTAL_WAVE_MATERIAL_READY')

# Restore the ocean's original material outputs. The density grid now feeds
# the secondary emitter; it is not painted onto the ocean as a tiled overlay.
water=u.load_asset('/Game/Shiomori/Materials/M_Water')
L=u.MaterialEditingLibrary
# Keep nearshore troughs above the analytic seabed (-0.04 * offshore).
# A thin water column avoids exposed terrain triangles when troughs deepen.
for e in L.get_material_expressions(water):
    if isinstance(e,u.MaterialExpressionCustom):
        c=e.get_editor_property('code')
        if 'return float3(Qx,Qy,H);' in c and 'B2F_SHALLOW_TROUGH' not in c:
            c=c.replace('return float3(Qx,Qy,H);','H=max(H,-.03*max(0,P.y+Qy-edge)); // B2F_SHALLOW_TROUGH\nreturn float3(Qx,Qy,H);')
            e.set_editor_property('code',c)
for e in L.get_material_expressions(water):
    if str(e.get_editor_property('desc'))=='B2F_ADVECTED_FOAM':
        names=[str(v.get_editor_property('input_name')) for v in e.get_editor_property('inputs')]
        sources=L.get_inputs_for_material_expression(water,e)
        assert len(names)==len(sources)
        output(sources[names.index('Original')],'EMISSIVE_COLOR')
        output(sources[names.index('Opacity')],'OPACITY')
        e.set_editor_property('desc','B2F_REMOVED_FOAM_OVERLAY')
errors=L.recompile_material(water);assert not errors,errors
assert u.EditorAssetLibrary.save_loaded_asset(water,only_if_is_dirty=False)
u.log('GERSTNER_OCEAN_RESTORED')

# Copy the ocean shading graph, preserving its actual tuned colour, exposure,
# normals and weather inputs. Never maintain a second hard-coded water palette.
# Only geometric displacement and shoreline coverage belong to the curl.
m.set_editor_property('shading_model',water.get_editor_property('shading_model'))
m.set_editor_property('tangent_space_normal',water.get_editor_property('tangent_space_normal'))
copied={}
def copy_node(src):
    if src is None:return None
    key=src.get_path_name()
    if key in copied:return copied[key]
    dst=L.duplicate_material_expression(m,None,src)
    copied[key]=dst
    names=L.get_material_expression_input_names(src)
    inputs=L.get_inputs_for_material_expression(water,src)
    assert len(names)==len(inputs),(src,names,inputs)
    for name,child in zip(names,inputs):
        if child:
            out=L.get_input_node_output_name_for_material_expression(src,child)
            assert L.connect_material_expressions(copy_node(child),out or '',dst,name)
    return dst
for prop_name in ('BASE_COLOR','EMISSIVE_COLOR','NORMAL','ROUGHNESS','SPECULAR','METALLIC'):
    prop=getattr(u.MaterialProperty,'MP_'+prop_name)
    src=L.get_material_property_input_node(water,prop)
    out=L.get_material_property_input_node_output_name(water,prop)
    # Peel off transported foam; attach it once below with the curl's mask.
    if prop_name=='EMISSIVE_COLOR' and src:
        children=L.get_inputs_for_material_expression(water,src)
        film=next((c for c in children if c and str(c.get_editor_property('desc'))=='B2F_SECONDARY_FOAM_FILM'),None)
        if film:
            names=[str(v.get_editor_property('input_name')) for v in film.get_editor_property('inputs')]
            src=L.get_inputs_for_material_expression(water,film)[names.index('Original')]
            out=L.get_input_node_output_name_for_material_expression(film,src)
    if src:assert L.connect_material_property(copy_node(src),out or '',prop)
# The copied ocean normal assumes a height field; the curl can overturn.
# Use its displaced geometric normal, retaining a gentle ocean micro-ripple.
ocean_normal=L.get_material_property_input_node(m,u.MaterialProperty.MP_NORMAL)
curved_normal=custom(m,profile+"""
float wave=round(VC.g*2);
float3 x0=Surf.Sample(P.x-10,T,wave,UV.y,Strength);
float3 x1=Surf.Sample(P.x+10,T,wave,UV.y,Strength);
float3 v0=Surf.Sample(P.x,T,wave,max(0,UV.y-.005),Strength);
float3 v1=Surf.Sample(P.x,T,wave,min(1,UV.y+.005),Strength);
float shoreSlope=.156*cos(P.x*.00030+1.7)+.315*cos(P.x*.00105+4.2)
    +.384*cos(P.x*.0024+.6)+.476*cos(P.x*.0056+2.3)+.585*cos(P.x*.013+5.1);
float2 slope=-OceanNormal.xy/max(.2,abs(OceanNormal.z));
float3 tx=float3(20,x1.x-x0.x+20*shoreSlope,x1.y-x0.y+20*slope.x);
float3 tv=float3(0,v1.x-v0.x,v1.y-v0.y+(v1.x-v0.x)*slope.y);
float3 n=normalize(cross(tv,tx));
// Ocean shading samples the upper hemisphere even on the curled underside.
// Keep reflection normals away from the grazing singularity at the lip.
if(n.z<0)n=-n;
n=normalize(float3(n.xy,max(n.z,.25)));
return normalize(lerp(OceanNormal,n,smoothstep(.04,.40,UV.y)));
""",{'P':wp,'Cam':node(m,'CameraPositionWS'),'UV':uv,'VC':vc,
       'T':mp('WaveTime'),'Strength':mp('ShoreBreakIntensity'),'OceanNormal':ocean_normal},3)
interpolated_normal=node(m,'VertexInterpolator')
connect(curved_normal,interpolated_normal,'')
output(interpolated_normal,'NORMAL')
# The curl is a body of water, not a translucent veil over the beach.
# Keep a narrow blend only where it joins the ocean and at lateral boundaries.
coverage=custom(m,profile+SHORE_EDGE+"""
float wave=round(VC.g*2);
float3 r=Surf.Runup(P.x,T,wave);
float coverage=saturate(Alpha);
// An arriving wash replaces the older receding sheet where they meet.
// This also prevents two layers of secondary foam at the same sand point.
if(r.y>0) for(int w=0;w<3;++w) {
    float3 other=Surf.Runup(P.x,T,float(w));
    if(w!=int(wave) && other.z<r.z) {
        float d=P.y-edge-other.x;
        float overlap=smoothstep(0,140,d)*(1-smoothstep(1200,1400,d))*other.y;
        coverage*=1-overlap;
    }
}
return coverage;
""",{'Alpha':alpha,'P':wp,'VC':vc,'T':mp('WaveTime')},1)
# Absorption grows with optical depth. A shallow run-up film remains clear;
# foam has its own coverage and does not make the entire water sheet opaque.
water_opacity=custom(m,"""
float depth=max(0,SceneDepth-PixelDepth);
return Alpha*(.04+.72*(1-exp(-depth/170)))*smoothstep(0,5,depth);
""",{'Alpha':coverage,'SceneDepth':node(m,'SceneDepth'),'PixelDepth':node(m,'PixelDepth')},1)
output(water_opacity,'OPACITY')

# Feather the original ocean mesh at its fixed shoreline and hand coverage
# to the moving wash instead of drawing two coincident shoreline surfaces.
shore_mask=custom(water,profile+SHORE_EDGE+"""
float offshore=P.y-edge;
float cover=0;
if(offshore<2300) {
    for(int w=0;w<3;++w) {
        float3 r=Surf.Runup(P.x,T,float(w));
        cover=max(cover,smoothstep(0,130,offshore-r.x)*(1-smoothstep(1200,1450,offshore-r.x))*r.y);
    }
}
return smoothstep(-30,220,offshore)*(1-.9*cover);
""",{'P':node(water,'WorldPosition'),'T':node(water,'CollectionParameter',collection=mpc,parameter_name='WaveTime')},1)
from foam_film_material import attach_foam_film
from water_render_clock import use_render_clock
for target in (m,water):
    attach_foam_film(target,coverage if target==m else shore_mask)
    use_render_clock(target)
    errors=L.recompile_material(target);assert not errors,errors
    assert u.EditorAssetLibrary.save_loaded_asset(target,only_if_is_dirty=False)
u.log('SECONDARY_FOAM_FILM_READY')
