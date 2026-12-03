"""Human-scale destinations on selected flat-topped sandstone spires."""
import math

SCALE_TAG='YunshaSpireScaleV2'
DESTINATIONS=[('Wind Harp',-54000,198000),('Sun Dial',-30000,336000),('Stone Refuge',26000,372000)]


def spires():
    import unreal as u
    return [a for a in u.EditorLevelLibrary.get_all_level_actors()
            if isinstance(a,u.StaticMeshActor) and a.get_actor_label().startswith('Yunsha Mist spire')
            and not a.get_actor_label().endswith('talus')]


def resize_existing():
    """One-time saved-map migration; move existing crown trees with their summit."""
    import unreal as u
    all_actors=u.EditorLevelLibrary.get_all_level_actors()
    changed=[]
    for a in spires():
        if SCALE_TAG in [str(t) for t in a.tags]:continue
        center,extent=a.get_actor_bounds(False)
        base,top=center.z-extent.z,center.z+extent.z
        dz=(top-base)*.35
        p=a.get_actor_location();s=a.get_actor_scale3d()
        a.modify()
        a.set_actor_scale3d(u.Vector(s.x,s.y,s.z*.65))
        a.set_actor_location(u.Vector(p.x,p.y,base+(p.z-base)*.65),False,False)
        c=a.static_mesh_component;sm=c.static_mesh
        sm.get_editor_property('body_setup').set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
        settings=editor.get_lod_build_settings(sm,0)
        settings.recompute_normals=True;settings.recompute_tangents=True
        editor.set_lod_build_settings(sm,0,settings)
        c.set_collision_profile_name('BlockAll')
        assert u.EditorAssetLibrary.save_loaded_asset(sm)
        a.tags=list(a.tags)+[SCALE_TAG]
        for owner in all_actors:
            for c in owner.get_components_by_class(u.InstancedStaticMeshComponent):
                sm=c.static_mesh
                if not sm:continue
                b=sm.get_bounds()
                for i in range(c.get_instance_count()):
                    t=c.get_instance_transform(i,world_space=True)
                    v=t.translation
                    foot=v.z+t.scale3d.z*(b.origin.z-b.box_extent.z)
                    if abs(foot-top)<100 and math.hypot(v.x-center.x,v.y-center.y)<max(extent.x,extent.y):
                        c.modify()
                        t.translation=u.Vector(v.x,v.y,v.z-dz)
                        c.update_instance_transform(i,t,world_space=True,mark_render_state_dirty=True,teleport=True)
        changed.append({'label':a.get_actor_label(),'old_top':top,'new_top':top-dz})
    return changed


def selected():
    candidates=spires();result=[]
    for name,x,y in DESTINATIONS:
        eligible=[a for a in candidates if min(a.get_actor_bounds(False)[1].x,a.get_actor_bounds(False)[1].y)>1400]
        assert eligible,'No broad summit for '+name
        a=min(eligible,key=lambda a:(a.get_actor_bounds(False)[0].x-x)**2+(a.get_actor_bounds(False)[0].y-y)**2)
        candidates.remove(a)
        center,extent=a.get_actor_bounds(False)
        # Mesh bounds may be asymmetric; flat cap centre is still safely inside.
        result.append((name,center.x,center.y,center.z+extent.z))
    return result


def clear_landings():
    import unreal as u
    sites=selected()
    for owner in u.EditorLevelLibrary.get_all_level_actors():
        for c in owner.get_components_by_class(u.InstancedStaticMeshComponent):
            sm=c.static_mesh
            if not sm:continue
            b=sm.get_bounds()
            for i in range(c.get_instance_count()):
                t=c.get_instance_transform(i,world_space=True);v=t.translation
                foot=v.z+t.scale3d.z*(b.origin.z-b.box_extent.z)
                for name,x,y,z in sites:
                    r=math.hypot(v.x-x,v.y-y)
                    if abs(foot-z)<100 and r<850:
                        angle=math.atan2(v.y-y,v.x-x)
                        c.modify()
                        t.translation=u.Vector(x+1150*math.cos(angle),y+1150*math.sin(angle),v.z)
                        c.update_instance_transform(i,t,world_space=True,mark_render_state_dirty=True,teleport=True)


def build(emit,materials):
    """Two mesh/material groups per POI; keep landing space and open sight lines."""
    import unreal as u
    bronze=u.load_asset('/Game/Yunsha/Materials/M_SunGold')
    assert bronze
    for index,(name,x,y,z) in enumerate(selected()):
        stone=([],[]);metal=([],[])
        def box(group,c,size,yaw=0):
            verts,tris=group;start=len(verts);ca,sa=math.cos(yaw),math.sin(yaw)
            for dz in (-.5,.5):
                for dx,dy in ((-.5,-.5),(.5,-.5),(.5,.5),(-.5,.5)):
                    px,py=dx*size[0],dy*size[1]
                    verts.append((x+c[0]+px*ca-py*sa,y+c[1]+px*sa+py*ca,z+c[2]+dz*size[2]))
            for a,b,c0,d in ((0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)):
                tris.extend(((start+a,start+b,start+c0),(start+a,start+c0,start+d)))
        # Broken circular paving rather than a square platform; radial joints.
        for k in range(16):
            a=k*math.tau/16
            box(stone,(570*math.cos(a),570*math.sin(a),12),(190,110,28),a+math.pi/2)
        if index==0:
            for px in (-250,250):box(stone,(px,100,310),(110,130,620))
            box(stone,(0,100,620),(680,155,100))
            for k in range(9):box(metal,(-210+k*52,100,320),(7,10,530))
            box(metal,(0,100,690),(850,35,28),.25)
        elif index==1:
            box(stone,(0,0,55),(340,340,110),.25)
            box(metal,(0,0,220),(28,35,350),.5)
            for k in range(12):
                a=k*math.tau/12
                box(metal,(420*math.cos(a),420*math.sin(a),28),(90,18,16),a)
        else:
            # Low crescent shelter with an open southern approach.
            for k in range(9):
                a=k*math.pi/8
                box(stone,(390*math.cos(a),390*math.sin(a),100),(175,100,200),a+math.pi/2)
            for px in (-210,0,210):box(stone,(px,250,230),(90,410,70))
            box(metal,(-420,-170,240),(22,22,480))
            box(metal,(-310,-170,445),(220,30,90),.2)
        emit('Summit_%d_%s_stone'%(index,name),stone,materials[1])
        emit('Summit_%d_%s_bronze'%(index,name),metal,bronze)
