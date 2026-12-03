"""Sparse sandstone landmarks on a connected, partly buried bedrock network.

The grottos are the southwest root. High formations are separated by hundreds
of metres of open sand; only low, sinuous beds connect the landmark groups.
Arches are actual open three-dimensional rock volumes with triangle collision.
"""
import math
import random
from yunsha_escarpment import noise, smooth

SITES = [
    (-145000,8000,'shoulder'), (-155000,42000,'arch'),
    (-172000,96000,'tafoni'), (-138000,150000,'fin'),
    (-176000,225000,'double'), (-140000,304000,'mesa'),
    (-178000,367000,'arch'), (-85000,190000,'window'),
    (-72000,260000,'arch'), (-60000,340000,'fin'),
    (-25600,210200,'anchor'), (27200,246200,'anchor'),
    (-30400,285800,'anchor'), (22400,327200,'anchor'),
    (-10400,366800,'anchor'), (70000,160000,'arch'),
    (140000,110000,'mesa'), (190000,176000,'fin'),
    (152000,243000,'double'), (218000,304000,'tafoni'),
    (165000,365000,'arch'), (85000,310000,'mesa'),
    (85000,395000,'window')]
EDGES = [(0,1),(1,2),(2,3),(3,4),(4,5),(5,6),
         (3,7),(7,8),(8,9),(7,10),(10,11),(11,12),(12,13),(13,14),
         (11,15),(15,16),(16,17),(17,18),(18,19),(19,20),
         (18,21),(21,13),(21,22),(22,14),(9,14),(5,9)]

VIEWS = [((-210000,110000,65000),(-110000,205000,5000)),
         ((-155000,17000,6500),(-155000,42000,6500)),
         ((126000,218000,11000),(152000,243000,6500)),
         ((-170000,-120000,7000),(-260000,-100000,2000)),
         ((-15000,-125000,9000),(3000,-52000,1800)),
         ((-108000,-7000,16000),(-148000,22000,4500))]
for view_index,site_index in ((1,1),(2,18)):
    x,y,_=SITES[site_index]
    a=.4+.9*noise(x/60000,y/60000)
    VIEWS[view_index]=((x-math.sin(a)*33000,y+math.cos(a)*33000,8500),
                       (x+math.cos(a)*3000,y+math.sin(a)*3000,5500))


def quads(rows, cols, wrap=False):
    tris=[]
    for j in range(rows-1):
        for i in range(cols if wrap else cols-1):
            a,b=j*cols+i,j*cols+(i+1)%cols
            tris.extend(((a,b,b+cols),(a,b+cols,a+cols)))
    return tris


def ribbon(a,b,seed,ground):
    ax,ay,_=SITES[a];bx,by,_=SITES[b]
    # Keep the existing northeastern open-flight corridor between the beds.
    return ribbon_points(ax,ay,bx,by,seed,ground,-12000 if (a,b)==(21,22) else 0)


def ribbon_points(ax,ay,bx,by,seed,ground,bend_bias=0):
    dx,dy=bx-ax,by-ay
    length=math.hypot(dx,dy);nx,ny=-dy/length,dx/length
    steps=max(48,int(length/600));across=32
    verts=[]
    for j in range(steps+1):
        t=j/steps
        bend=math.sin(t*math.pi)*(bend_bias+4800*math.sin(t*5+seed)+2300*math.sin(t*11+seed*.7))
        cx,cy=ax+dx*t+nx*bend,ay+dy*t+ny*bend
        width=5100+2600*noise(t*5+seed,seed*.37)+2600*(abs(2*t-1)**6)
        rise=450+1150*(.5+.5*noise(t*7+seed,8.4))
        for i in range(across+1):
            q=-1+2*i/across
            edge=1+.23*noise(t*15+seed,q*2+4)
            x,y=cx+nx*q*width*edge,cy+ny*q*width*edge
            profile=(1-q*q)**2
            ribs=.68+.32*math.cos(q*6+noise(t*9,seed))
            z=ground(x,y)-110+rise*profile*ribs
            verts.append((x,y,z))
    return verts,[(a,c,b) for a,b,c in quads(steps+1,across+1)]


def connect_existing(emit,ground,materials):
    """Small tributary beds root the retained hoodoos in the same network."""
    import unreal as u
    sources=[]
    for a in u.EditorLevelLibrary.get_all_level_actors():
        if not isinstance(a,u.StaticMeshActor):continue
        label=a.get_actor_label()
        if ((label.startswith('Yunsha Mist spire') and not label.endswith('talus'))
                or label.startswith('Yunsha Narrows buttress')):
            sources.append(a)
    for i,a in enumerate(sorted(sources,key=lambda a:a.get_actor_label())):
        p=u.MathLibrary.transform_location(a.get_actor_transform(),a.static_mesh_component.static_mesh.get_bounds().origin)
        x,y,kind=min(SITES,key=lambda site:(site[0]-p.x)**2+(site[1]-p.y)**2)
        emit('LegacySpur_%02d'%i,ribbon_points(p.x,p.y,x,y,201+i,ground),materials[4])


