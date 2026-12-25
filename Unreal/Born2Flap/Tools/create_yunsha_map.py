"""Yunsha: deterministic Cloud-Sand Gorge. No downloads or local source folders.
Uses retained licensed architecture, rock scans, CC0 textures and vegetation.
"""
import math
import re
import random
import sys
import wave
import struct
from pathlib import Path
import unreal as u

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from yunsha_escarpment import noise as erosion_noise
from project_guard import require_project
require_project()
from yunsha_wind_binding import repair as repair_wind_bindings
repair_wind_bindings()
A=u.AssetToolsHelpers.get_asset_tools(); E=u.EditorAssetLibrary; M=u.MaterialEditingLibrary
ROOT='/Game/Yunsha'; rng=random.Random(221022)
for folder in ('Maps','Meshes','Materials','Audio'):E.make_directory(ROOT+'/'+folder)
world=u.EditorLoadingAndSavingUtils.new_blank_map(False)
world.get_world_settings().set_editor_property('force_no_precomputed_lighting',True)


def expr(mat,kind,**properties):
    n=M.create_material_expression(mat,getattr(u,'MaterialExpression'+kind))
    for k,v in properties.items():n.set_editor_property(k,v)
    return n

def link(a,b,pin,output=''):
    assert M.connect_material_expressions(a,output,b,'' if pin=='Input' else pin), 'Invalid material connection '+pin
def out(n,prop,output=''):M.connect_material_property(n,output,getattr(u.MaterialProperty,'MP_'+prop))
def scalar(m,value):return expr(m,'Constant',r=value)
def color(m,c):return expr(m,'Constant3Vector',constant=u.LinearColor(*c,1))

