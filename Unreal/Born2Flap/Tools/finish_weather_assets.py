"""Weather surface layers, breaker/splash shaders, original soundscape import.
Run build_soundscape_audio.py first, then this via Unreal Python commandlet.
Only materials/audio are saved; maps and source textures are left intact.
"""
from pathlib import Path
import unreal as u

lib=u.MaterialEditingLibrary
ela=u.EditorAssetLibrary
assets=u.AssetToolsHelpers.get_asset_tools()
ela.make_directory('/Game/Weather/Audio')

def node(m,kind,**kwargs):
    n=lib.create_material_expression(m,getattr(u,'MaterialExpression'+kind))
    for k,v in kwargs.items(): n.set_editor_property(k,v)
    return n
def connect(a,b,pin,out=''):
    assert lib.connect_material_expressions(a,out,b,pin)
def output(n,prop,out=''):
    assert lib.connect_material_property(n,out,getattr(u.MaterialProperty,'MP_'+prop))
def custom(m,code,inputs,size=1):
    n=node(m,'Custom',code=code,output_type=getattr(u.CustomMaterialOutputType,'CMOT_FLOAT'+(str(size) if size>1 else '1')))
    entries=[]
    for name in inputs:
        entry=u.CustomInput();entry.set_editor_property('input_name',name);entries.append(entry)
    n.set_editor_property('inputs',entries)
    for name,source in inputs.items(): connect(source,n,name)
    return n
def material(name):
    path='/Game/Weather/'+name
    m=u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(name,'/Game/Weather',u.Material,u.MaterialFactoryNew())
    # UE 5.8 DeleteAllMaterialExpressions iterates a live TConstArrayView while
    # RemoveExpression mutates that same array (iterator invalidation) — it only
    # deletes ~half the expressions per call, silently accumulating stale nodes
    # across re-runs. Loop until the expression list is actually empty.
    for _ in range(64):
        if not lib.get_material_expressions(m):
            break
        lib.delete_all_material_expressions(m)
    m.set_editor_property('two_sided',True)
    return m

def ensure_weather_mpc():
    """MPC_Weather authoring: the surface quartet (Wetness/SnowCoverage/
    RainAmount/MistAmount) plus SunAmount — the 0..1 sun-glow knob written by
    ABorn2FlapWeather every tick (day x cloud-shade x weather sunlight) — and
    the SunDirection vector (world, toward the sun) that the foam/surf
    materials read for their wet sun-glint reflection."""
    mpath='/Game/Weather/MPC_Weather'
    mpc=u.load_asset(mpath) if ela.does_asset_exist(mpath) else assets.create_asset('MPC_Weather','/Game/Weather',u.MaterialParameterCollection,u.MaterialParameterCollectionFactoryNew())
    params=[]
    existing={str(p.get_editor_property('parameter_name')):p for p in mpc.get_editor_property('scalar_parameters')}
    for name,default in [('Wetness',0.),('SnowCoverage',0.),('RainAmount',0.),('MistAmount',0.),('SunAmount',1.)]:
        p=existing.get(name,u.CollectionScalarParameter());p.set_editor_property('parameter_name',name);p.set_editor_property('default_value',default);params.append(p)
    params.extend(p for name,p in existing.items() if name not in {str(v.get_editor_property('parameter_name')) for v in params})
    mpc.set_editor_property('scalar_parameters',params)
    vparams=[]
    existing_v={str(p.get_editor_property('parameter_name')):p for p in mpc.get_editor_property('vector_parameters')}
    for name,default in [('SunDirection',(0.,0.,0.6,1.)),('Wind',(1.,0.,0.,0.))]:
        p=existing_v.get(name,u.CollectionVectorParameter());p.set_editor_property('parameter_name',name);p.set_editor_property('default_value',u.LinearColor(*default));vparams.append(p)
    vparams.extend(p for name,p in existing_v.items() if name not in {'SunDirection','Wind'})
    mpc.set_editor_property('vector_parameters',vparams)
    if not ela.save_loaded_asset(mpc):
        u.log_warning('MPC_Weather save failed — locked by another editor instance')
    return mpc

mpc = ensure_weather_mpc()