def apron(cx,cy,rx,ry,height,seed,ground):
    verts=[];rings=30;sides=96
    for j in range(rings+1):
        r=j/rings
        for i in range(sides):
            a=math.tau*i/sides
            edge=1+.20*noise(math.cos(a)*3+seed,math.sin(a)*3)
            x,y=cx+rx*r*edge*math.cos(a),cy+ry*r*edge*math.sin(a)
            shoulder=(1-smooth(.18,1.,r))
            fans=1+.15*math.sin(a*7+seed)+.10*noise(x/3200,y/3200)
            verts.append((x,y,ground(x,y)-150+height*shoulder*fans))
    return verts,[(a,c,b) for a,b,c in quads(rings+1,sides,True)]


def arch(cx,cy,span,rise,depth,yaw,seed,ground):
    """Asymmetric freestanding arch, flared feet, pitted/undercut lee face."""
    verts=[];segments=100;sides=40
    ca,sa=math.cos(yaw),math.sin(yaw)
    zbase=min(ground(cx-span*ca,cy-span*sa),ground(cx+span*ca,cy+span*sa))-500
    for j in range(segments+1):
        t=j/segments;theta=math.pi*t
        c,s=math.cos(theta),math.sin(theta)
        # Thick shoulders dissolve into the rock apron; thin, uneven lintel.
        tube=span*(.11+.12*(abs(c)**5))*(1+.19*noise(t*7,seed))
        lean=rise*.10*s*s
        px=span*c+lean
        py=depth*.48*math.sin(t*5+seed)*s
        exponent=.34+.30*(.5+.5*noise(seed,4.7))
        pz=rise*(s**exponent)*(1+.06*math.sin(t*5+seed))
        pz+=s*(rise*.045*noise(t*11+seed,7)+rise*.012*noise(t*29,seed))
        nl=math.hypot(rise*c,span*s);nx,nz=rise*c/nl,span*s/nl
        for i in range(sides):
            a=math.tau*i/sides
            flutes=.09*noise(t*21+seed,math.sin(a)*4)+.04*noise(t*61,math.cos(a)*8+seed)
            # Differential weathering: small alveoli in the sheltered side,
            # long flutes on the exposed face. No repeated spherical blocks.
            pits=0.
            for k in range(8):
                tc=.12+k*.105+.025*math.sin(k+seed)
                da=math.atan2(math.sin(a-1.1-.15*math.sin(k)),math.cos(a-1.1-.15*math.sin(k)))
                pits+=.22*math.exp(-((t-tc)/.035)**2-(da/.32)**2)
            radius=max(.55,1+flutes-pits)
            lx=px+nx*tube*math.cos(a)*radius
            ly=py+depth*math.sin(a)*radius
            z=zbase+pz+nz*tube*math.cos(a)*radius
            verts.append((cx+lx*ca-ly*sa,cy+lx*sa+ly*ca,z))
    return verts,quads(segments+1,sides,True)