def custom(mat,code,inputs):
    n=expr(mat,'Custom',code=code,output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins=[]
    for name in inputs:
        p=u.CustomInput();p.set_editor_property('input_name',name);pins.append(p)
    n.set_editor_property('inputs',pins)
    for name,value in inputs.items():link(value,n,name)
    return n

def material_usage_flags(m):
    """Enable the UE5.8 usage flags programmatically-built materials need.

    Without used_with_nanite a material on a Nanite-enabled mesh silently falls
    back to the grey Default Material (the checkerboard); without
    used_with_instanced_static_meshes the ISM dunes/desert swath do the same.
    Mirrors Tools/create_shiomori_map.py material_usage_flags."""
    m.set_editor_property('used_with_nanite',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)


def material(name,tint,texture=None,metal=0.,emission=0.,cloud=False,mural=False):
    path=ROOT+'/Materials/M_'+name
    mat=u.load_asset(path) if E.does_asset_exist(path) else A.create_asset('M_'+name,ROOT+'/Materials',u.Material,u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    base=color(mat,tint)
    if texture:
        tex=u.load_asset(texture);assert tex,texture
        pos=expr(mat,'WorldPosition');div=expr(mat,'Divide');link(pos,div,'A');link(scalar(mat,400),div,'B')
        normal=expr(mat,'VertexNormalWS');absolute=expr(mat,'Abs');link(normal,absolute,'Input')
        projections=[]
        for mask,axis in [((False,True,True),(True,False,False)),((True,False,True),(False,True,False)),((True,True,False),(False,False,True))]:
            uv=expr(mat,'ComponentMask',r=mask[0],g=mask[1],b=mask[2]);link(div,uv,'Input')
            sample=expr(mat,'TextureSample',texture=tex);link(uv,sample,'UVs')
            weight=expr(mat,'ComponentMask',r=axis[0],g=axis[1],b=axis[2]);link(absolute,weight,'Input')
            mul=expr(mat,'Multiply');link(sample,mul,'A','RGB');link(weight,mul,'B');projections.append(mul)
        add=expr(mat,'Add');link(projections[0],add,'A');link(projections[1],add,'B')
        alltex=expr(mat,'Add');link(add,alltex,'A');link(projections[2],alltex,'B')
        mul=expr(mat,'Multiply');link(alltex,mul,'A');link(base,mul,'B');base=mul
    out(base,'BASE_COLOR');out(scalar(mat,.87 if not metal else .32),'ROUGHNESS');out(scalar(mat,metal),'METALLIC')
    if emission: glow=expr(mat,'Multiply');link(base,glow,'A');link(scalar(mat,emission),glow,'B');out(glow,'EMISSIVE_COLOR')
    if cloud:
        mat.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('two_sided',True)
        # Inverted Fresnel dissolves the silhouette of flattened cloud volumes.
        f=expr(mat,'Fresnel',exponent=1.4,base_reflect_fraction=0.)
        inv=expr(mat,'OneMinus');link(f,inv,'Input');mul=expr(mat,'Multiply');link(inv,mul,'A');link(scalar(mat,.12),mul,'B');out(mul,'OPACITY')
    if mural:
        reveal=expr(mat,'ScalarParameter',parameter_name='Reveal',default_value=1.)
        glow=expr(mat,'ScalarParameter',parameter_name='Afterglow',default_value=0.)
        blend=expr(mat,'LinearInterpolate');link(color(mat,(.31,.13,.07)),blend,'A');link(base,blend,'B');link(reveal,blend,'Alpha');out(blend,'BASE_COLOR')
        em=expr(mat,'Multiply');link(base,em,'A');link(glow,em,'B');out(em,'EMISSIVE_COLOR');mat.set_editor_property('two_sided',True)
    material_usage_flags(mat)
    mat.set_editor_property('two_sided',True)
    M.recompile_material(mat);assert E.save_loaded_asset(mat)
    return mat

def yunsha_sky_material():
    """Yunsha desert-sky optics — the gorge's analogue of Shiomori's ice-halo
    (M_SunParhelion). Screen-space post-process, additive over the scene after
    tonemapping. Four effects: a broad warm dust aureole around the sun (dust
    scatters wide, unlike the crisp 22-deg ice ring), a dust sun-pillar at a low
    dry sun, a horizon mirage band (Fata Morgana), and a dark-sky star field at
    night. Driven by SunDirection/Dust/Mirage/Night/SkyWind set at runtime by
    ABorn2FlapWeather, so it follows weather, day, season and wind. The sun disc
    itself is NOT re-drawn here (DirectionalLight + SkyAtmosphere render it)."""
    path = ROOT+'/Materials/M_YunshaSky'
    m = u.load_asset(path) if E.does_asset_exist(path) else A.create_asset('M_YunshaSky',ROOT+'/Materials',u.Material,u.MaterialFactoryNew())
    M.delete_all_material_expressions(m)
    m.set_editor_property('material_domain',u.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property('blend_mode',u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property('blendable_location',u.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    m.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('two_sided',True)
    sd=expr(m,'VectorParameter',parameter_name='SunDirection',default_value=u.LinearColor(.3,.5,.8,0.))
    dust=expr(m,'ScalarParameter',parameter_name='Dust',default_value=.5)
    mirage=expr(m,'ScalarParameter',parameter_name='Mirage',default_value=0.)
    night=expr(m,'ScalarParameter',parameter_name='Night',default_value=0.)
    skywind=expr(m,'VectorParameter',parameter_name='SkyWind',default_value=u.LinearColor(0.,0.,0.,0.))
    view=expr(m,'CameraVectorWS')
    scene=expr(m,'SceneTexture',scene_texture_id=u.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    depth=expr(m,'SceneTexture',scene_texture_id=u.SceneTextureId.PPI_SCENE_DEPTH)
    code='''float3 R = normalize(-ViewToCamera);
    float3 S = normalize(SunDir);
    float ang = acos(clamp(dot(R, S), -1.0, 1.0));
    float elS = asin(clamp(S.z, -1.0, 1.0));
    float elR = asin(clamp(R.z, -1.0, 1.0));
    float dEl = elR - elS;
    float dAz = atan2(R.y, R.x) - atan2(S.y, S.x);
    dAz = atan2(sin(dAz), cos(dAz));

    // Above-horizon mask: dust optics live in the sky; terrain occludes them.
    float skyMask = smoothstep(0.0, 0.025, R.z) * step(10000000.0, SceneDepth.r);
    float sunDeg = elS * 57.2958;
    float lowSun = 1.0 - smoothstep(4.0, 20.0, sunDeg);
    // Sun optics fade out at night (only the star field remains).
    float dayOptics = 1.0 - Night;

    // (1) Dust aureole: broad warm scattering lobe around the sun. Widens and
    // reddens as the sun lowers into the haze; no crisp ice ring here.
    float aureole = exp(-pow(ang / (0.30 + 0.30 * lowSun), 2.0)) * Dust * dayOptics;
    float3 aureoleCol = lerp(float3(1.00, 0.60, 0.32), float3(1.00, 0.78, 0.50), saturate(ang * 3.0));

    // (2) Dust sun-pillar: vertical light column from horizontally aligned dust
    // grains, strongest at a low dry sun (dawn/sunset).
    float pillar = exp(-pow(abs(dAz) * 26.0, 2.0)) * exp(-pow(dEl * 3.0, 2.0)) * lowSun * Dust * dayOptics;
    float3 pillarCol = lerp(float3(1.00, 0.42, 0.22), float3(1.00, 0.72, 0.40), saturate(dEl * 2.0 + 0.5));

    // (3) Horizon mirage band: a warm silver shimmer along the horizon (the
    // desert Fata Morgana), only in dry clear air; wind drifts and breaks it.
    float horizon = 1.0 - smoothstep(0.0, 0.030, abs(R.z - 0.010));
    float shimmer = 0.55 + 0.45 * sin(R.x * 38.0 + SkyWind.x * 0.6 + SkyWind.w * 0.7)
                            * sin(R.y * 31.0 + SkyWind.y * 0.6);
    float mirageBand = horizon * Mirage * shimmer * dayOptics;
    float3 mirageCol = float3(1.00, 0.88, 0.68);

    // (4) Dark-sky star field (night only): cell-hash stars over the desert's
    // clear black sky, twinkling faintly. The moon is the DirectionalLight.
    float3 starGrid = floor(R * 220.0);
    float starHash = frac(sin(dot(starGrid, float3(12.9898, 78.233, 37.719))) * 43758.5453);
    float star = smoothstep(0.9986, 0.9992, starHash) * step(0.02, R.z);
    float twinkle = 0.65 + 0.35 * sin(SkyWind.w * 2.4 + starHash * 91.0);
    float3 starCol = star * twinkle * float3(0.82, 0.88, 1.00) * Night;

    float3 contrib = aureoleCol * aureole * 0.85
                   + pillarCol * pillar * 0.55
                   + mirageCol * mirageBand * 0.40
                   + starCol;
    return SceneColor.rgb + (1.0 - saturate(SceneColor.rgb)) * (1.0 - exp(-contrib));'''
    h=expr(m,'Custom',code=code,output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins=[]
    for nm in ('SunDir','Dust','Mirage','Night','SkyWind','ViewToCamera','SceneColor','SceneDepth'):
        p=u.CustomInput();p.set_editor_property('input_name',nm);pins.append(p)
    h.set_editor_property('inputs',pins)
    link(sd,h,'SunDir');link(dust,h,'Dust');link(mirage,h,'Mirage');link(night,h,'Night');link(skywind,h,'SkyWind','RGBA')
    link(view,h,'ViewToCamera');link(scene,h,'SceneColor','Color');link(depth,h,'SceneDepth','Color')
    out(h,'EMISSIVE_COLOR')
    material_usage_flags(m)
    M.recompile_material(m);assert E.save_loaded_asset(m)
    return m

sand=material('WindRippleSand',(1.0,.77,.48))
from yunsha_sand import normal_code, normal_inputs
out(custom(sand,normal_code(),normal_inputs(sand,expr)),'NORMAL')
sand.set_editor_property('tangent_space_normal',False)
M.recompile_material(sand);E.save_loaded_asset(sand)
from yunsha_oasis import ground_material, plant as plant_oasis, plant_lake
ground_material(sand,expr,custom,out,'/Game/Shiomori/Textures/T_Sand_Diffuse')
rock=material('RedSandstone',(1.12,.78,.53),'/Game/Shiomori/Cliffs/Textures/T_Cliff_rock_face_03_Diffuse')
# Photographic mineral variation and relief at two scales break up the smooth
# generated silhouette. World-space normals work across the carved interiors.
pos=expr(rock,'WorldPosition');normal=expr(rock,'VertexNormalWS')
rocktex=expr(rock,'TextureObject',texture=u.load_asset('/Game/Shiomori/Cliffs/Textures/T_Cliff_rock_face_03_Diffuse'))
rocknormal=expr(rock,'TextureObject',texture=u.load_asset('/Game/Shiomori/Cliffs/Textures/T_Cliff_rock_face_03_nor_dx'))
out(custom(rock,'''float3 w=pow(abs(N),4);w/=max(.0001,w.x+w.y+w.z);
float3 a=Texture2DSample(T,TSampler,P.yz/580).rgb*w.x+Texture2DSample(T,TSampler,P.xz/580).rgb*w.y+Texture2DSample(T,TSampler,P.xy/580).rgb*w.z;
float3 b=Texture2DSample(T,TSampler,P.yz/1900+3.7).rgb*w.x+Texture2DSample(T,TSampler,P.xz/1900+3.7).rgb*w.y+Texture2DSample(T,TSampler,P.xy/1900+3.7).rgb*w.z;
float zz=P.z+16*sin(P.x*.00021)+14*sin(P.y*.00017);
float st=frac(zz/1500.0);
float seam=1.0-smoothstep(0.0,.05,st)*smoothstep(.16,0.0,st);
float band=.5+.5*sin(zz*.0021+sin(P.x*.00011)*1.7);
float3 tint=lerp(float3(.82,.62,.46),float3(1.14,.92,.74),band);
return lerp(a,b,.34)*tint*lerp(1.0,.72,seam);''',{'P':pos,'N':normal,'T':rocktex}),'BASE_COLOR')
out(custom(rock,'''float3 w=pow(abs(N),4);w/=max(.0001,w.x+w.y+w.z);
float3 x=Texture2DSample(T,TSampler,P.yz/580).rgb*2-1;
float3 y=Texture2DSample(T,TSampler,P.xz/580).rgb*2-1;
float3 z=Texture2DSample(T,TSampler,P.xy/580).rgb*2-1;
return normalize(N+.7*(float3(0,x.x,x.y)*w.x+float3(y.x,0,y.y)*w.y+float3(z.x,z.y,0)*w.z));''',{'P':pos,'N':normal,'T':rocknormal}),'NORMAL')
rock.set_editor_property('tangent_space_normal',False)
M.recompile_material(rock);E.save_loaded_asset(rock)
pale=material('PaleCarvedStone',(.78,.64,.43),'/Game/Shiomori/Textures/T_ConcreteWorn_Diffuse')
dark=material('DeepCopper',(.19,.075,.038))
jade=material('JadeTiles',(.07,.26,.19),metal=.25)
cinnabar=material('Cinnabar',(.35,.055,.028))
gold=material('SunGold',(.65,.38,.075),metal=.72)
def custom1(mat,code,inputs):
    n=expr(mat,'Custom',code=code,output_type=u.CustomMaterialOutputType.CMOT_FLOAT1)
    pins=[]
    for name in inputs:
        p=u.CustomInput();p.set_editor_property('input_name',name);pins.append(p)
    n.set_editor_property('inputs',pins)
    for name,value in inputs.items():link(value,n,name)
    return n

_RIPPLE_DECL='''float2 W=normalize(Wind.xy+float2(1e-4,1e-4));
float2 Pw=float2(dot(P.xy,W),dot(P.xy,float2(-W.y,W.x)));
float spd=clamp(length(Wind.xy)*0.10,2.0,45.0);
float tt=Time*spd;'''

def lake_water_material():
    """Mirror oasis: fresh magical jade water. The Fresnel base is high and its
    exponent low so the sky mirrors almost head-on; the reflected sky is graded
    from a warm horizon to a deep zenith (not a flat blue) so it reflects the
    sky and the light around it. Depth fades shallow turquoise into a luminous
    jade abyss with a faint breathing glow. Wind drives delicate, wind-resonant
    ripples — calm air stays glassy, strong wind raises fine wavelets that break
    the mirror into shimmer without losing the reflection."""
    mpc=u.load_asset('/Game/Weather/MPC_Weather');assert mpc,'MPC_Weather missing'
    path=ROOT+'/Materials/M_JadeSpring'
    mat=u.load_asset(path) if E.does_asset_exist(path) else A.create_asset('M_JadeSpring',ROOT+'/Materials',u.Material,u.MaterialFactoryNew())
    for _ in range(64):
        if not M.get_material_expressions(mat):break
        M.delete_all_material_expressions(mat)
    mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_DEFAULT_LIT)
    mat.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('tangent_space_normal',False)
    mat.set_editor_property('refraction_method',u.RefractionMode.RM_NONE)
    p=expr(mat,'WorldPosition');sd=expr(mat,'SceneDepth');pd=expr(mat,'PixelDepth')
    view=expr(mat,'CameraVectorWS')
    fr=expr(mat,'Fresnel',exponent=0.9,base_reflect_fraction=0.62);t=expr(mat,'Time')
    wind=expr(mat,'CollectionParameter',collection=mpc,parameter_name='Wind')
    bc=custom(mat,'''float d=max(SceneDepth-PixelDepth,0.0);
 float3 shallow=float3(0.06,0.52,0.50);
 float3 deep=float3(0.02,0.22,0.34);
 float k=1.0-exp(-d*0.0016);
 float3 col=lerp(shallow,deep,k);
 float3 V=normalize(View);
 float3 R=reflect(V,float3(0,0,1));
 float3 sky=lerp(float3(0.98,0.86,0.60),float3(0.26,0.58,1.00),saturate(R.z*3.2));
 float refl=Fresnel;refl=refl*refl*(3.0-2.0*refl);
 col=lerp(col,sky,refl*0.97);
 col+=shallow*0.05*(0.6+0.4*sin(Time*0.35+P.x*0.0004));
 return col;''',{'SceneDepth':sd,'PixelDepth':pd,'Fresnel':fr,'View':view,'Time':t,'P':p})
    out(bc,'BASE_COLOR')
    opc=custom1(mat,'''float d=max(SceneDepth-PixelDepth,0.0);
 return clamp(0.72+0.28*(1.0-exp(-d*0.0016)),0.0,1.0);''',{'SceneDepth':sd,'PixelDepth':pd})
    out(opc,'OPACITY')
    nrm=custom(mat,_RIPPLE_DECL+'''float amp=0.5+1.5*clamp(spd/45.0,0.0,1.0);
  float e=3.0;
  float h0=amp*(0.55*sin(Pw.x*0.028+tt*0.55)+0.40*sin(Pw.x*0.046-tt*0.42)+0.35*sin(Pw.y*0.038+tt*0.50)+0.24*sin((Pw.x+Pw.y)*0.022+tt*0.34)+0.14*sin(Pw.y*0.080-tt*0.90));
  float hx=amp*(0.55*sin((Pw.x+e)*0.028+tt*0.55)+0.40*sin((Pw.x+e)*0.046-tt*0.42)+0.35*sin(Pw.y*0.038+tt*0.50)+0.24*sin(((Pw.x+e)+Pw.y)*0.022+tt*0.34)+0.14*sin(Pw.y*0.080-tt*0.90));
  float hy=amp*(0.55*sin(Pw.x*0.028+tt*0.55)+0.40*sin(Pw.x*0.046-tt*0.42)+0.35*sin((Pw.y+e)*0.038+tt*0.50)+0.24*sin((Pw.x+(Pw.y+e))*0.022+tt*0.34)+0.14*sin((Pw.y+e)*0.080-tt*0.90));
  float gx=(hx-h0)/e;float gy=(hy-h0)/e;float s=2.4;
  return normalize(float3(-(gx*W.x+gy*(-W.y))*s,-(gx*W.y+gy*W.x)*s,1.0));''',{'P':p,'Time':t,'Wind':wind})
    out(nrm,'NORMAL')
    wpo=custom(mat,_RIPPLE_DECL+'''float amp=0.5+1.5*clamp(spd/45.0,0.0,1.0);
  float h=amp*(0.55*sin(Pw.x*0.028+tt*0.55)+0.40*sin(Pw.x*0.046-tt*0.42)+0.35*sin(Pw.y*0.038+tt*0.50)+0.24*sin((Pw.x+Pw.y)*0.022+tt*0.34)+0.14*sin(Pw.y*0.080-tt*0.90));
  return float3(0.0,0.0,h*1.3);''',{'P':p,'Time':t,'Wind':wind})
    out(wpo,'WORLD_POSITION_OFFSET')
    out(scalar(mat,0.03),'ROUGHNESS');out(scalar(mat,1.0),'SPECULAR');out(scalar(mat,0.0),'METALLIC')
    M.recompile_material(mat);assert E.save_loaded_asset(mat)
    return mat

water=lake_water_material()
mirror=material('SilverMirror',(.40,.52,.58),metal=.96)
cloud=material('StandingCloud',(.64,.69,.68),cloud=True)
pigment=material('SunGlass',(.88,.38,.09),mural=True)
lantern=material('Lantern',(.95,.32,.055),emission=5)
material('LiftMote',(.66,.42,.19),emission=.2)
# Shared runtime bird material is immutable during map-only rebuilds.
if not E.does_asset_exist(ROOT+'/Materials/M_Pterosaur'):
    ptero=material('Pterosaur',(.7,.4,.15))
    vertex=expr(ptero,'VertexColor');out(vertex,'BASE_COLOR');ptero.set_editor_property('two_sided',True);M.recompile_material(ptero);E.save_loaded_asset(ptero)


generated_meshes=set()

def mesh(name,verts,tris,mat,collision=True,recompute_normals=None):
    name=re.sub(r'[^A-Za-z0-9_]', '_',name)
    path=ROOT+'/Meshes/SM_'+name
    generated_meshes.add(path)
    sm=u.load_asset(path) if E.does_asset_exist(path) else A.create_asset('SM_'+name,ROOT+'/Meshes',u.StaticMesh,None)
    md=sm.create_static_mesh_description();md.reserve_new_vertices(len(verts));md.reserve_new_vertex_instances(len(verts));md.reserve_new_polygons(len(tris))
    pg=md.create_polygon_group();md.set_polygon_group_material_slot_name(pg,'Surface')
    sm.set_editor_property('static_materials',[u.StaticMaterial(material_interface=mat,material_slot_name='Surface')])
    ids=[]
    for x,y,z in verts:
        v=md.create_vertex();md.set_vertex_position(v,u.Vector(x,y,z));i=md.create_vertex_instance(v)
        md.set_vertex_instance_uv(i,u.Vector2D(x/400,y/400),0);ids.append(i)
    for a,b,c in tris:md.create_triangle(pg,[ids[a],ids[c],ids[b]])
    # New meshes need a source LOD before the editor can set build settings.
    sm.set_editor_property('allow_cpu_access',True);sm.build_from_static_mesh_descriptions([md],False,False)
    if recompute_normals is not None:
        editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem) or u.new_object(u.StaticMeshEditorSubsystem)
        bs=editor.get_lod_build_settings(sm,0)
        bs.set_editor_property('recompute_normals',recompute_normals)
        bs.set_editor_property('recompute_tangents',True)
        bs.set_editor_property('use_mikk_t_space',True)
        editor.set_lod_build_settings(sm,0,bs)
    if collision:sm.get_editor_property('body_setup').set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    if name.startswith('Dunes_') or name in ('BoneArchiveTerrain','DistantSandSea'):
        u.Born2FlapTerrainBuilder.smooth_yunsha_terrain(sm,u.Vector2D(100000 if name=='BoneArchiveTerrain' else 0,0),name=='DistantSandSea')
    if name.startswith('ErgCrescent_'):
        # Share the terrain's solved wind coordinates, but retain dune geometry normals.
        u.Born2FlapTerrainBuilder.smooth_yunsha_terrain(sm,u.Vector2D(),False)
        editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
        bs=editor.get_lod_build_settings(sm,0)
        bs.recompute_normals=True
        editor.set_lod_build_settings(sm,0,bs)
    sm.set_material(0,mat);assert E.save_loaded_asset(sm)
    return sm


def enable_nanite(sm):
    # Best-effort Nanite for dense opaque geometry. Masked foliage or meshes
    # that still need CPU collision are skipped so the world always generates.
    try:
        sm.set_editor_property('nanite_settings',u.MeshNaniteSettings(enabled=True))
        sm.build()
        u.log('YUNSHA_NANITE '+sm.get_name())
    except Exception as e:
        u.log_warning('YUNSHA_NANITE_SKIP '+sm.get_name()+' '+str(e))


def actor(label,sm,p=(0,0,0),scale=(1,1,1),yaw=0,collision=True,tags=()):
    a=u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor,u.Vector(*p),u.Rotator(yaw=yaw))
    a.set_actor_label('Yunsha '+label);a.tags=['Yunsha',*tags]
    c=a.static_mesh_component;c.set_static_mesh(sm);c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    a.set_actor_scale3d(u.Vector(*scale));return a

# Shared primitive meshes are instanced per material, not thousands of actors.
instances={}
for name,mat in [('Rock',rock),('Pale',pale),('Dark',dark),('Jade',jade),('Red',cinnabar),('Gold',gold),('Lantern',lantern)]:
    a=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
    a.set_actor_label('Yunsha masonry '+name);a.tags=['Yunsha']
    c=a.instances
    c.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube'));c.set_material(0,mat);c.set_collision_profile_name('BlockAll')
    instances[name]=c

def box(kind,p,size,yaw=0):
    instances[kind].add_instance(u.Transform(location=u.Vector(*p),rotation=u.Rotator(yaw=yaw),scale=u.Vector(*(v/100 for v in size))),False)

# Native height sampler is the source of truth for both collision and flight.
ground=u.Born2FlapYunsha.ground_height


def _smoothstep(e0,e1,x):
    t=0.0 if x<=e0 else (1.0 if x>=e1 else (x-e0)/(e1-e0))
    return t*t*(3.0-2.0*t)


def _lerp(a,b,t):
    return a+(b-a)*t


def surf(x,y):
    return ground(x,y)




# Six kilometre desert on 5m cells; tiles share the native dune sampler plus a
# resolved irregular relief. Native smooth normals and baked wind-flow UVs
# are shared across tile edges; fine ripples live in surface-gradient shading.
for row in range(6):
    for col in range(6):
        x0=-300000+col*100000;y0=-180000+row*100000;verts=[];tris=[]
        for j in range(201):
            for i in range(201):
                x=x0+i*500;y=y0+j*500;verts.append((x,y,surf(x,y)))
        for j in range(200):
            for i in range(200):
                if 124000<=x0+i*500<170000 and -30000<=y0+j*500<8000:continue
                k=j*201+i;tris.extend([(k,k+1,k+201),(k+1,k+202,k+201)])
        terrain=actor('dunes %d %d'%(row,col),mesh('Dunes_%d_%d'%(row,col),verts,tris,sand,recompute_normals=True))
        terrain.static_mesh_component.set_editor_property('affect_distance_field_lighting',False)

# Horizon apron begins exactly on the perimeter of the playable terrain.
verts=[];tris=[]
perimeter=[]
for i in range(600):perimeter.append((-300000+i*1000,-180000))
for i in range(600):perimeter.append((300000,-180000+i*1000))
for i in range(600):perimeter.append((300000-i*1000,420000))
for i in range(600):perimeter.append((-300000,420000-i*1000))
segments=len(perimeter)
for factor in (1.,1.5,3.,12.,80.):
    for px,py in perimeter:
        x=px*factor;y=120000+(py-120000)*factor
        verts.append((x,y,ground(x,y)))
for ring in range(4):
    for i in range(segments):
        a=ring*segments+i;b=ring*segments+(i+1)%segments
        tris.extend([(a,b+segments,b),(a,a+segments,b+segments)])
skirt=actor('Distant sand sea',mesh('DistantSandSea',verts,tris,sand,False),collision=False)
skirt.static_mesh_component.set_editor_property('affect_distance_field_lighting',False)
skirt.static_mesh_component.set_cast_shadow(False)

# UE 5.9 migration: the 36 dune tiles (recompute_normals + MikkTSpace) plus the
# distant sand-sea skirt leave pending render/mesh work. Flush it synchronously
# BEFORE the water-surface marching squares + Lunya mesh build, so the cumulative
# GC/render race that used to hit material('LilyPetal') cannot fire here — the
# denser dune field made this boundary the new crash point.
try:
   u.SystemLibrary.flush_rendering_commands()
except Exception:
   pass
u.SystemLibrary.collect_garbage()
u.log('YUNSHA_GC_FLUSH after dune sea')

# Water follows the actual terrain zero-contour. Marching-squares on the ground
# field traces the smooth shoreline (ground == 0) instead of stair-stepping a
# coarse grid of fully-submerged cells, so the crescent reads as a round spring:
# no hard polygon edges and no uncovered gaps (black spots) between water and
# shore. The water is a single flat sheet at Z=0.
def water_surface(ground,x0,x1,y0,y1,cell,z=0.0):
    verts=[];tris=[]
    def cross(a,b,fa,fb):
        t=0.5 if abs(fa-fb)<1e-9 else fa/(fa-fb)
        return (a[0]+t*(b[0]-a[0]),a[1]+t*(b[1]-a[1]))
    y=y0
    while y<y1:
        x=x0
        while x<x1:
            corners=[(x,y),(x+cell,y),(x+cell,y+cell),(x,y+cell)]
            f=[ground(px,py) for px,py in corners]
            inside=[fi<0 for fi in f]
            n=sum(inside)
            if n==4:
                k=len(verts);verts.extend((px,py,z) for px,py in corners);tris.extend([(k,k+1,k+2),(k,k+2,k+3)])
            elif n>0:
                poly=[]
                for i in range(4):
                    j=(i+1)%4
                    if inside[i]:poly.append(corners[i])
                    if inside[i]!=inside[j]:poly.append(cross(corners[i],corners[j],f[i],f[j]))
                cx=sum(p[0] for p in poly)/len(poly);cy=sum(p[1] for p in poly)/len(poly)
                k=len(verts);verts.append((cx,cy,z));verts.extend((px,py,z) for px,py in poly)
                for t in range(len(poly)):tris.append((k,k+1+t,k+1+(t+1)%len(poly)))
            x+=cell
        y+=cell
    return verts,tris

verts,tris=water_surface(ground,-15800,15800,-62000,-42000,40)
actor('Lunya crescent spring',mesh('Lunya',verts,tris,water,False),collision=False)

# Lotus: a notched floating pad, a cupped multi-whorl flower and a golden heart,
# instanced via three batch actors (pad / petal / heart) sharing one transform
# each — no dozens of unique meshes.
lotus_pad_mat=material('LotusPad',(.10,.42,.22))
lotus_petal_mat=material('LotusPetal',(.88,.42,.58))
lotus_heart_mat=material('LotusHeart',(.96,.80,.24))
lotus_petal_mat.set_editor_property('two_sided',True)
M.recompile_material(lotus_pad_mat);E.save_loaded_asset(lotus_pad_mat)
M.recompile_material(lotus_petal_mat);E.save_loaded_asset(lotus_petal_mat)
M.recompile_material(lotus_heart_mat);E.save_loaded_asset(lotus_heart_mat)
def fan(radius,z,n,notch=0):
    # A round pad with an optional V-notch cut to one edge (a real lily pad has
    # a slit to the centre). The notch drops `notch` consecutive rim segments.
    v=[(0,0,z)];t=[]
    for j in range(n):
        a=math.tau*j/n;v.append((radius*math.cos(a),radius*math.sin(a),z))
    for j in range(n):
        if notch and j<notch:continue
        t.append((0,j+1,(j+1)%n+1))
    return v,t
padv,patris=fan(85,2,26,notch=1)
petv=[];pettris=[]
def petal(a0,a1,rbase,rtip,ztip,cup):
    am=(a0+a1)/2
    b1=(rbase*math.cos(a0),rbase*math.sin(a0),2)
    b2=(rbase*math.cos(a1),rbase*math.sin(a1),2)
    keel=(rbase*.5*math.cos(am),rbase*.5*math.sin(am),2+cup)
    tip=(rtip*math.cos(am),rtip*math.sin(am),ztip)
    k=len(petv);petv.extend([b1,b2,tip,keel])
    pettris.extend([(k,k+1,k+2),(k,k+2,k+3)])
for j in range(12):petal(math.tau*j/12,math.tau*(j+1)/12,14,44,30,12)
for j in range(8):petal(math.tau*j/8+math.tau/16,math.tau*(j+1)/8+math.tau/16,10,22,42,9)
for j in range(6):petal(math.tau*j/6,math.tau*(j+1)/6,7,12,52,7)
heartv,hearttris=fan(7,48,10)
pad_mesh=mesh('LotusPad',padv,patris,lotus_pad_mat,False)
petal_mesh=mesh('LotusPetal',petv,pettris,lotus_petal_mat,False)
heart_mesh=mesh('LotusHeart',heartv,hearttris,lotus_heart_mat,False)
pad_batch=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
pad_batch.set_actor_label('Yunsha lotus pads');pad_batch.tags=['Yunsha','YunshaLakeFlora']
pad_batch.instances.set_static_mesh(pad_mesh);pad_batch.instances.set_collision_profile_name('NoCollision')
flower_batch=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
flower_batch.set_actor_label('Yunsha lotus flowers');flower_batch.tags=['Yunsha','YunshaLakeFlora']
flower_batch.instances.set_static_mesh(petal_mesh);flower_batch.instances.set_collision_profile_name('NoCollision')
heart_batch=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
heart_batch.set_actor_label('Yunsha lotus hearts');heart_batch.tags=['Yunsha','YunshaLakeFlora']
heart_batch.instances.set_static_mesh(heart_mesh);heart_batch.instances.set_collision_profile_name('NoCollision')
lotus_rng=random.Random(110519)
# Realistic Sketchfab lotus replaces the procedural pad/flower once its GLB has
# been imported (Tools/import_yunsha_flora.py). Colonies still concentrate into
# a few inhabited beds; the fallback procedural pad+petal+heart keeps the map
# generating before any source art is dropped in.
real_lotus=[]
for nm in ('LotusPlants','LotusFlower02','LotusLeafCluster'):
    f='/Game/WorldAssets/Yunsha/'+nm
    if E.does_directory_exist(f):
        objs=[u.load_asset(p) for p in E.list_assets(f)]
        sm=[o for o in objs if isinstance(o,u.StaticMesh) and o.get_bounds().sphere_radius < 300]
        if sm:real_lotus.append(sm[0])
# Lotus beds concentrate into three large distinct stands (the spring reads as a
# few inhabited beds, not a thin sprinkle). Bounded rejection-sampling picks
# three well-separated colony centres; each centre scatters a wide gaussian bed.
colonies=[]
for _ in range(6000):
    if len(colonies)>=4:break
    cx=lotus_rng.uniform(-13500,13500);cy=lotus_rng.uniform(-60000,-44000)
    if not u.Born2FlapYunsha.spring_contains(cx,cy) or ground(cx,cy)>-8:continue
    if any(math.hypot(cx-ox,cy-oy)<7500 for ox,oy in colonies):continue
    colonies.append((cx,cy))
if real_lotus:
    lotus_batches=[]
    for sm in real_lotus:
        b=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
        b.set_actor_label('Yunsha lotus '+sm.get_name());b.tags=['Yunsha','YunshaLakeFlora']
        b.instances.set_static_mesh(sm);b.instances.set_collision_profile_name('NoCollision')
        lotus_batches.append(b)
    placed=0
    for cx,cy in colonies:
        stand_n=lotus_rng.choice([40,50,64])
        sigma=lotus_rng.choice([1500,1900,2400])
        for _ in range(stand_n*3):
            if placed>=200:break
            ang=lotus_rng.uniform(0,360);r=abs(lotus_rng.gauss(0,sigma))
            x=cx+r*math.cos(ang);y=cy+r*math.sin(ang)
            if not u.Born2FlapYunsha.spring_contains(x,y) or ground(x,y)>-8:continue
            sm=lotus_rng.choice(real_lotus);b=lotus_batches[real_lotus.index(sm)]
            bb=sm.get_bounds();s=105.0/max(1.0,2*bb.box_extent.z)
            s*=lotus_rng.uniform(.9,1.5);yaw=lotus_rng.uniform(0,360)
            tr=u.Transform(location=u.Vector(x,y,0),rotation=u.Rotator(yaw=yaw),scale=u.Vector(s,s,s))
            b.instances.add_instance(tr,False)
            placed+=1
else:
    placed=0
    for cx,cy in colonies:
        stand_n=lotus_rng.choice([60,75,90])
        sigma=lotus_rng.choice([1700,2100,2600])
        for _ in range(stand_n*3):
            if placed>=300:break
            ang=lotus_rng.uniform(0,360);r=abs(lotus_rng.gauss(0,sigma))
            x=cx+r*math.cos(ang);y=cy+r*math.sin(ang)
            if not u.Born2FlapYunsha.spring_contains(x,y) or ground(x,y)>-8:continue
            s=lotus_rng.uniform(1.0,1.8);yaw=lotus_rng.uniform(0,360)
            tr=u.Transform(location=u.Vector(x,y,0),rotation=u.Rotator(yaw=yaw),scale=u.Vector(s,s,s))
            pad_batch.instances.add_instance(tr,False);flower_batch.instances.add_instance(tr,False);heart_batch.instances.add_instance(tr,False)
            placed+=1

def build_reed_meshes():
    """Procedural lakeshore reeds authored with their base at local Z=0 so they
    sit exactly on the ground/waterline: cattails (green blades + brown spike),
    feathery reed grass (Phragmites plume) and a dense sedge tuft. Crossed
    two-sided blades read from above, where the player flies."""
    reed_green=material('Reed',(.16,.37,.20))
    reed_dry=material('ReedDry',(.50,.43,.26))
    cattail_head=material('CattailHead',(.44,.30,.16))
    rng=random.Random(7701)
    # Realistic imported cattail cluster (Tools/import_yunsha_flora.py) replaces
    # the procedural body+head pair once its GLB has been dropped in.
    real_cattail=None
    f='/Game/WorldAssets/Yunsha/Cattails'
    if E.does_directory_exist(f):
        objs=[u.load_asset(p) for p in E.list_assets(f)]
        sm=[o for o in objs if isinstance(o,u.StaticMesh)]
        if sm:real_cattail=sm[0]
    real_reeds=None
    f='/Game/WorldAssets/Yunsha/Reeds'
    if E.does_directory_exist(f):
        objs=[u.load_asset(p) for p in E.list_assets(f)]
        sm=[o for o in objs if isinstance(o,u.StaticMesh)]
        if sm:real_reeds=sm[0]
    def _quad(v,t,a,b,c,d):
        k=len(v);v.extend([a,b,c,d]);t.extend([(k,k+1,k+2),(k,k+2,k+3)])
    def blade(v,t,bx,by,bz,h,w,lean,yaw):
        ca,sa=math.cos(yaw),math.sin(yaw)
        tx,ty,tz=bx+lean*ca,by+lean*sa,bz+h
        w0,w1=w,w*.3;px,py=-sa,ca
        _quad(v,t,(bx+px*w0,by+py*w0,bz),(bx-px*w0,by-py*w0,bz),(tx-px*w1,ty-py*w1,tz),(tx+px*w1,ty+py*w1,tz))
        _quad(v,t,(bx+ca*w0,by+sa*w0,bz),(bx-ca*w0,by-sa*w0,bz),(tx-ca*w1,ty-sa*w1,tz),(tx+ca*w1,ty+sa*w1,tz))
    def cylinder(v,t,cx,cy,z0,z1,r,sides=8):
        i0=len(v)
        for j in range(sides):
            a=math.tau*j/sides;v.append((cx+r*math.cos(a),cy+r*math.sin(a),z0))
        i1=len(v)
        for j in range(sides):
            a=math.tau*j/sides;v.append((cx+r*math.cos(a),cy+r*math.sin(a),z1))
        for j in range(sides):
            n=(j+1)%sides;t.extend([(i0+j,i0+n,i1+n),(i0+j,i1+n,i1+j)])
        for j in range(1,sides-1):
            t.append((i0,i0+j,i0+j+1));t.append((i1,i1+j+1,i1+j))
    v=[];t=[]
    for _ in range(7):
        blade(v,t,0,0,0,rng.uniform(200,270),7,rng.uniform(20,55),rng.uniform(0,math.tau))
    blade(v,t,0,0,0,230,5,4,0.0)
    cattail_body=mesh('ReedCattail',v,t,reed_green,False,recompute_normals=True)
    v=[];t=[];cylinder(v,t,0,0,205,252,5,8)
    cattail_head=mesh('ReedCattailHead',v,t,cattail_head,False,recompute_normals=True)
    v=[];t=[]
    for _ in range(9):
        blade(v,t,0,0,0,rng.uniform(150,210),6,rng.uniform(15,45),rng.uniform(0,math.tau))
    for _ in range(16):
        blade(v,t,0,0,185,rng.uniform(18,40),3,rng.uniform(8,30),rng.uniform(0,math.tau))
    reed_plume=mesh('ReedPhragmites',v,t,reed_dry,False,recompute_normals=True)
    v=[];t=[]
    for _ in range(14):
        blade(v,t,0,0,0,rng.uniform(45,90),5,rng.uniform(10,35),rng.uniform(0,math.tau))
    sedge=mesh('ReedSedge',v,t,reed_green,False,recompute_normals=True)
    if real_reeds:
        reed_plume=real_reeds;sedge=real_reeds
    # --- Additional water plants (procedural) ---------------------------
    # Floating water-lily (Nymphaea): a flat notched pad + low white bloom that
    # sit flush on the surface, distinct from the cupped lotus that rises above.
    # Pickerelweed (Pontederia) is a bare stem topped by a dense purple spike;
    # arrowhead (Sagittaria) is a tuft of broad sagittate leaves with a white
    # flower spike. Realistic GLB replacements are picked up by
    # import_yunsha_flora.py when present (WaterLily / Pickerelweed / Arrowhead).
    # UE 5.9 migration: the reed meshes (recompute_normals + MikkTSpace) leave
    # pending render/mesh work; a full synchronous GC here (instead of letting
    # the incremental hash-table compaction run mid-material-recompile) stops
    # the hard native crash that used to hit material('LilyPetal') right after
    # this point.
    try:
        u.SystemLibrary.flush_rendering_commands()
    except Exception:
        pass
    u.SystemLibrary.collect_garbage()
    u.log('YUNSHA_GC_FLUSH before water-plant materials')
    lily_pad_mat=material('LilyPad',(.11,.42,.24))
    lily_pet_mat=material('LilyPetal',(.97,.95,.90))
    lily_pet_mat.set_editor_property('two_sided',True)
    pick_stem_mat=material('PickerelStem',(.26,.40,.18))
    pick_spike_mat=material('PickerelSpike',(.44,.30,.52))
    arrow_leaf_mat=material('ArrowLeaf',(.18,.40,.24))
    arrow_spike_mat=material('ArrowSpike',(.92,.90,.82))
    for m_ in (lily_pad_mat,lily_pet_mat,pick_stem_mat,pick_spike_mat,arrow_leaf_mat,arrow_spike_mat):
        M.recompile_material(m_);E.save_loaded_asset(m_)
    pv=[];pt=[]
    def fanflat(radius,z,n,notch=0):
        vv=[(0,0,z)];tt=[]
        for j in range(n):
            a=math.tau*j/n;vv.append((radius*math.cos(a),radius*math.sin(a),z))
        for j in range(n):
            if notch and j<notch:continue
            tt.append((0,j+1,(j+1)%n+1))
        return vv,tt
    pv,pt=fanflat(52,0,22,notch=1)
    lily_pad=mesh('LilyPad',pv,pt,lily_pad_mat,False)
    lv=[];lt=[]
    for j in range(9):
        a0=math.tau*j/9;a1=math.tau*(j+1)/9;am=(a0+a1)/2
        b1=(9*math.cos(a0),9*math.sin(a0),0)
        b2=(9*math.cos(a1),9*math.sin(a1),0)
        tip=(28*math.cos(am),28*math.sin(am),5)
        keel=(11*math.cos(am),11*math.sin(am),2)
        k=len(lv);lv.extend([b1,b2,tip,keel])
        lt.extend([(k,k+1,k+2),(k,k+2,k+3)])
    lily_flower=mesh('LilyFlower',lv,lt,lily_pet_mat,False)
    v=[];t=[];cylinder(v,t,0,0,0,150,3,6)
    pickerel_stem=mesh('PickerelStem',v,t,pick_stem_mat,False,recompute_normals=True)
    v=[];t=[];cylinder(v,t,0,0,150,215,9,8)
    pickerel_spike=mesh('PickerelSpike',v,t,pick_spike_mat,False,recompute_normals=True)
    v=[];t=[]
    for _ in range(7):
        blade(v,t,0,0,0,rng.uniform(50,75),26,rng.uniform(10,40),rng.uniform(0,math.tau))
    arrow_leaf=mesh('ArrowLeaf',v,t,arrow_leaf_mat,False,recompute_normals=True)
    v=[];t=[];cylinder(v,t,0,0,90,120,4,6)
    arrow_spike=mesh('ArrowSpike',v,t,arrow_spike_mat,False,recompute_normals=True)
    extra={'lily_pad':lily_pad,'lily_flower':lily_flower,
           'pickerel_stem':pickerel_stem,'pickerel_spike':pickerel_spike,
           'arrow_leaf':arrow_leaf,'arrow_spike':arrow_spike}
    if real_cattail:
        base={'cattail_body':real_cattail,'cattail_head':None,'reed_plume':reed_plume,'sedge':sedge}
    else:
        base={'cattail_body':cattail_body,'cattail_head':cattail_head,'reed_plume':reed_plume,'sedge':sedge}
    base.update(extra)
    return base

# Authored architecture preserves its source geometry, UVs and weathering.
def imported(name):
    assembled='/Game/WorldAssets/Yunsha/AtlanteanAssembled/'+name
    folder=assembled if E.does_directory_exist(assembled) else '/Game/WorldAssets/Yunsha/'+name
    objects=[u.load_asset(p) for p in E.list_assets(folder)]
    found=[o for o in objects if isinstance(o,u.StaticMesh)]
    assert len(found)==1, 'Missing retained architectural asset '+name
    return found[0]

hall=imported('TempleHalls');pagoda=imported('Pagoda');gate=imported('Gate');scan=imported('rock_face_01')

def place_asset(name,sm,x,y,z,height,yaw=0,tags=()):
    b=sm.get_bounds();s=height/(2*b.box_extent.z);angle=math.radians(yaw)
    ox=s*(b.origin.x*math.cos(angle)-b.origin.y*math.sin(angle))
    oy=s*(b.origin.x*math.sin(angle)+b.origin.y*math.cos(angle))
    return actor(name,sm,(x-ox,y-oy,z-s*(b.origin.z-b.box_extent.z)),(s,s,s),yaw,tags=tags)

def temple(name,x,y,z,size=1.,summit=False):
    place_asset(name,pagoda if summit else hall,x,y,z,(4200 if summit else 2900)*size,15 if summit else 180,tags=['YunshaArchitecture'])
    if summit:
        perch=u.EditorLevelLibrary.spawn_actor_from_class(u.TargetPoint,u.Vector(x+1600,y-1600,z+10))
        perch.tags=['YunshaPerch'];perch.set_actor_label(name+' flight-only terrace')

# A monumental inhabited oasis, built from retained detailed architecture.
from yunsha_palace import build as build_palace
build_palace(imported,place_asset,mesh,actor,material,ground,scan,expr,custom,out)
plant_oasis(imported,ground)
reeds=build_reed_meshes()
plant_lake(imported,ground,reeds)
from yunsha_desert_flora import build as build_desert_flora, plant as plant_desert
desert_plants=build_desert_flora(mesh,material)
plant_desert(ground,desert_plants)
from yunsha_excavation import build as build_excavation
# Regional translation preserves authored dimensions, including tiny fossils.
def shifted_actor(offset):
    def place(label,sm,p=(0,0,0),*args,**kwargs):
        return actor(label,sm,(p[0]+offset,p[1],p[2]),*args,**kwargs)
    return place
fossil_placements=build_excavation(mesh,shifted_actor(100000),material,lambda x,y:ground(x+100000,y),imported,expr,custom,out)

# Sandstone pillars: tapered, fluted and striated, never scaled cylinders.
def pillar(name,x,y,height,radius,seed,forest=False,base=None):
    r=random.Random(seed);segments=96;levels=45;z0=ground(x,y)-300 if base is None else base;verts=[];tris=[]
    phase=r.random()*6.28
    for j in range(levels+1):
        t=j/levels;z=z0+(height-z0)*t
        taper=1.50-.50*t+.11*erosion_noise(t*13,phase)+.045*erosion_noise(t*43,phase+7)
        for i in range(segments):
            a=math.tau*i/segments
            crag=1+.32*erosion_noise(math.cos(a)*3+phase,math.sin(a)*3+t*.4)+.11*erosion_noise(math.cos(a)*8+t*4,math.sin(a)*8+phase)+.035*erosion_noise(math.cos(a)*22+t*6,math.sin(a)*22+phase)
            verts.append((x+radius*taper*crag*math.cos(a),y+radius*taper*crag*math.sin(a),z))
    for j in range(levels):
        for i in range(segments):a=j*segments+i;b=j*segments+(i+1)%segments;tris.extend([(a,b,b+segments),(a,b+segments,a+segments)])
    rim=len(verts);verts.extend(verts[-segments:])
    k=len(verts);verts.append((x,y,height))
    for i in range(segments):tris.append((k,rim+i,rim+(i+1)%segments))
    actor(name,mesh(name,verts,tris,rock),tags=['YunshaSpireScaleV2'] if name.startswith('Mist spire') else [])
    return height


def talus(name,x,y,height,radius,seed):
    # Eroded scree/mesa apron grounding a pillar: the column reads as the
    # resistant core of a weathered mountain, not a spike from bare sand.
    r=random.Random(seed);rings=10;segments=56;z0=ground(x,y)-80;verts=[];tris=[]
    for j in range(rings+1):
        t=j/rings;z=z0+(height-z0)*t;rr=radius*(1-t*0.85)
        for i in range(segments):
            a=math.tau*i/segments
            crag=1+.22*erosion_noise(math.cos(a)*2.0+seed,math.sin(a)*2.0+t*2.0)+.05*erosion_noise(math.cos(a)*7+t*4,math.sin(a)*7+seed)
            verts.append((x+rr*crag*math.cos(a),y+rr*crag*math.sin(a),z))
    for j in range(rings):
        for i in range(segments):a=j*segments+i;b=j*segments+(i+1)%segments;tris.extend([(a,b,b+segments),(a,b+segments,a+segments)])
    c=len(verts);verts.append((x,y,height))
    top=rings*segments
    for i in range(segments):tris.append((c,top+i,top+(i+1)%segments))
    actor(name,mesh(name,verts,tris,rock))
    return height

peaks=[(-16000,39000,23000,4300),(17000,59000,32000,4600),(-19000,81000,41000,5000),(14000,104000,50000,4500),(-6500,126000,61000,5800)]
peaks=[(x*1.6,y*1.8+140000,z,r) for x,y,z,r in peaks]
spires=[]
for i,(x,y,z,r) in enumerate(peaks):
    talus('Gilded Peak %d talus'%i,x,y,z*.34,r*4.2,920+i)
    pillar('Gilded Peak %d'%i,x,y,z,r,420+i,True)
    temple('Sky Temple %d'%i,x,y,z+10,1.,True)
# Hoodoo fields: clustered spire-arcs read as canyon corridors, not lone columns.
clusters=[(-56000,262000),(54000,238000),(-30000,336000),(26000,372000),(30000,200000),(-54000,198000)]
for ci,(cx,cy) in enumerate(clusters):
    for i in range(6):
        ang=ci*.7+rng.uniform(-.5,.5)
        x=cx+rng.uniform(0,26000)*math.cos(ang);y=cy+rng.uniform(0,18000)*math.sin(ang)
        if any(math.hypot(x-px,y-py)<pr+4000 for px,py,pz,pr in peaks):continue
        h=rng.uniform(12000,38000);rad=rng.uniform(1000,2400)
        apron_height=h*.30
        h=ground(x,y)-300+(h-ground(x,y)+300)*.65
        talus('Mist spire %d %d talus'%(ci,i),x,y,apron_height,rad*3.6,2100+ci*10+i)
        pillar('Mist spire %d %d'%(ci,i),x,y,h,rad,800+ci*7+i)
        spires.append((x,y,h,rad))
# Two eroded buttresses form a real slot with no invisible boundary.
for side in (-1,1):pillar('Narrows buttress %d'%side,4500+side*8500,74000,18000,3600,49+side)

# Connected sandstone province and the southwest dune-only sea.
from yunsha_geology import build as build_geology, make_materials as geology_materials
build_geology(mesh, actor, ground, geology_materials(material, expr, custom, out))

# Grottoes excavated in one continuous mountain, with broad uncarved ribs.
from yunsha_escarpment import build as build_escarpment, front as cliff_front
living, temples, forum = build_escarpment(mesh, shifted_actor(-80000), u.load_asset(ROOT+'/Materials/M_AeolianOchre'), pigment)
# Atlantean dressing: temple facades, the flight-platform forum, hero columns,
# faint sandstone wall bands and carved doors set into the living grottoes.
from yunsha_atlantean import build as build_atlantean
try:
    build_atlantean(imported, place_asset, actor, material, mesh, ground, cliff_front,
                    living, temples, forum, expr, link, out, scalar, color)
except (AssertionError, RuntimeError) as _e:
    u.log_warning('YUNSHA_ATLANTEAN_SKIP (models not imported yet): ' + str(_e))
for i in range(54):
    y=rng.uniform(-67000,13000);x=cliff_front(y,0)-80000+rng.uniform(200,3800)
    fallen=place_asset('Escarpment fallen rock %d'%i,scan,x,y,ground(x,y)-100,rng.uniform(400,1500),rng.uniform(0,360))
    for slot in range(fallen.static_mesh_component.get_num_materials()):
        fallen.static_mesh_component.set_material(slot,u.load_asset(ROOT+'/Materials/M_AeolianOchre'))
for i,(x,y,z,r) in enumerate(peaks):
    for j in range(9):
        a=math.tau*j/9+rng.uniform(-.15,.15)
        place_asset('Summit weathered shoulder %d %d'%(i,j),scan,x+r*.77*math.cos(a),y+r*.77*math.sin(a),z-rng.uniform(550,1400),rng.uniform(750,1700),math.degrees(a))
for i in range(36):
    a=rng.uniform(0,math.tau);x=17500*math.cos(a);y=-52000+11600*math.sin(a)
    place_asset('Oasis exposed bedrock %d'%i,scan,x,y,ground(x,y)-100,rng.uniform(100,360),rng.uniform(0,360))

# Natural imported trees only where the concept permits them: oasis and summits.
# Nanite is requested on foliage so the cloud forest can be dense and cheap.
for name in ('Tree0','Tree1','Fir0'):
    sm=u.load_asset('/Game/Nature/SM_'+name)
    assert sm,'Missing retained Nature asset '+name
    enable_nanite(sm)
    a=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector());a.tags=['Yunsha'];a.set_actor_label('Yunsha canopy '+name)
    c=a.instances;c.set_static_mesh(sm);c.set_collision_profile_name('NoCollision')
    b=sm.get_bounds()
    locations=[]
    if name=='Tree1':
        for j in range(0):
            cx,cy=rng.choice(((1500,-43500),(-18500,-49000),(-2000,-65000),(24500,-46000),(23500,-54000)))
            ang=rng.uniform(0,math.tau);radius=rng.uniform(300,2400)
            x=cx+radius*math.cos(ang);y=cy+radius*math.sin(ang)
            if not u.Born2FlapYunsha.spring_contains(x,y):locations.append((x,y,ground(x,y),rng.uniform(1000,1700)))
    else:
        # Cloud forest: tree + fir on peak shoulders and the wider spire crowns,
        # so the cloud band is a real forest rather than five lonely trees.
        for x,y,z,r in peaks:
            for j in range(24):
                a0=rng.uniform(0,math.tau);rr=rng.uniform(r*.38,r*.68);locations.append((x+rr*math.cos(a0),y+rr*math.sin(a0),z,rng.uniform(650,1250)))
        for x,y,z,r in spires:
            if r<1800:continue
            for j in range(rng.randint(2,5)):
                a0=rng.uniform(0,math.tau);rr=rng.uniform(0,r*.5)
                locations.append((x+rr*math.cos(a0),y+rr*math.sin(a0),z,rng.uniform(500,950)))
    for x,y,z,h in locations:
        s=h/(2*b.box_extent.z);c.add_instance(u.Transform(location=u.Vector(x,y,z-s*(b.origin.z-b.box_extent.z)),rotation=u.Rotator(yaw=rng.uniform(0,360)),scale=u.Vector(s,s,s)),False)

from yunsha_summits import clear_landings
clear_landings()

# Standing clouds use volumetric fog, so flying into them has depth and no
# translucent sphere surface or disc silhouette. Uniform scales are required.
for i in range(10):
    x=rng.uniform(-48000,48000);y=rng.uniform(203000,410000)
    z=21000+.122*(y-203000)+rng.uniform(-2500,2500)
    a=u.EditorLevelLibrary.spawn_actor_from_class(u.LocalFogVolume,u.Vector(x,y,z))
    a.set_actor_label('Yunsha standing mist %d'%i);a.tags=['Yunsha','YunshaCloud']
    radius=rng.uniform(40,60);a.set_actor_scale3d(u.Vector(radius,radius,radius))
    c=a.get_component_by_class(u.LocalFogVolumeComponent)
    c.set_editor_property('radial_fog_extinction',.018)
    c.set_editor_property('height_fog_extinction',0.)
    c.set_editor_property('height_fog_falloff',3.)
    c.set_editor_property('fog_albedo',u.LinearColor(.80,.86,.9,1))

# Silver mirror-wadis emerge only in monsoon; no second permanent oasis.
for i in range(5):
    x=11000+2300*math.sin(i);y=-18000+i*23000;z=ground(x,y)+6
    rim=[(x+2400*math.cos(j*math.tau/48),y+650*math.sin(j*math.tau/48)) for j in range(48)]
    verts=[(x,y,z)]+[(px,py,ground(px,py)+6) for px,py in rim]
    tris=[(0,1+j,1+(j+1)%48) for j in range(48)]
    actor('Silver mirror wadi',mesh('MirrorWadi%d'%i,verts,tris,mirror,False),collision=False,tags=['YunshaMirror'])

# Original, reproducible audio. No network, numpy or platform-specific encoder.
source=HERE.parent/'Saved/GeneratedYunsha';source.mkdir(parents=True,exist_ok=True)
for name,seconds in [('DesertWind',12),('WindHarp',12),('TempleBell',6)]:
    rate=22050;data=bytearray();noise=0.;rr=random.Random(2200)
    for i in range(rate*seconds):
        t=i/rate;noise=.97*noise+.03*rr.uniform(-1,1)
        if name=='DesertWind':v=.65*noise*(.7+.3*math.sin(math.tau*t/seconds))+.015*math.sin(math.tau*55*t)
        elif name=='WindHarp':v=sum(math.sin(math.tau*f*t+p)*.045 for f,p in [(110,0),(165,.6),(220,1.2),(293,1.8)])*(.65+.35*math.sin(math.tau*t/seconds))+.12*noise
        else:v=sum(math.sin(math.tau*f*t)*math.exp(-t*d)*a for f,d,a in [(440,.7,.3),(1188,1.2,.14),(2376,1.8,.08)])*min(1,t*100)
        fade=min(1,t*10,(seconds-t)*10);data.extend(struct.pack('<h',int(max(-1,min(1,v*fade))*32767)))
    path=source/(name+'.wav')
    with wave.open(str(path),'wb') as f:f.setnchannels(1);f.setsampwidth(2);f.setframerate(rate);f.writeframes(data)
    task=u.AssetImportTask();task.filename=str(path);task.destination_path=ROOT+'/Audio';task.destination_name=name;task.automated=True;task.replace_existing=True;task.save=True;A.import_asset_tasks([task])
    sound=u.load_asset(ROOT+'/Audio/'+name);assert sound;sound.set_editor_property('looping',name!='TempleBell');E.save_loaded_asset(sound)

def apply_post_process():
    """Unbound post-process volume. Yunsha is the brightest biome in the game:
    its high-albedo sand plus an 80 klx sun drive the default histogram
    auto-exposure dark (the meter balances to the blazing ground), which
    crushes the sky to near-black while the Lumen/SkyLight ambient reads far too
    hot. Lock exposure to a fixed value so the sky stays bright no matter how
    much sunlit sand fills the frame; ambient is reined in separately by the
    reduced SkyLight intensity below. Property names are UE5.9."""
    vol=u.EditorLevelLibrary.spawn_actor_from_class(u.PostProcessVolume,u.Vector(0,0,0))
    vol.set_actor_label('Yunsha PostProcess')
    vol.set_editor_property('unbound',True)
    s=vol.settings
    for k,v in (('auto_exposure_min_brightness',0.5),('auto_exposure_max_brightness',0.5)):
        try:s.set_editor_property(k,v)
        except Exception:pass
    try:s.set_editor_property('reflection_method',u.ReflectionMethod.RM_LUMEN)
    except Exception:pass
    try:vol.set_editor_property('settings',s)
    except Exception as e:u.log_warning('Yunsha post-process settings failed: '+str(e))

sun=u.EditorLevelLibrary.spawn_actor_from_class(u.DirectionalLight,u.Vector(0,0,80000),u.Rotator(pitch=-25,yaw=-75))
sun.light_component.set_mobility(u.ComponentMobility.MOVABLE);sun.light_component.set_intensity(80000);sun.light_component.set_atmosphere_sun_light(True)
sky=u.EditorLevelLibrary.spawn_actor_from_class(u.SkyLight,u.Vector());sky.light_component.set_mobility(u.ComponentMobility.MOVABLE);sky.light_component.set_editor_property('real_time_capture',True);sky.light_component.set_intensity(0.5)
u.EditorLevelLibrary.spawn_actor_from_class(u.SkyAtmosphere,u.Vector())
fog=u.EditorLevelLibrary.spawn_actor_from_class(u.ExponentialHeightFog,u.Vector());fog.component.set_editor_property('fog_density',.0018)
yunsha_sky_material()
apply_post_process()
views=[((33000,-85000,33000),(3000,-50000,1800)),((-22000,-70000,10000),(-43000,-55000,8000)),
       ((24000,18000,17000),(4500,14000,7000)),((45000,17000,48000),(-16000,39000,23000)),
       ((-16000,116000,65000),(-6500,126000,63000)),((17000,-69000,2000),(13000,-49000,1800)),
       ((13000,-39700,1220),(13000,-35500,1600)),
       ((-3500,-56100,1400),(1800,-50500,600)),
       ((74000,-40000,30000),(46000,-11000,-600)),
       ((46500,-12800,-1000),(46000,-12000,-1650)),
       ((36680,-10830,ground(136500,-10500)+240),(36500,-10500,ground(136500,-10500)+12)),
       ((36680,-10435,ground(136660,-10400)+30),(36660,-10400,ground(136660,-10400)+.5)),
       ((41000,-13820,ground(140900,-13700)+75),(40900,-13700,ground(140900,-13700)+20)),
       ((40055,-13065,ground(140000,-13000)+60),(40000,-13000,ground(140000,-13000)+1)),
       ((40840,-13750,ground(140820,-13720)+35),(40820,-13720,ground(140820,-13720)+1)),
       ((36770,-10640,ground(136740,-10600)+40),(36740,-10600,ground(136740,-10600)+3)),
       ((57000,-27500,4200),(52000,-22500,100)),
       ((48800,-23800,650),(48200,-21900,210))]
# If a scan had to leave a bench edge, keep its inspection camera with it.
for index,source in ((9,(46000,-12000)),(10,(36500,-10500)),(11,(36660,-10400)),(12,(40900,-13700)),(14,(40820,-13720)),(15,(36740,-10600))):
    x,y,z=fossil_placements[source];oldz=ground(source[0]+100000,source[1])
    views[index]=tuple((p[0]+x-source[0],p[1]+y-source[1],p[2]+z-oldz) for p in views[index])
views[1]=tuple((x-80000,y,z) for x,y,z in views[1])
views[2]=tuple((x,y+60000,z) for x,y,z in views[2])
for index in (3,4):
    views[index]=tuple((x*1.6,y*1.8+140000,z) for x,y,z in views[index])
for index in range(8,18):
    views[index]=tuple((x+100000,y,z) for x,y,z in views[index])
views.extend([((95000,-95000,8000),(125000,-55000,700)),
              ((-65000,-110000,18000),(15000,-40000,0)),
              ((70000,140000,8500),(95000,180000,800)),
              ((90000,-70000,ground(90000,-70000)+120),(90500,-69800,ground(90500,-69800)+20))])
# Ground-level wind-ripple checks, exposed sand and lee side.
for x,y in ((0,-95000),(82000,-6000)):
    views.append(((x,y,ground(x,y)+100),(x+250,y+160,ground(x+250,y+160)+8)))
from yunsha_geology import VIEWS as geology_views, TAG as geology_tag
views.extend(geology_views)
for i,(p,target) in enumerate(views):
    a=u.EditorLevelLibrary.spawn_actor_from_class(u.CameraActor,u.Vector(*p),u.MathLibrary.find_look_at_rotation(u.Vector(*p),u.Vector(*target)))
    a.tags=['YunshaView%d'%i]+([geology_tag] if i>=24 else []);a.set_actor_label('Yunsha view %d'%i)
u.EditorLevelLibrary.set_level_viewport_camera_info(u.Vector(*views[0][0]),u.MathLibrary.find_look_at_rotation(u.Vector(*views[0][0]),u.Vector(*views[0][1])))
assert u.EditorLoadingAndSavingUtils.save_map(world,ROOT+'/Maps/YUNSHA')
# Meshes are shared with the experimental MeshPartition recipe. Do not delete
# assets absent from this recipe: they may be referenced by its external actors.
u.log('YUNSHA_MAP_READY seed=221022 sky_temples=5 grotto_mouths=60')
if not globals().get('B2F_GENERATION_BATCH'):
    # Shutdown flush (UE 5.8 stock teardown bug): PythonScriptPlugin finalizes
    # Python at engine exit and its Py_Finalize pass crashes deep in
    # python311.dll (write AV after QUIT_EDITOR, process exit 3) when the
    # session leaves a large object graph behind -- the finalize GC deallocs
    # thousands of unreal wrapper objects against partially-torn-down module
    # state. Map/assets/metrics are already saved at this point, so shrink the
    # graph while the interpreter is still healthy: the finalize pass then has
    # no dealloc storm left to corrupt.
    import gc as _gc
    _keep = {'u', 'E', '_gc'}
    for _n in list(globals()):
        if not _n.startswith('_') and _n not in _keep:
            globals().pop(_n, None)
    _gc.collect()
    u.SystemLibrary.collect_garbage()
    _gc.collect()
    u.SystemLibrary.execute_console_command(None, 'quit')