"""Restore the Gerstner-connected curl and wash, without another ocean sheet."""
import ast
import sys
from pathlib import Path
import unreal as u

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from gerstner_hlsl import HEIGHT_INLINE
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
float LiquidZ=OceanLevel+H*smoothstep(100.0,3000.0,Yoff);
''' + code[end:]

# The renderer and secondary emitters evaluate this same curl profile.
profile=(here/'surf_profile.hlsl').read_text()
a=code.index('if(Kind==0){'); b=code.index('\nelse{',a)
code=code[:a]+"if(Kind==0){float3 S=Surf.Sample(X,T,float(Wave),V,Strength);Yoff=S.x;Zc=S.y-52+RockH;Alpha=EdgeFade*Growth*Collapse*smoothstep(0,.1,V)*.94;}"+code[b:]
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
float3 normal=normalize(cross(ddy(P),ddx(P)));
normal*=normal.z<0?-1:1;
float3 view=normalize(Cam-P);
float fres=pow(1-saturate(abs(dot(normal,view))),4);
float3 water=lerp(float3(0.025,0.17,0.20),float3(0.30,0.53,0.62),0.15+0.7*fres);
float3 color=lerp(water,float3(0.84,0.90,0.92),white);
float opacity=Alpha*lerp(0.82,0.97,white);
return float4(color,saturate(opacity));
''', {'P':wp,'UV':uv,'VC':vc,'T':mp('WaveTime'),
       'Cam':node(m,'CameraPositionWS'),'Alpha':alpha},4)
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

from foam_film_material import attach_foam_film
for target in (m,water):
    attach_foam_film(target,alpha if target==m else None)
    errors=L.recompile_material(target);assert not errors,errors
    assert u.EditorAssetLibrary.save_loaded_asset(target,only_if_is_dirty=False)
u.log('SECONDARY_FOAM_FILM_READY')
