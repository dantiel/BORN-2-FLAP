"""Render transported secondary foam concentration on the actual water surface."""
import unreal as u
L=u.MaterialEditingLibrary

def attach_foam_film(m,surface_mask=None):
    marker='B2F_SECONDARY_FOAM_FILM'
    existing=next((e for e in L.get_material_expressions(m) if str(e.get_editor_property('desc'))==marker),None)
    code="""
float2 uv=(P.xy-Origin.xy)/max(Size.xy,1)+.5;
float inside=smoothstep(0,.025,uv.x)*(1-smoothstep(.975,1,uv.x))
            *smoothstep(0,.025,uv.y)*(1-smoothstep(.975,1,uv.y));
float4 field=Grid.SampleLevel(GridSampler,clamp(uv,0.001,0.999),0);
float concentration=max(0,field.b);
struct FoamNoise {
    float Hash(float2 p) { return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
    float Value(float2 p) {
        float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);
        return lerp(lerp(Hash(i),Hash(i+float2(1,0)),f.x),lerp(Hash(i+float2(0,1)),Hash(i+1),f.x),f.y);
    }
};
FoamNoise N;
// These material coordinates are transported by the same solver as density.
// A continuous warped noise contour forms connected filaments, without tiles,
// polygon bubbles, per-particle boundaries or arbitrary scrolling UVs.
float2 q=field.rg;
q+=float2(N.Value(q*.19),N.Value(q*.19+17))*3.5;
float n=.53*N.Value(q*.63)+.29*N.Value(q*1.51)+.18*N.Value(q*3.71);
float strands=1-smoothstep(.025,.105,abs(n-.5));
float film=smoothstep(.018,.19,concentration)*strands*.78;
float churn=smoothstep(.28,.78,concentration)*smoothstep(.38,.66,n)*.65;
float coverage=saturate(film+churn)*inside*Enabled*SurfaceMask;
float3 foam=float3(.82,.88,.92)/max(Exposure,.0001);
return float4(lerp(Original,foam,coverage),max(Opacity,coverage*.96));
"""
    if existing:
        existing.set_editor_property('code',code)
        inputs=list(existing.get_editor_property('inputs'))
        if 'SurfaceMask' not in [str(i.get_editor_property('input_name')) for i in inputs]:
            entry=u.CustomInput();entry.set_editor_property('input_name','SurfaceMask');inputs.append(entry)
            existing.set_editor_property('inputs',inputs)
            mask=surface_mask or L.create_material_expression(m,u.MaterialExpressionConstant)
            if not surface_mask:mask.set_editor_property('r',1)
            assert L.connect_material_expressions(mask,'',existing,'SurfaceMask')
        return
    def node(kind,**props):
        n=L.create_material_expression(m,getattr(u,'MaterialExpression'+kind))
        for k,v in props.items():n.set_editor_property(k,v)
        return n
    original=L.get_material_property_input_node(m,u.MaterialProperty.MP_EMISSIVE_COLOR)
    opacity=L.get_material_property_input_node(m,u.MaterialProperty.MP_OPACITY)
    original_out=L.get_material_property_input_node_output_name(m,u.MaterialProperty.MP_EMISSIVE_COLOR)
    opacity_out=L.get_material_property_input_node_output_name(m,u.MaterialProperty.MP_OPACITY)
    assert original and opacity
    args={'Original':original,'Opacity':opacity,'P':node('WorldPosition'),
          'Exposure':node('EyeAdaptation'),
          'Grid':node('TextureObjectParameter',parameter_name='SurfFoamGrid',texture=u.load_asset('/Engine/EngineResources/Black')),
          'Origin':node('VectorParameter',parameter_name='SurfFoamOrigin',default_value=u.LinearColor(0,13000,-50,0)),
          'Size':node('VectorParameter',parameter_name='SurfFoamSize',default_value=u.LinearColor(24000,12000,0,0)),
          'Enabled':node('ScalarParameter',parameter_name='SurfFoamEnabled',default_value=0),
          'SurfaceMask':surface_mask or node('Constant',r=1)}
    film=node('Custom',code=code,output_type=u.CustomMaterialOutputType.CMOT_FLOAT4,desc=marker)
    inputs=[]
    for key in args:
        entry=u.CustomInput();entry.set_editor_property('input_name',key);inputs.append(entry)
    film.set_editor_property('inputs',inputs)
    for key,value in args.items():
        out=original_out if key=='Original' else opacity_out if key=='Opacity' else ''
        assert L.connect_material_expressions(value,out,film,key)
    rgb=node('ComponentMask',r=True,g=True,b=True,a=False)
    alpha=node('ComponentMask',r=False,g=False,b=False,a=True)
    assert L.connect_material_expressions(film,'',rgb,'')
    assert L.connect_material_expressions(film,'',alpha,'')
    assert L.connect_material_property(rgb,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
    assert L.connect_material_property(alpha,'',u.MaterialProperty.MP_OPACITY)
