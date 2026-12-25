"""Whitewater material for the grid-driven secondary simulation, not shore dots."""
import unreal as u
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from gerstner_hlsl import HEIGHT_INLINE, SHORE_EDGE
PROFILE=(Path(__file__).resolve().parent/"surf_profile.hlsl").read_text()
L=u.MaterialEditingLibrary
E=u.EditorAssetLibrary
path='/Game/Shiomori/Fluid/M_FluidFoam'
m=u.load_asset(path) or u.AssetToolsHelpers.get_asset_tools().create_asset('M_FluidFoam','/Game/Shiomori/Fluid',u.Material,u.MaterialFactoryNew())
for _ in range(64):
    if not L.get_material_expressions(m):break
    L.delete_all_material_expressions(m)
m.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
m.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
m.set_editor_property('two_sided',True)
m.set_editor_property('used_with_niagara_sprites',True)
def node(kind,**props):
    n=L.create_material_expression(m,getattr(u,'MaterialExpression'+kind))
    for k,v in props.items():n.set_editor_property(k,v)
    return n
uv=node('TextureCoordinate')
color=node('ParticleColor')
exposure=node('EyeAdaptation')
white=node('Constant3Vector',constant=u.LinearColor(.82,.88,.92,1))
divide=node('Divide')
L.connect_material_expressions(white,'',divide,'A')
L.connect_material_expressions(exposure,'',divide,'B')
L.connect_material_property(divide,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
mask=node('Custom',output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,code='''
struct FoamNoise {
    float Hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
    float Value(float2 p) {
        float2 i=floor(p),f=frac(p); f=f*f*(3-2*f);
        return lerp(lerp(Hash(i),Hash(i+float2(1,0)),f.x),
                    lerp(Hash(i+float2(0,1)),Hash(i+1),f.x),f.y);
    }
};
FoamNoise N;
float2 p=UV*2-1;
float2 offset=float2(Seed*751.17,Seed*1231.73);
float2 q=p*4+offset;
q+=float2(N.Value(q*.7+Age),N.Value(q*.7-Age+13))*.9;
float n=.57*N.Value(q)+.29*N.Value(q*2.13)+.14*N.Value(q*4.37);
// Smooth turbulent fragments: no angular lobes, Voronoi walls or polygon rim.
float envelope=exp(-dot(p,p)*3.2)*(1-smoothstep(.70,1.0,max(abs(p.x),abs(p.y))));
float fragment=smoothstep(.22+Age*.16,.69,n);
float bubbles=lerp(.65,1.0,N.Value(q*7.7));
float surface=envelope*fragment*bubbles;
// Project the flight direction into this view. The spray contracts across
// the trajectory and disperses into a soft veil as each parcel ages.
float2 axis=float2(dot(Vel,ResolvedView.ViewRight),-dot(Vel,ResolvedView.ViewUp));
axis=normalize(axis+float2(0,.001));
float2 drop=float2(dot(p,float2(-axis.y,axis.x)),dot(p,axis));
float width=lerp(.095,.23,Seed);
float lengthScale=lerp(.22,.58,saturate(length(Vel)/900.));
float core=exp(-dot(drop/float2(width,lengthScale),drop/float2(width,lengthScale))*2.);
float veil=envelope*smoothstep(.15,.83,n);
float spray=.48*core*(1.-Age)+.20*veil*smoothstep(.06,.48,Age);
return lerp(spray,.82*surface,saturate(Phase.r))*Alpha
       *smoothstep(0,.045,Age)*(1-smoothstep(.45,1,Age));
''')
inputs=[]
for name in ('UV','Alpha','Age','Seed','Phase','Vel'):
    v=u.CustomInput();v.set_editor_property('input_name',name);inputs.append(v)
mask.set_editor_property('inputs',inputs)
L.connect_material_expressions(uv,'',mask,'UV')
assert L.connect_material_expressions(color,'A',mask,'Alpha')
assert L.connect_material_expressions(node('ParticleRelativeTime'),'',mask,'Age')
assert L.connect_material_expressions(node('ParticleRandom'),'',mask,'Seed')
assert L.connect_material_expressions(color,'RGB',mask,'Phase')
velocity=node('Multiply')
assert L.connect_material_expressions(node('ParticleDirection'),'',velocity,'A')
assert L.connect_material_expressions(node('ParticleSpeed'),'',velocity,'B')
assert L.connect_material_expressions(velocity,'',mask,'Vel')
L.connect_material_property(mask,'',u.MaterialProperty.MP_OPACITY)
lift=node('Custom',output_type=u.CustomMaterialOutputType.CMOT_FLOAT3,code=PROFILE+SHORE_EDGE+HEIGHT_INLINE+'''
float displacement=H*smoothstep(100.0,3000.0,P.y-edge);
float curlHeight=0;
float offshore=P.y-edge;
[branch] if(Phase.r>.5)
for(int wave=0;wave<3;++wave)
{
    float front=6100-fmod(WT*640+wave*2200+160*sin(P.x*.0005),6600);
    if(offshore<front-450 || offshore>front+660) continue;
    float3 a=Surf.Sample(P.x,WT,float(wave),0,Strength);
    for(int j=1;j<=12;++j)
    {
        float3 b=Surf.Sample(P.x,WT,float(wave),float(j)/12,Strength);
        if((offshore-a.x)*(offshore-b.x)<=0 && abs(b.x-a.x)>.01)
            curlHeight=max(curlHeight,lerp(a.y,b.y,saturate((offshore-a.x)/(b.x-a.x))));
        a=b;
    }
}
float dz=lerp(displacement,OceanLevel+displacement+curlHeight+2-P.z,saturate(Phase.r));
return float3(0,0,dz);
''')
mpc=u.load_asset('/Game/Shiomori/Materials/MPC_WaterGlobal')
args={'P':node('WorldPosition'),'Phase':color}
for short,parameter in {'Amp':'SwellAmplitude','WL':'SwellLength','CS':'SwellSpeed','Sea':'SeaState','Dir':'PrimaryWaveDirection','WT':'WaveTime','OceanLevel':'OceanLevel','Strength':'ShoreBreakIntensity'}.items():
    args[short]=node('CollectionParameter',collection=mpc,parameter_name=parameter)
inputs=[]
for name in args:
    v=u.CustomInput();v.set_editor_property('input_name',name);inputs.append(v)
lift.set_editor_property('inputs',inputs)
for name,source in args.items():assert L.connect_material_expressions(source,'',lift,name)
L.connect_material_property(lift,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
from water_render_clock import use_render_clock
use_render_clock(m)
errors=L.recompile_material(m)
assert not errors,errors
assert E.save_loaded_asset(m,only_if_is_dirty=False)
u.log('FLUID_FOAM_MATERIAL_READY')
