"""Moon Jade Palace and four scholar's gardens, in centimetres.

Imported architectural detail surrounds an unobstructed northbound flight
procession. Target pairs describe actual passages for runtime collision sweeps.
"""
import math
import random
import unreal as u


def build(imported, place, mesh, actor, material, ground, rock, expr, custom, out):
    hall=imported('GoldenHall');gate=imported('Paifang');bonsai=imported('Bonsai')
    horus_falcon=imported('HorusFalcon');horus_statuette=imported('HorusStatuette')
    stone=material('MoonJadeStone',(.66,.74,.65),'/Game/Nature/T_CampusMossStone_Diffuse')
    paving=material('GardenLimestone',(.74,.72,.62),'/Game/Shiomori/Textures/T_ConcreteWorn_Diffuse')
    moss=material('GardenMoss',(.50,.62,.37),'/Game/Nature/T_CampusGrass_Diffuse')
    rng=random.Random(241024)
    jade=material('CeladonGlaze',(.035,.34,.21),metal=.12)
    deep=material('CarvedNephrite',(.025,.16,.10),'/Game/Nature/T_CampusMossStone_Diffuse',metal=.08)
    lacquer=material('CinnabarLacquer',(.48,.20,.13),metal=.10)
    basalt=material('HorusBasalt',(.11,.11,.13),'/Game/Nature/T_CampusMossStone_Diffuse',metal=.22)
    # Mineral veins and a waxy polish distinguish jade from gold or green paint.
    out(custom(jade,'''float v=Texture2DSample(T,TSampler,P.xy/90).r;
float mineral=Texture2DSample(T,TSampler,P.yz/230).g;
return lerp(float3(.025,.19,.11),float3(.055,.29,.18),v*.65+mineral*.35);''',
        {'P':expr(jade,'WorldPosition'),'T':expr(jade,'TextureObject',texture=u.load_asset('/Game/Nature/T_CampusMossStone_Diffuse'))}),'BASE_COLOR')
    u.MaterialEditingLibrary.recompile_material(jade);u.EditorAssetLibrary.save_loaded_asset(jade)

    def passage(name,x,y,z,halfdepth,kind):
        for end,dy in [('Start',-halfdepth),('End',halfdepth)]:
            p=u.EditorLevelLibrary.spawn_actor_from_class(u.TargetPoint,u.Vector(x,y+dy,z))
            p.tags=['YunshaPassage'+end,name,kind];p.set_actor_label(name+' '+end)

    # Hall roof heights 45/60/90m, with progressively larger entrance openings
    # beneath much higher vaulted ceilings. Authored columns remain intact.
    halls=[('Moon Jade Great Hall',-38000,9000)]
    for name,y,h in halls:
        base=240
        building=place(name,hall,13000,y,base,h,tags=['YunshaArchitecture','YunshaPalaceHall'])
        for slot,item in enumerate(hall.static_materials):
            original=item.material_interface.get_name() if item.material_interface else ''
            if 'TempleGold' in original or original=='TempleRoof_MAT':building.static_mesh_component.set_material(slot,jade)
            elif 'Columns' in original or 'RedGold' in original:building.static_mesh_component.set_material(slot,lacquer)
        passage(name,13000,y,base+25/229.254*h,h*.56,'YunshaHallPassage')
        # The museum model is open underneath for viewing its interior. Fit a
        # limestone floor inside the existing plinth, with its own real collision.
        r=78/229.254*h;floor=base+7.7/229.254*h
        actor(name+' limestone floor',mesh(name+'Floor',
            [(13000-r,y-r,floor),(13000+r,y-r,floor),(13000+r,y+r,floor),(13000-r,y+r,floor)],
            [(0,1,2),(0,2,3)],paving),tags=['YunshaHallFloor'])
        # Concealed warm fixtures under the high beams illuminate the flight
        # volume without putting lamps or cables across the axial passage.
        for dx in (-1,1):
            for dy in (-1,1):
                light=u.EditorLevelLibrary.spawn_actor_from_class(u.RectLight,
                    u.Vector(13000+dx*h*.13,y+dy*h*.13,base+h*.34),u.Rotator(pitch=-90))
                light.set_actor_label(name+' concealed beam light');light.tags=['Yunsha']
                c=light.light_component;c.set_mobility(u.ComponentMobility.MOVABLE)
                c.set_editor_property('intensity_units',u.LightUnits.LUMENS)
                # Subtle warm fill under the high beams — bright enough to read
                # the vault, nowhere near sun-bright (the old quadratic term hit
                # 1.3M lumens across the hall and made the temple out-glow noon).
                c.set_intensity(6000*(h/4500));c.set_attenuation_radius(h*.7)
                c.set_editor_property('source_width',h*.08);c.set_editor_property('source_height',h*.08)
                c.set_editor_property('use_temperature',True);c.set_temperature(4300)
    for i,(y,h) in enumerate([(-65000,2800)]):
        a=place('Moon Jade paifang %d'%i,gate,13000,y,145,h,tags=['YunshaArchitecture','YunshaPaifang'])
        for slot in range(a.static_mesh_component.get_num_materials()):a.static_mesh_component.set_material(slot,stone)
        passage('Paifang%d'%i,13000,y,145+h*.32,h*.25,'YunshaGatePassage')

    pavilion=imported('LakePavilion')
    # The pavilion imports as one merged section with a single material slot, so
    # a flat tint would paint roof, columns and terrace alike (the "weird green").
    # A local-height ramp re-tiers it: jade glaze on the swept roof, cinnabar
    # lacquer on the columns and body, pale stone on the terrace.
    pav_mat=material('LakePavilionTiers',(.48,.20,.13))
    out(custom(pav_mat,'''float h=P.z;
float roof=smoothstep(1.05,1.30,h);
float base=1.0-smoothstep(-0.45,-0.05,h);
float3 jade=float3(.035,.34,.21);
float3 wood=float3(.48,.20,.13);
float3 stone=float3(.76,.73,.66);
float3 c=lerp(wood,jade,roof);
return lerp(stone,c,base);''',{'P':expr(pav_mat,'LocalPosition')}),'BASE_COLOR')
    u.MaterialEditingLibrary.recompile_material(pav_mat);u.EditorAssetLibrary.save_loaded_asset(pav_mat)
    a=place('Lunya jade lake pavilion',pavilion,2500,-48500,145,1800,0,tags=['YunshaArchitecture','YunshaLakePavilion'])
    for slot in range(a.static_mesh_component.get_num_materials()):a.static_mesh_component.set_material(slot,pav_mat)
    passage('Jade lake pavilion',2500,-48500,850,1500,'YunshaPavilionPassage')

    def ribbon(name,points,width,mat):
        verts=[];tris=[]
        for i,(x,y) in enumerate(points):
            a=points[max(0,i-1)];b=points[min(len(points)-1,i+1)]
            dx=b[0]-a[0];dy=b[1]-a[1];length=max(1,math.hypot(dx,dy))
            for side in (-1,1):
                px=x-side*dy/length*width/2;py=y+side*dx/length*width/2
                verts.append((px,py,ground(px,py)+9))
            if i: k=2*i;tris.extend([(k-2,k-1,k),(k-1,k+1,k)])
        actor(name,mesh(name,verts,tris,mat))

    # A calm court between each pair of halls; ground contours remain visible
    # outside the precinct rather than being buried under a square foundation.
    for i,(a,b) in enumerate([(-68000,-42500)]):
        ribbon('Processional court %d'%i,[(13000,a+(b-a)*j/32) for j in range(33)],900,paving)

    # Broad, irregular garden islands: lake contemplation, bonsai collection,
    # rock-and-pine retreat, and the eastern arrival garden.
    gardens=[(-3500,-50000,2300,2600),(1800,-55100,2600,2300),
             (4000,-46400,2900,2800),(22000,-48000,4100,5700)]
    from yunsha_oasis import ground_material
    ground_material(moss,expr,custom,out)
    for g,(cx,cy,rx,ry) in enumerate(gardens):
        verts=[(cx,cy,ground(cx,cy)+4)];tris=[];n=96
        for j in range(n):
            a=math.tau*j/n;r=1+.08*math.sin(a*3+g)+.04*math.cos(a*7)
            x=cx+rx*r*math.cos(a);y=cy+ry*r*math.sin(a)
            verts.append((x,y,ground(x,y)+4))
        for j in range(n):tris.append((0,j+1,(j+1)%n+1))
        actor('Scholar garden %d'%g,mesh('ScholarGarden%d'%g,verts,tris,moss),tags=['YunshaGarden'])
        points=[]
        for j in range(129):
            a=math.tau*j/128;r=.68+.06*math.sin(a*3+g)
            points.append((cx+rx*r*math.cos(a),cy+ry*r*math.sin(a)))
        ribbon('Winding garden walk %d'%g,points,280,paving)
        for j in range(9):
            a=math.tau*j/9+g*.4;r=.36 if j%3 else .89
            x=cx+rx*r*math.cos(a);y=cy+ry*r*math.sin(a)
            place('Bonsai collection %d %d'%(g,j),bonsai,x,y,ground(x,y)+10,rng.uniform(180,310),rng.uniform(0,360),tags=['YunshaBonsai'])
        for j in range(6):
            a=rng.uniform(0,math.tau);x=cx+rx*.86*math.cos(a);y=cy+ry*.86*math.sin(a)
            place('Garden scholar rock %d %d'%(g,j),rock,x,y,ground(x,y)-30,rng.uniform(140,380),rng.uniform(0,360))

    # Two Horus statuettes anchor the gardens beside the bonsai collection — a
    # falcon wearing the double crown, and its standing companion. Both are cast
    # from the same basalt so they read as a matched pair of garden statuary.
    def statue(name,sm,x,y,h,yaw):
        a=place(name,sm,x,y,ground(x,y)+6,h,yaw,tags=['YunshaGarden','YunshaStatue'])
        for slot in range(a.static_mesh_component.get_num_materials()):
            a.static_mesh_component.set_material(slot,basalt)
        return a
    statue('Horus falcon statuette',horus_falcon,2100,-55300,250,25)
    statue('Horus statuette',horus_statuette,-3900,-49800,120,205)

    # Fallen foliage litters the moss so the planted gardens read as inhabited,
    # not swept sand. Flat two-sided leaves and thin twigs are instanced per
    # material (no thousands of actors); each lies on the ground with a slight
    # random tilt and scale.
    def leaf(name,mat,length,width):
        v=[];t=[];n=10;up=[];lo=[]
        for j in range(n+1):
            s=j/n;x=-length/2+length*s;w=width/2*math.sin(math.pi*s)
            up.append((x,w,0.0));lo.append((x,-w,0.0))
        for p in up:v.append(p)
        for p in lo:v.append(p)
        for j in range(n):
            a=j;b=j+1;c=n+1+j;d=n+1+j+1;t.extend([(a,c,b),(b,c,d)])
        return mesh(name,v,t,mat,False,recompute_normals=True)
    litter_gold=leaf('LeafLitterOvate',material('LeafLitterGold',(.50,.38,.17)),20,9)
    litter_brown=leaf('LeafLitterRound',material('LeafLitterBrown',(.36,.25,.13)),12,10)
    litter_twig=leaf('TwigLitter',material('TwigLitter',(.20,.16,.12)),24,2.5)
    frng=random.Random(241025)
    specs=[(litter_gold,210,.6,1.5,5.5,12),(litter_brown,150,.5,1.4,5.5,12),(litter_twig,55,.7,1.6,5.0,10)]
    batches=[]
    for sm,*_ in specs:
        b=u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch,u.Vector())
        b.set_actor_label('Yunsha garden leaf litter');b.tags=['Yunsha','YunshaGarden']
        b.instances.set_static_mesh(sm);b.instances.set_collision_profile_name('NoCollision')
        batches.append(b)
    for cx,cy,rx,ry in gardens:
        for bi,(sm,count,smin,smax,off,tilt) in enumerate(specs):
            for _ in range(count):
                ang=frng.uniform(0,math.tau);rr=math.sqrt(frng.uniform(0,1))*.9
                x=cx+rx*rr*math.cos(ang);y=cy+ry*rr*math.sin(ang)
                s=frng.uniform(smin,smax)
                tr=u.Transform(location=u.Vector(x,y,ground(x,y)+off),
                    rotation=u.Rotator(roll=frng.uniform(-tilt,tilt),pitch=frng.uniform(-tilt,tilt),yaw=frng.uniform(0,360)),
                    scale=u.Vector(s,s,s))
                batches[bi].instances.add_instance(tr,False)

    # Continuous bank walk traces the enlarged crescent, with intimate branches
    # into the gardens and a spacious approach from the desert.
    points=[]
    for j in range(193):
        a=math.radians(55+265*j/192)
        points.append((16700*math.cos(a),-52000+10800*math.sin(a)))
    ribbon('Crescent bank promenade',points,320,paving)
    for g,(cx,cy,rx,ry) in enumerate(gardens):
        target=(8500,cy) if g<3 else (17000,-44000)
        points=[]
        for j in range(65):
            t=j/64;x=cx+(target[0]-cx)*t;y=cy+(target[1]-cy)*t+650*math.sin(math.pi*t)
            points.append((x,y))
        ribbon('Garden connecting walk %d'%g,points,260,paving)