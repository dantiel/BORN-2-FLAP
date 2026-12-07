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
// Empty water and pixels outside the finite solver patch need no bubble noise.
[branch] if(Enabled<.001 || inside<.001 || SurfaceMask<.001 || (concentration<.003 && field.a<.003))
    return float4(Original,Opacity*SurfaceMask);
struct FoamNoise {
    float Hash(float2 p) {
        uint2 c=asuint(int2(p));
        uint h=c.x*1664525u+c.y*1013904223u;
        h^=h>>16; h*=2246822519u; h^=h>>13;
        return float(h & 0x00ffffffu)/16777216.0;
    }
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
float2 r=float2(q.y,-q.x)+float2(31.7,79.3);
float m=.57*N.Value(r*.57)+.27*N.Value(r*1.37)+.16*N.Value(r*3.13);
// Intersecting contour families form one branching network, not detached
// closed islands. Compression thickens its junctions; expansion opens holes.
float border=min(abs(n-.5),abs(m-.5));
float width=lerp(.012,.048,smoothstep(.02,.65,concentration));
float aa=max(fwidth(border)*1.25,.006);
float strands=1-smoothstep(width,width+aa,border);
float film=smoothstep(.006,.13,concentration)*strands*.88;
float churn=smoothstep(.32,.85,concentration)*.20;
// Dense, freshly aerated water at the lip opens into strands as freshness
// decays during transport. Fine variation never cuts holes in the fresh band.
float fresh=smoothstep(.04,.60,saturate(field.a));
// Multiscale cellular churn travels with the advected coordinates. Dense
// coverage remains continuous, while rolling light/shadow reveals aeration.
float boil=.52*N.Value(q*2.7)+.30*N.Value(q*7.3)+.18*N.Value(q*17.1);
float aerated=.90+.095*smoothstep(.15,.80,boil);
float coverage=lerp(saturate(film+churn),aerated,fresh)*inside*Enabled*SurfaceMask;
float3 foam=float3(.82,.88,.92)*lerp(1, .72+.34*boil,fresh)/max(Exposure,.0001);
return float4(lerp(Original,foam,coverage),max(Opacity*SurfaceMask,coverage*.96));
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
        if surface_mask:
            assert L.connect_material_expressions(surface_mask,'',existing,'SurfaceMask')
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
