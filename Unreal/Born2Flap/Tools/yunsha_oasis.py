"""Continuous fertile ground and open, mixed oasis planting; no perimeter wall."""
import math
import random
import unreal as u
from yunsha_sand import HLSL, RELIEF, DRY_COLOUR


_SAND_TEXTURE_ALBEDO = r'''
// Layered photographic desert sand: two world-space scales blended so the
// aeolian dunes read as real sand instead of flat colour. The mineral base
// only tints the photograph; no grass/moss photography is ever blended in.
float3 sdFine=Texture2DSample(S,SSampler,P.xy/360.0).rgb;
float3 sdBroad=Texture2DSample(S,SSampler,P.xy/2200.0+7.31).rgb;
float3 sdTex=lerp(sdFine,sdBroad,0.32);
float sdVar=relief.fbm(P.xy*0.00009)+0.5;
float3 dry=sdTex*lerp(float3(0.90,0.72,0.52),float3(1.06,0.86,0.62),sdVar);
'''

_BANK = r'''
float outer=length(P.xy/float2(15600,9600)-float2(0,-52000.0/9600.0));
float bank=1.0-smoothstep(0.0,0.10,abs(outer-1.0));
return dry*(1.0-0.12*bank);
'''


def ground_material(mat,expr,custom,out,sand_texture=None):
    # Sand terrain gets a photographic desert texture layered over the mineral
    # base (two world-space scales break tiling). Garden/moss callers pass
    # sand_texture=None and keep the pure procedural ground.
    if sand_texture:
        tex = u.load_asset(sand_texture)
        assert tex, sand_texture
        code = RELIEF + _SAND_TEXTURE_ALBEDO
        inputs = {'P': expr(mat, 'WorldPosition'),
                  'S': expr(mat, 'TextureObject', texture=tex)}
    else:
        code = RELIEF + DRY_COLOUR
        inputs = {'P': expr(mat, 'WorldPosition')}
    out(custom(mat, code + _BANK, inputs), 'BASE_COLOR')
    u.MaterialEditingLibrary.recompile_material(mat)
    u.EditorAssetLibrary.save_loaded_asset(mat)


def plant(imported,ground):
    rng=random.Random(251025)
    # Preserve broad east-west and north-south approaches, the palace passage,
    # the water itself and the lake pavilion's open flight volume.
    def clear(x,y):
        if u.Born2FlapYunsha.spring_contains(x,y) or ground(x,y)<90:return False
        if abs(x-13000)<2600 and -69000<y<-32500:return False
        if abs(x-13000)<5800 and abs(y+38000)<5800:return False
        if math.hypot(x-2500,y+48500)<2400:return False
        if abs(y+57500)<700 and x>0:return False
        return True
    groves=[(-17300,-52000),(-13500,-60000),(-10000,-43000),
            (-2000,-64000),(0,-41000),(21500,-54000),(23000,-44000),
            (4000,-54000),(5000,-45000),(-4000,-50500)]
    # A richer, more realistic mixed oasis: two broadleaf tree species, two
    # broadleaf understory plants (calathea + anthurium), a low grass and the
    # original fern/grass/meadow fill. Imported Nature variants that are absent
    # on a fresh checkout are skipped so the guaranteed core still generates.
    specs=[('Palm',imported('OasisPalm'),135,1000,1900),
           ('TreeJacaranda',u.load_asset('/Game/Nature/SM_Tree0'),80,900,1600),
           ('TreeIsland',u.load_asset('/Game/Nature/SM_Tree1'),90,700,1400),
           ('Calathea',u.load_asset('/Game/Nature/SM_Leaf0'),300,120,260),
           ('Anthurium',u.load_asset('/Game/Nature/SM_Leaf1'),260,100,220),
           ('Fern',u.load_asset('/Game/Nature/SM_Fern0'),650,65,155),
           ('GrassLow',u.load_asset('/Game/Nature/SM_Grass0'),900,30,75),
           ('Grass',u.load_asset('/Game/Nature/SM_Grass1'),1800,35,85),
           ('Meadow',u.load_asset('/Game/Nature/SM_Grass2'),1400,30,65)]
    for name,sm,count,low,high in specs:
        if not sm:continue
        a=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
        a.set_actor_label('Yunsha lush oasis '+name);a.tags=['Yunsha','YunshaOasisPlanting']
        c=a.instances;c.set_static_mesh(sm);c.set_collision_profile_name('BlockAll' if name=='Palm' else 'NoCollision')
        bounds=sm.get_bounds();placed=0
        for attempt in range(count*15):
            cx,cy=rng.choice(groves);r=rng.uniform(300,4400);angle=rng.uniform(0,math.tau)
            x=cx+r*math.cos(angle);y=cy+r*math.sin(angle)
            if not clear(x,y):continue
            # Keep planting off the lake promenade and scholar garden walks.
            bank=math.hypot(x/16700,(y+52000)/10800)
            if abs(bank-1)<.025:continue
            h=rng.uniform(low,high);s=h/(2*bounds.box_extent.z)
            c.add_instance(u.Transform(location=u.Vector(x,y,ground(x,y)-s*(bounds.origin.z-bounds.box_extent.z)),
                rotation=u.Rotator(yaw=rng.uniform(0,360)),scale=u.Vector(s,s,s)),False)
            placed+=1
            if placed==count:break
        assert placed==count,(name,placed,count)