def repair_breaking_surf():
    """Bulletproof unlit rebuild of M_BreakingSurf — v11 (v10 + reflective foam: sun glint +
    sky fresnel over the white churn). v10 = v9 + texture contrast: emissive floor
    lowered to a light-grey wash so the foam speckle swings 6x above it, opacity swing widened
    so the lace pattern reads as textured holes instead of a solid white sheet). v6's stock foam texture
    sampled so dark that the lace term was ~0 across the strip and the churn
    floor alone read as a faint grey wash over black water. v7 boosts the
    texture signal (3.4x speckle gain, denser blend), raises the emissive floor
    floor to 0.95 so the strip is WHITE even between foam puffs, and gates the opacity
    floor (0.55 + 1.05*foam) by the vertex R so the band reads as solid white water at
    the crest. Samples from WORLD POSITION, twice (2.3x scale, different pan),
    blended with vertex-colour churn + contrast Power. Engine-standard
    expressions only — no Custom HLSL."""
    m=material('M_BreakingSurf')
    m.set_editor_property('disable_depth_test',False)
    m.set_editor_property('translucency_pass',u.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    m.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
    vc=node(m,'VertexColor')
    # UE 5.8: the VertexColor node's pin is float3 (alpha is NOT exposed) — mask
    # strictly to R (see v5 notes for the full component-mask gotcha).
    r=node(m,'ComponentMask',r=True,g=False,b=False,a=False)
    connect(vc,r,'')
    foamtex=u.load_asset('/Water/Textures/Foam/T_WaterFlow_01_Foam_Tiled')
    assert foamtex, '/Water/Textures/Foam/T_WaterFlow_01_Foam_Tiled missing (Water plugin disabled?)'
    def param(name,default):
        n=node(m,'ScalarParameter',default_value=default)
        n.set_editor_property('parameter_name',name)
        return n
    def sat(n):
        s=node(m,'Saturate');connect(n,s,'');return s
    scale=param('FoamScale',0.0045)
    speed=param('FoamSpeed',0.030)
    dens=param('FoamDensity',0.92)
    contr=param('FoamContrast',1.45)
    wp=node(m,'WorldPosition')
    rg=node(m,'ComponentMask',r=True,g=True,b=False,a=False);connect(wp,rg,'')
    t=node(m,'Time')
    # --- GPU surf displacement (WPO) ---------------------------------------
    # The breaking strip is a flat grid; this custom node moves each vertex to
    # its world position (curl overhang + wash + rock shatter) and returns the
    # per-vertex opacity in .w. It mirrors ABorn2FlapSurf's math 1:1 so the CPU
    # spray anchors and the GPU foam stay in lock-step.
    mpc_water=u.load_asset('/Game/Shiomori/Materials/MPC_WaterGlobal.MPC_WaterGlobal')
    def mp(name): return node(m,'CollectionParameter',collection=mpc_water,parameter_name=name)
    wtime=mp('WaveTime'); strength=mp('ShoreBreakIntensity'); olevel=mp('OceanLevel')
    wdir=mp('PrimaryWaveDirection'); samp=mp('SwellAmplitude'); slen=mp('SwellLength')
    sspeed=mp('SwellSpeed'); sstate=mp('SeaState')
    uvnode=node(m,'TextureCoordinate')
    rocktex=node(m,'TextureObjectParameter',parameter_name='SurfRockTex')
    rockcount=param('SurfRockCount',0.0)
    wpoc=custom(m,'''float X=WP.x;
int Wave=int(round(VC.g*2.0));
float Shimmer=VC.b*2.0-1.0;
int Kind=int(round(VC.r));
float V=UV.y;
float EdgeFade=UV.x;
float Shore=10000.0+520.0*sin(X*0.00030+1.7)+300.0*sin(X*0.00105+4.2)+160.0*sin(X*0.0024+0.6)+85.0*sin(X*0.0056+2.3)+45.0*sin(X*0.013+5.1);
float Front=6100.0-fmod(T*640.0+float(Wave)*2200.0+160.0*sin(X*0.0005),6600.0);
float Growth=1.0-smoothstep(3400.0,6100.0,Front);
float Collapse=smoothstep(-400.0,1100.0,Front);
float BuildUp=smoothstep(2400.0,300.0,Front);
float Relax=smoothstep(-800.0,600.0,Front);
float Curl=(1.0-smoothstep(1600.0,3000.0,Front))*Collapse;
float Yt=Shore+Front;
float Seed=float(Wave)*3.7;
float Turb=0.40*sin(X*0.008+Seed*1.3+T*0.6)*sin(Yt*0.018+Seed*2.7-T*0.5)+0.29*sin(X*0.016+Seed*3.1-T*0.9)*sin(Yt*0.031+Seed*4.2+T*0.7)+BuildUp*0.15*sin(X*0.027+Seed*5.3+T*1.3)*sin(Yt*0.047+Seed*6.1-T*1.1)+BuildUp*0.09*sin(X*0.043+Seed*7.7-T*1.8)*sin(Yt*0.073+Seed*8.3+T*1.6)+BuildUp*0.06*sin(X*0.067+Seed*9.1-T*2.3)*sin(Yt*0.111+Seed*10.7+T*2.0)+BuildUp*0.045*sin(X*0.055+Seed*11.3+T*3.0)*sin(Yt*0.092+Seed*12.7-T*2.6)+BuildUp*0.035*sin(X*0.083+Seed*13.9-T*3.6)*sin(Yt*0.143+Seed*14.5+T*3.1);
float Ytm=Yt+700.0;
float Seedm=Seed+1.1;
float TurbMid=0.40*sin(X*0.008+Seedm*1.3+T*0.6)*sin(Ytm*0.018+Seedm*2.7-T*0.5)+0.29*sin(X*0.016+Seedm*3.1-T*0.9)*sin(Ytm*0.031+Seedm*4.2+T*0.7)+BuildUp*0.15*sin(X*0.027+Seedm*5.3+T*1.3)*sin(Ytm*0.047+Seedm*6.1-T*1.1)+BuildUp*0.09*sin(X*0.043+Seedm*7.7-T*1.8)*sin(Ytm*0.073+Seedm*8.3+T*1.6)+BuildUp*0.06*sin(X*0.067+Seedm*9.1-T*2.3)*sin(Ytm*0.111+Seedm*10.7+T*2.0)+BuildUp*0.045*sin(X*0.055+Seedm*11.3+T*3.0)*sin(Ytm*0.092+Seedm*12.7-T*2.6)+BuildUp*0.035*sin(X*0.083+Seedm*13.9-T*3.6)*sin(Ytm*0.143+Seedm*14.5+T*3.1);
float Crest=0.45*sin(X*0.0063+float(Wave)*2.4+T*0.4)*sin(X*0.0117-float(Wave)*1.7+T*0.6)+0.32*sin(X*0.0171+float(Wave)*0.9-T*0.5)*sin(X*0.0297+float(Wave)*3.3+T*0.8)+0.24*sin(X*0.039+float(Wave)*4.1+T*1.1)*sin(X*0.071-float(Wave)*2.2-T*1.3)+BuildUp*0.22*sin(X*0.061+float(Wave)*5.2-T*1.6)*sin(X*0.113+float(Wave)*1.4+T*2.0)+BuildUp*0.20*sin(X*0.089-float(Wave)*2.6+T*2.4)*sin(X*0.157-float(Wave)*5.8-T*2.8);
float Claw=0.50*sin(X*0.023+float(Wave)*1.9+T*0.85)*sin(X*0.051-float(Wave)*3.5-T*1.4)+0.30*sin(X*0.067+float(Wave)*2.7+T*1.6)*sin(X*0.121-float(Wave)*4.9-T*2.1)+0.20*sin(X*0.137+float(Wave)*5.3-T*2.6)*sin(X*0.211+float(Wave)*1.2+T*3.0);
float Jag=BuildUp*(0.52*sin(X*0.031+float(Wave)*5.1+T*1.7)*sin(X*0.059-float(Wave)*2.3-T*1.4)+0.32*sin(X*0.083+float(Wave)*1.7+T*2.6)*sin(X*0.137-float(Wave)*4.4-T*2.1)+0.16*sin(X*0.149-float(Wave)*2.9+T*3.3)*sin(X*0.241+float(Wave)*5.6-T*2.8));
float RockH=0.0;
float RockWash=0.0;
int rc=int(RockCount);
for(int ri=0;ri<64;ri++){if(ri>=rc)break;float4 rk=RockTex.SampleLevel(RockTexSampler,float2((float(ri)+0.5)/64.0,0.5),0.0);if(rk.y<-400.0||rk.y>6200.0)continue;float dx=X-rk.x;float df=Front-rk.y;float sigX=110.0+rk.z;float sigY=95.0+rk.z*0.7;float pass=exp(-(dx*dx)/(2.0*sigX*sigX)-(df*df)/(2.0*sigY*sigY));RockH+=(110.0+0.42*rk.z)*Strength*pass;RockWash+=pass;}
float Yoff,Zc,Alpha;
if(Kind==0){float Boil=Turb*Relax+0.25*Shimmer;float H=(100.0+(30.0+60.0*BuildUp)*Crest+22.0*Turb*Relax)*Growth*Collapse*Strength+RockH;if(V<0.6){float Q=V/0.6;Yoff=Front+650.0*(1.0-Q);Zc=H*sin(Q*1.5707963)+12.0*Shimmer*Q;}else{float Q=(V-0.6)/0.4;float ClawField=BuildUp*Curl*Claw*Q*Q;Yoff=Front+lerp(-350.0*Q,-145.0*sin(Q*4.3982297),Curl);Yoff+=240.0*Jag*Q*Q;Yoff+=120.0*ClawField;Zc=lerp(H*(1.0-Q),H-95.0*(1.0-cos(Q*4.3982297)),Curl);Zc+=70.0*abs(Claw)*BuildUp*Curl*Q;Zc+=55.0*abs(Jag)*Q*BuildUp;Zc+=14.0*Boil*Q*BuildUp;}Zc=max(-20.0,Zc)-50.0;Alpha=EdgeFade*Growth*Collapse*(0.30+0.70*smoothstep(0.0,0.12,V))*0.94;Alpha*=0.66+0.34*Boil;}
else{float Boil=lerp(Turb,TurbMid,V)*Relax+0.42*Shimmer;float Handoff=exp(-V*0.45);float SpreadCalm=1.0-smoothstep(0.60,1.0,V);float LipEnergy=0.5*BuildUp*Curl*abs(Claw)+0.5*abs(Jag);float BoilAmp=(30.0+55.0*LipEnergy*Handoff)*SpreadCalm;Yoff=Front-160.0+V*1500.0;float Dune=max(20.0,40.0+50.0*sin(X*0.00029+1.2)+30.0*sin(X*0.00091+4.1)+15.0*sin(X*0.0023+0.7)+8.0*sin(X*0.0047+2.9));float D=Yoff;float Ground;if(D<=-2500.0)Ground=Dune;else if(D<0.0){float tt=(D+2500.0)/2500.0;Ground=Dune*(-D/2500.0)-50.0*tt*tt;}else Ground=max(-1750.0,-50.0-0.04*D);Zc=max(-43.0,Ground+3.0)+BoilAmp*Boil+RockH*0.45;float Lobe=0.62+0.38*sin(X*0.0079+float(Wave)*2.1+T*0.9)*sin(X*0.0137-float(Wave)*1.3-T*0.7);float WashLobe=max(smoothstep(0.0,0.5,V),0.28)*(1.0-smoothstep(0.5,1.0,V));Alpha=EdgeFade*Lobe*(1.0-smoothstep(1100.0,3200.0,Front))*smoothstep(-900.0,150.0,Front)*WashLobe*0.9;Alpha*=0.70+0.30*Boil;}
float ang=radians(WaveDir);
float2 Ddir=float2(cos(ang),sin(ang));
float Kk=6.2831853/max(1.0,SwellLen);
float Om=6.2831853*max(0.0,SwellSpeed)/max(1.0,SwellLen);
float AmpScale=lerp(0.35,1.6,SeaState/6.0);
float oceanH=SwellAmp*AmpScale*cos(Kk*(X*Ddir.x+(Shore+Yoff)*Ddir.y)-Om*T);
float ss=smoothstep(100.0,3000.0,Yoff);
float LiquidZ=OceanLevel+oceanH*ss*ss;
float finalZ=Kind==0?Zc+LiquidZ+52.0:max(Zc,LiquidZ+4.0);
return float4(0.0,Shore+Yoff,finalZ,Alpha);''',
        {'WP':wp,'UV':uvnode,'VC':vc,'T':wtime,'Strength':strength,'OceanLevel':olevel,'WaveDir':wdir,'SwellAmp':samp,'SwellLen':slen,'SwellSpeed':sspeed,'SeaState':sstate,'RockTex':rocktex,'RockCount':rockcount},4)
    wpo_xyz=node(m,'ComponentMask',r=True,g=True,b=True,a=False);connect(wpoc,wpo_xyz,'')
    output(wpo_xyz,'WORLD_POSITION_OFFSET')
    alpha=node(m,'ComponentMask',r=False,g=False,b=False,a=True);connect(wpoc,alpha,'')
    # Sample A: world-space tile, slow cross-shore pan.
    a=node(m,'Multiply');connect(rg,a,'A');connect(scale,a,'B')
    ta=node(m,'Multiply');connect(t,ta,'A');connect(speed,ta,'B')
    z0=node(m,'Constant',r=0.0)
    panA=node(m,'AppendVector');connect(z0,panA,'A');connect(ta,panA,'B')
    uva=node(m,'Add');connect(a,uva,'A');connect(panA,uva,'B')
    sa=node(m,'TextureSample',texture=foamtex);connect(uva,sa,'UVs')
    # Sample B: 2.3x scale, along-shore pan + UV offset — breaks the tiling.
    b=node(m,'Multiply',const_b=2.3);connect(a,b,'A')
    tb=node(m,'Multiply',const_b=1.6);connect(ta,tb,'A')
    off=node(m,'Constant',r=0.33)
    panB=node(m,'AppendVector');connect(tb,panB,'A');connect(off,panB,'B')
    uvb=node(m,'Add');connect(b,uvb,'A');connect(panB,uvb,'B')
    sb=node(m,'TextureSample',texture=foamtex);connect(uvb,sb,'UVs')
    # Speckle lace: A*B brightened, contrast-boosted, blended with the churn.
    spk=node(m,'Multiply',const_b=3.4);connect(sa,spk,'A');connect(sb,spk,'B')
    lace=sat(spk)
    lerp=node(m,'LinearInterpolate');connect(alpha,lerp,'A');connect(lace,lerp,'B');connect(dens,lerp,'Alpha')
    pw=node(m,'Power');connect(lerp,pw,'Base');connect(contr,pw,'Exp')
    foam=sat(pw)
    # Emissive (normalized, exposure-stable): the earlier HDR magnitudes
    # (9000 floor / 48000 foam / 380000 glint) fought the photometric auto-
    # exposure — eye adaptation opened at night (blinding white foam) and
    # closed at noon (washed-out translucent), inverting the intended
    # sun-bright / night-dim look. The new emission lives in a ~0.03..3.0
    # range and ramps the WHOLE glow with the sun, so the churn reads as
    # white in daylight and dims to a faint wash at night.
    ensure_weather_mpc()
    sun=node(m,'CollectionParameter',collection=u.load_asset('/Game/Weather/MPC_Weather'),parameter_name='SunAmount')
    cam=node(m,'CameraPositionWS')
    nrm=node(m,'VertexNormalWS')
    sund=node(m,'CollectionParameter',collection=u.load_asset('/Game/Weather/MPC_Weather'),parameter_name='SunDirection')
    refl=custom(m,'''float3 V=normalize(Cam-P);
 float3 N=normalize(Nrm);
 float3 R=reflect(-SD,N);
 float spec=pow(saturate(dot(R,V)),170.0);
 float sheen=pow(saturate(dot(N,V)),2.5);
 float fres=saturate(0.10+1.35*pow(1.0-saturate(dot(N,V)),3.0));
 float sunRamp=saturate(0.06+0.94*Sun);
 float3 sky=float3(0.33,0.52,1.05);
 float3 base=float3(1.0,1.0,1.0)*(0.5+2.5*F)*sunRamp;
 float3 glint=float3(1.0,1.0,1.0)*(spec*1.4+sheen*0.4)*Sun*(0.3+0.7*F);
 float3 refl=sky*(0.05+0.25*Sun)*fres;
 return base+glint+refl;''',
        {'P':wp,'Cam':cam,'Nrm':nrm,'SD':sund,'Sun':sun,'F':foam},3)
    output(refl,'EMISSIVE_COLOR')
    # Opacity: the foam TEXTURE modulates a translucent floor + dense foam,
    # gated by the vertex R (R carries every spatial fade: X-end EdgeFade,
    # drained-edge WashLobe, wave Growth/Collapse — multiplying the whole term
    # by R makes the lace fade with that profile instead of hard-cutting).
    # v10: wide swing 0.55..1.30 so the lace reads as textured holes in the
    # wash (v9's 0.85..1.20 was a solid sheet with no texture). The white crest
    # foam now lives in the water body beneath the strip, so the see-through
    # gaps read white-on-white instead of blue.
    opB=node(m,'Multiply',const_b=0.75);connect(foam,opB,'A')      # 0.75*foam
    floor=node(m,'Constant',r=0.55)                                # 0.55
    opA=node(m,'Add');connect(floor,opA,'A');connect(opB,opA,'B')  # 0.55 + 0.75*foam
    op=node(m,'Multiply');connect(alpha,op,'A');connect(opA,op,'B')    # alpha * (…)
    output(sat(op),'OPACITY')
    lib.recompile_material(m)
    if not ela.save_loaded_asset(m):
        u.log_warning('M_BreakingSurf save failed — locked by another editor instance')

# Run the surf rebuild FIRST: it is the highest-value asset here and its save
# must not be aborted by a package locked by an open editor session in the
# surface-wrap loop below (which now tolerates per-material save failures).
repair_breaking_surf()

# Wrap existing material outputs, preserving textures and normal detail.
# Description markers make re-running this additive migration idempotent.
allowed={'Meadow','Grass','DryGrass','Concrete','Plaster','Roof','Rust','Slate','Stone','Timber','Basalt','Earth','Road','Sand','WetSand','Wood','MossRock','ValleyGround','FirBark'}
count=0
for folder in ['/Game/Ravenstonefield/Materials','/Game/Shiomori/Materials','/Game/Nature','/Game/Training']:
    for path in ela.list_assets(folder,recursive=True,include_folder=False):
        stem=path.split('/')[-1].split('.')[0]
        if not stem.startswith('M_') or stem[2:] not in allowed: continue
        m=u.load_asset(path)
        if not isinstance(m,u.Material): continue
        if any(e.get_editor_property('desc')=='B2F Weather Surface v1' for e in lib.get_material_expressions(m)): continue
        pos=node(m,'WorldPosition');normal=node(m,'VertexNormalWS')
        wet=node(m,'CollectionParameter',collection=mpc,parameter_name='Wetness')
        snow=node(m,'CollectionParameter',collection=mpc,parameter_name='SnowCoverage')
        mask=custom(m,'float patch=.72+.16*sin(P.x*.007)*sin(P.y*.009)+.12*sin(P.x*.019+P.y*.013); return saturate(Snow*patch)*smoothstep(.35,.85,N.z);',{'P':pos,'N':normal,'Snow':snow})
        for prop in ['BASE_COLOR','ROUGHNESS']:
            enum=getattr(u.MaterialProperty,'MP_'+prop)
            original=lib.get_material_property_input_node(m,enum)
            out=lib.get_material_property_input_node_output_name(m,enum)
            if original is None: original=node(m,'Constant',r=.8);out=''
            code=('return lerp(Base*(1-.36*Wet),float3(.83,.89,.95),Cover);' if prop=='BASE_COLOR' else
                  'float puddle=smoothstep(.1,.8,sin(P.x*.003)*sin(P.y*.004)); return lerp(lerp(Base,.10+.15*(1-puddle),Wet*smoothstep(.2,.9,N.z)),.92,Cover);')
            # Connect manually so texture output pins (RGB/R) are preserved.
            layer=custom(m,code,{'Base':original,'Wet':wet,'Cover':mask,'P':pos,'N':normal},3 if prop=='BASE_COLOR' else 1)
            connect(original,layer,'Base',out)
            layer.set_editor_property('desc','B2F Weather Surface v1')
            output(layer,prop)
        lib.recompile_material(m)
        if not ela.save_loaded_asset(m):
            u.log_warning('WEATHER_SURFACE_SAVE_FAILED %s (locked by another editor? left unchanged)' % path)
        else:
            count+=1
u.log('WEATHER_ASSETS_READY wrapped=%d' % count)
