"""Build the lit-colour sand volume ray marcher used by the Yunsha weather actor."""
import unreal as u

name = 'M_WindblownSandVolume'
folder = '/Game/Weather/Materials'
lib = u.MaterialEditingLibrary
mat = u.load_asset(folder + '/' + name) if u.EditorAssetLibrary.does_asset_exist(folder + '/' + name) else u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Material,u.MaterialFactoryNew())
lib.delete_all_material_expressions(mat)
mat.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property('two_sided',True)
mat.set_editor_property('disable_depth_test',True)
def node(kind):
    return lib.create_material_expression(mat,kind)
def scalar(name,default):
    n=node(u.MaterialExpressionScalarParameter)
    n.set_editor_property('parameter_name',name)
    n.set_editor_property('default_value',default)
    return n
march=node(u.MaterialExpressionCustom)
march.set_editor_property('output_type',u.CustomMaterialOutputType.CMOT_FLOAT1)
sources=dict(P=node(u.MaterialExpressionWorldPosition),C=node(u.MaterialExpressionCameraPositionWS),
             O=node(u.MaterialExpressionObjectPositionWS),R=scalar('Radius',1500),
             D=scalar('Density',0),T=node(u.MaterialExpressionTime),Depth=node(u.MaterialExpressionSceneDepth))
pins=[]
for k in sources:
    pin=u.CustomInput()
    pin.set_editor_property('input_name',k)
    pins.append(pin)
march.set_editor_property('inputs',pins)
march.set_editor_property('code',"""
float3 dir=normalize(P-C), oc=C-O;
float b=dot(oc,dir), h=b*b-dot(oc,oc)+R*R;
if(h<=0) return 0;
float t0=max(0.,-b-sqrt(h)), t1=min(-b+sqrt(h),Depth/max(.01,dot(dir,ResolvedView.ViewForward)));
float stepLen=max(0.,t1-t0)/16., optical=0;
for(int i=0;i<16;++i){
 float3 p=(oc+dir*(t0+(i+.5)*stepLen))/R;
 float envelope=saturate(1.-dot(p,p));
 float3 q=p*4.+float3(O.xy*.0004,T*.13);
 float n=0., amp=.55;
 for(int k=0;k<3;++k){
  float3 f=frac(q); f=f*f*(3.-2.*f);
  float3 id=floor(q); float j=dot(id,float3(1,57,113));
  float4 a=frac(sin(j+float4(0,1,57,58))*43758.5453);
  float4 v=lerp(a,frac(sin(j+float4(113,114,170,171))*43758.5453),f.z);
  n+=amp*lerp(lerp(v.x,v.y,f.x),lerp(v.z,v.w,f.x),f.y);
  q=q*2.08+5.73; amp*=.5;
 }
 optical+=envelope*envelope*saturate((n-.29)*3.)*stepLen/R;
}
return 1.-exp(-optical*D*2.);
""")
for k,v in sources.items():
    assert lib.connect_material_expressions(v,'',march,k)
color=node(u.MaterialExpressionVectorParameter)
color.set_editor_property('parameter_name','Inscatter')
color.set_editor_property('default_value',u.LinearColor(.66,.38,.16,1))
# Draw only the far face; the integration also works from inside the volume.
side=node(u.MaterialExpressionTwoSidedSign)
mask=node(u.MaterialExpressionIf)
zero=node(u.MaterialExpressionConstant)
for a,b in [(side,'A'),(zero,'B'),(zero,'AGreaterThanB'),(march,'ALessThanB')]:
    assert lib.connect_material_expressions(a,'',mask,b)
assert lib.connect_material_property(mask,'',u.MaterialProperty.MP_OPACITY)
assert lib.connect_material_property(color,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
errors=lib.recompile_material(mat)
if errors:
    raise RuntimeError(str(errors))
assert u.EditorAssetLibrary.save_loaded_asset(mat)