def plant_lake(imported,ground,reeds=None):
    """Reeds ring the whole crescent shore with real lakeshore species —
    cattails, reed grass and sedge tufts — instead of Shiomori's grass. Lotus
    sits on the water itself (built in create_yunsha_map). Ground height selects
    the band, so planting hugs the actual waterline. Multi-part plants (cattail
    body + brown head) share one transform so they stay aligned."""
    rng=random.Random(110520)
    fern=u.load_asset('/Game/Nature/SM_Fern0');palm=imported('OasisPalm')
    def radius(x,y):return math.hypot(x/15600,(y+52000)/9600)
    def scatter(meshes,count,band,ground_lo,ground_hi,height_range,block):
        primary=meshes[0]
        batches=[]
        for sm in meshes:
            a=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
            a.set_actor_label('Yunsha lake shore '+sm.get_name());a.tags=['Yunsha','YunshaLakeShore']
            c=a.instances;c.set_static_mesh(sm);c.set_collision_profile_name('BlockAll' if block else 'NoCollision')
            batches.append(c)
        bounds=primary.get_bounds();placed=0
        for _ in range(count*18):
            if placed>=count:break
            x=rng.uniform(-17500,17500);y=rng.uniform(-62800,-41600)
            r=radius(x,y)
            if not(band[0]<r<band[1]):continue
            gh=ground(x,y)
            if not(ground_lo<gh<ground_hi):continue
            height=rng.uniform(*height_range);sc=height/(2*bounds.box_extent.z)
            z=gh-sc*(bounds.origin.z-bounds.box_extent.z)
            tr=u.Transform(location=u.Vector(x,y,z),rotation=u.Rotator(yaw=rng.uniform(0,360)),scale=u.Vector(sc,sc,sc))
            for c in batches:c.add_instance(tr,False)
            placed+=1
    # Reeds stand in the shallow water and at the exact waterline and cover the
    # entire shoreline (no clumping gaps); weeds/ferns fill the damp slope above;
    # palms anchor the high rim.
    if reeds:
        cattail=[reeds['cattail_body']]+([reeds['cattail_head']] if reeds.get('cattail_head') else [])
        scatter(cattail,900,(0.93,1.04),-40,25,(180,270),False)  # cattails in shallow water + waterline
        scatter([reeds['reed_plume']],1100,(0.95,1.06),-20,45,(150,210),False)                          # reed grass at the waterline
        scatter([reeds['sedge']],1500,(0.98,1.12),20,100,(45,90),False)                                 # rushes up the damp slope
    scatter([fern],700,(1.02,1.30),40,160,(50,140),False)                                                # leafy weeds up the bank
    scatter([palm],26,(1.06,1.45),90,180,(700,1400),True)                                                # palms on the high bank
    # Floating water-lily pads + low blooms sit ON the water near the shore.
    # They are flat, so a fixed scale replaces the height-derived scale the
    # emergent scatter uses (a flat pad has no vertical extent to derive from).
    if reeds and reeds.get('lily_pad'):
        pad_batches=[]
        for sm in (reeds['lily_pad'],reeds['lily_flower']):
            a=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
            a.set_actor_label('Yunsha lake lily '+sm.get_name());a.tags=['Yunsha','YunshaLakeFlora']
            c=a.instances;c.set_static_mesh(sm);c.set_collision_profile_name('NoCollision')
            pad_batches.append(c)
        placed=0
        for _ in range(2200):
            if placed>=240:break
            x=rng.uniform(-17200,17200);y=rng.uniform(-62600,-41800)
            r=radius(x,y)
            if not(0.88<r<1.0):continue
            if ground(x,y)>-4:continue
            sc=rng.uniform(.8,1.5);yaw=rng.uniform(0,360)
            tr=u.Transform(location=u.Vector(x,y,0),rotation=u.Rotator(yaw=yaw),scale=u.Vector(sc,sc,sc))
            for c in pad_batches:c.add_instance(tr,False)
            placed+=1
    # Emergent water plants in the shallow margin: pickerelweed (purple spike)
    # and arrowhead (broad leaves + white flower spike), base at local Z=0 on
    # the bed so the shared transform keeps stem and spike aligned.
    if reeds and reeds.get('pickerel_stem'):
        scatter([reeds['pickerel_stem'],reeds['pickerel_spike']],420,(0.93,1.02),-30,15,(150,215),False)
        scatter([reeds['arrow_leaf'],reeds['arrow_spike']],560,(0.95,1.06),-15,30,(55,80),False)