def butte(cx,cy,rx,ry,height,yaw,seed,kind,ground):
    verts=[];levels=48;sides=96
    ca,sa=math.cos(yaw),math.sin(yaw)
    for j in range(levels+1):
        t=j/levels
        if kind=='mesa':
            radius=1.6-.65*smooth(0,.28,t)-.12*t
        elif kind=='hoodoo':
            radius=1.6-1.08*smooth(0,.30,t)+.30*smooth(.65,.82,t)
        else:
            radius=1.45-.62*smooth(0,.22,t)-.35*t
        radius*=1-smooth(.89,1.,t)
        for i in range(sides):
            a=math.tau*i/sides
            flutes=.12*noise(math.cos(a)*7+seed,math.sin(a)*7+t*.5)
            ledges=.045*math.sin(t*37+seed)+.04*noise(t*23,seed)
            pits=0.
            if kind=='tafoni':
                for k in range(14):
                    tc=.18+(k%4)*.16;ac=.25+(k//4)*.56
                    da=math.atan2(math.sin(a-ac),math.cos(a-ac))
                    pits+=.37*math.exp(-((t-tc)/.075)**2-(da/.19)**2)
            r=radius*max(.25,1+flutes+ledges-pits)
            px,py=rx*r*math.cos(a),ry*r*math.sin(a)
            x=cx+px*ca-py*sa+height*.10*t*t
            y=cy+px*sa+py*ca
            crest=1+.05*noise(math.cos(a)*3+seed,math.sin(a)*3)*(1-smooth(.87,1.,t))
            z=ground(x,y)-180+height*smooth(0,.94,t)*crest
            verts.append((x,y,z))
    return verts,quads(levels+1,sides,True)


def build(emit,ground,materials):
    for i,(a,b) in enumerate(EDGES):
        emit('BuriedBed_%02d'%i,ribbon(a,b,i+51,ground),materials[4])
    for i,(x,y,kind) in enumerate(SITES):
        yaw=.4+.9*noise(x/60000,y/60000)
        seed=132+i*7
        # Each family has a different footprint and erosion regime.
        baseheight=4200 if kind=='shoulder' else (1100 if kind=='anchor' else 650)
        emit('SandstoneRoot_%02d'%i,apron(x,y,14500,11000,baseheight,seed,ground),materials[4])
        if kind in ('anchor','shoulder'):continue
        if kind in ('arch','double','window'):
            span=8800+2100*noise(i*2,3.1)
            rise=(9500+2800*noise(i*3,7.3))*.72
            if i==1:rise+=1200  # Keep a generous flight aperture above the grotto shoulder.
            span*=.82
            if kind=='window':span*=.57;rise*=1.35
            emit('SculptedArch_%02d'%i,arch(x,y,span,rise,1700,yaw,seed,ground),materials[0])
            if kind=='double':
                # A second lower aperture shares one buttress with the first.
                offset=span+4400
                emit('TwinWindow_%02d'%i,arch(x+math.cos(yaw)*offset,y+math.sin(yaw)*offset,3854,4896,1558,yaw+.12,seed+19,ground),materials[1])
            # Collapsed bedding beside the arch; the structure grows from a fin.
            emit('ArchAbutment_%02d'%i,butte(x-math.cos(yaw)*span,y-math.sin(yaw)*span,3200,2600,rise*.55,yaw,seed,'tafoni',ground),materials[0])
        elif kind=='fin':
            for k in range(3):
                emit('WindFin_%02d_%d'%(i,k),butte(x+k*4100,y+k*2700,7500-k*1100,1600,(12500-k*2300)*.68,yaw,seed+k,'fin',ground),materials[k%2])
        elif kind=='tafoni':
            emit('HoneycombRock_%02d'%i,butte(x,y,7200,5100,5476,yaw,seed,'tafoni',ground),materials[1])
            emit('UndercutHoodoo_%02d'%i,butte(x+6200,y-3800,2500,2100,6438,yaw,seed+3,'hoodoo',ground),materials[0])
        else:
            emit('LowCaprock_%02d'%i,butte(x,y,11500,6800,1600,yaw,seed,'mesa',ground),materials[0])
            emit('BrokenCaprock_%02d'%i,butte(x-8800,y+4200,3900,2800,1050,yaw+.4,seed+7,'mesa',ground),materials[1])
    # Rounded shoulders stitch the northern grotto termination to the first
    # buried bed, without covering its eastern cave mouths or temple facades.
    emit('GrottoNorthShoulder',apron(-146000,36000,23000,21000,3800,718,ground),materials[4])
    emit('GrottoSouthShoulder',apron(-147000,-73000,16000,10000,3400,719,ground),materials[4])


def dress_scans(actor,materials,tag,ground):
    """Retained photographic rock-face scan: small fractured bedding accents."""
    import unreal as u
    for existing in u.EditorLevelLibrary.get_all_level_actors():
        if not isinstance(existing,u.StaticMeshActor):continue
        label=existing.get_actor_label()
        if ('YunshaEscarpment' in [str(t) for t in existing.tags]
                or any(label.startswith('Yunsha '+prefix) for prefix in ('Gilded Peak','Mist spire','Narrows buttress'))):
            existing.modify()
            existing.static_mesh_component.modify()
            existing.static_mesh_component.set_material(0,materials[0])
    sm=u.load_asset('/Game/WorldAssets/Yunsha/rock_face_01/rock_face_01/StaticMeshes/rock_face_01')
    assert sm,'Retained rock-face scan missing'
    bounds=sm.get_bounds();count=0
    for i,(x,y,kind) in enumerate(SITES):
        if kind in ('anchor','shoulder'):continue
        for k in range(2):
            yaw=(i*57+k*83)%360;angle=math.radians(yaw)
            px=x+math.cos(angle)*10500;py=y+math.sin(angle)*10500
            scale=(450+140*k)/(2*bounds.box_extent.z)
            ox=scale*(bounds.origin.x*math.cos(angle)-bounds.origin.y*math.sin(angle))
            oy=scale*(bounds.origin.x*math.sin(angle)+bounds.origin.y*math.cos(angle))
            pz=ground(px,py)-120-scale*(bounds.origin.z-bounds.box_extent.z)
            a=actor('Sandstone scan bedding %d %d'%(i,k),sm,(px-ox,py-oy,pz),(scale,scale,scale),yaw,tags=[tag,'YunshaGeologyScan'])
            for slot in range(len(sm.get_editor_property('static_materials'))):
                a.static_mesh_component.set_material(slot,materials[0])
            count+=1
    return count
