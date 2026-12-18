"""Atlantean dressing of the Yunsha grotto society (Greek + Egyptian + organic).

Composes the imported modular kit into temple facades (columns, arch, cornice,
altar), a flight-platform forum (circle mosaic, rear crescent, paired Icarus
statues, caduceus relief, altar), hero spiral columns, and faint sandstone-tinted wall
bands. All positions are Unreal centimetres; the escarpment lives at x=-80000
offset from the generation-space origin.
"""
import math
import unreal as u
from yunsha_escarpment import noise, smooth, crown, dwelling_form, chamber_state, civic_cut

SHIFT = -80000


def _dims(sm):
    b = sm.get_bounds()
    return (2 * b.box_extent.x, 2 * b.box_extent.y, 2 * b.box_extent.z)


def _place_width(actor, label, sm, x, y, z, width, yaw=0, tags=(), height_scale=1, depth_scale=1):
    """Place scaled so the horizontal span equals `width` (base at z)."""
    b = sm.get_bounds()
    w_native = 2 * max(b.box_extent.x, b.box_extent.y)
    s = width / w_native
    angle = math.radians(yaw)
    ox = s * (b.origin.x * math.cos(angle) - b.origin.y * depth_scale * math.sin(angle))
    oy = s * (b.origin.x * math.sin(angle) + b.origin.y * depth_scale * math.cos(angle))
    return actor(label, sm, (x - ox, y - oy, z - s * height_scale * (b.origin.z - b.box_extent.z)), (s, s*depth_scale, s*height_scale), yaw, tags=tags)


def _wall_material(expr, link, out, scalar):
    """Keep the shared weathering graph; add only a faint authored wall imprint."""
    E=u.EditorAssetLibrary;M=u.MaterialEditingLibrary
    path='/Game/Yunsha/Materials/M_AtlanteanWallImprint'
    if E.does_asset_exist(path): return u.load_asset(path)
    mat=E.duplicate_asset('/Game/Yunsha/Materials/M_AeolianOchre',path)
    tex=u.load_asset('/Game/WorldAssets/Yunsha/GreekWall/greek_wall/Textures/greek_wall_texture_0')
    assert tex
    base=M.get_material_property_input_node(mat,u.MaterialProperty.MP_BASE_COLOR)
    p=expr(mat,'WorldPosition');mask=expr(mat,'ComponentMask',r=False,g=True,b=True,a=False)
    link(p,mask,'Input')
    uv=expr(mat,'Divide');link(mask,uv,'A');link(scalar(mat,1800),uv,'B')
    sample=expr(mat,'TextureSample',texture=tex);link(uv,sample,'UVs')
    faint=expr(mat,'LinearInterpolate');link(scalar(mat,.94),faint,'A');link(scalar(mat,1.06),faint,'B');link(sample,faint,'Alpha','R')
    tint=expr(mat,'Multiply');link(base,tint,'A');link(faint,tint,'B');out(tint,'BASE_COLOR')
    M.recompile_material(mat);assert E.save_loaded_asset(mat)
    return mat


def build(imported, place_asset, actor, material, mesh, ground, front,
          living, temples, forum, expr, link, out, scalar, color):
    """An inhabited rock sanctuary; east-facing approach stays open for flight."""
    stone = u.load_asset('/Game/Yunsha/Materials/M_AeolianOchre')
    assert stone
    kit = {k: imported(k) for k in ('ColumnIonic1','ColumnTuscan1','SpiralColumn',
           'ForumMosaic','ArchTemple','Cornice','Icarus','Hermes','GreekAltar','CarvedDoor','StoneArch')}
    tags = ['YunshaAtlantean']
    wall_mat=_wall_material(expr,link,out,scalar)

    def stone_actor(a):
        c=a.static_mesh_component
        for i in range(c.get_num_materials()): c.set_material(i,stone)
        return a

    def place(label,key,x,y,z,height,yaw=0):
        return stone_actor(place_asset(label,kit[key],x,y,z,height,yaw,tags=tags))

    def span(label,key,x,y,z,width,yaw=90,depth_scale=1):
        return stone_actor(_place_width(actor,label,kit[key],x,y,z,width,yaw,tags,height_scale=.30 if key=='Cornice' else 1,depth_scale=depth_scale))

    def natural_bench(label,cy,cz,ry,depth,forum=False):
        # A continuous terrain heightfield, with no slab rim or overhang. The
        # forecourt lies behind the old canyon face; its apron is a broad hill.
        mx=front(cy,cz)+SHIFT;floor=cz+(110 if forum else 95)
        x0,x1=mx-depth*1.10,mx+(10000 if forum else 7200)
        y0,y1=cy-ry*(1.8 if forum else 1.55),cy+ry*(1.8 if forum else 1.55)
        nx,ny=max(48,int((x1-x0)/220)),max(48,int((y1-y0)/220))
        vv=[];tt=[]
        for j in range(ny+1):
            y=y0+(y1-y0)*j/ny
            for i in range(nx+1):
                x=x0+(x1-x0)*i/nx
                # Rounded mesa lobe, rooted westward into the uncut mountain.
                rx=6800 if forum else depth*.65
                cx=mx-(7000 if forum else depth*.38)
                dy=(y-cy)/ry
                front_dx=max(0,(x-cx)/rx)
                radius=math.sqrt(front_dx*front_dx+dy*dy)
                radius+=.055*noise(x/2100,y/1700)+.018*noise(x/650,y/800)
                if forum:
                    # Only the summit retains the round landing outline. Below
                    # it, asymmetric buttresses and gullies spread into the mountain.
                    theta=math.atan2(dy,front_dx+.001)
                    buttress=.18+.17*(.5+.5*math.sin(theta*5+.9))**3
                    buttress+=.12*noise(x/3600,y/2900)
                    outer=radius-buttress
                    side=.20*(1-smooth(.89,1.05,radius))
                    side+=.60*(1-smooth(.87,1.16,outer))
                    side+=.20*(1-smooth(1.05,1.55,outer))
                else:
                    side=.85*(1-smooth(.88,1.04,radius))+.15*(1-smooth(1.0,1.25,radius))
                fall=1
                base=ground(x,y)-35
                h=side*fall
                z=base+(floor-base)*h
                z+=h*(1-h)*((1600 if forum else 400)*noise(x/1700,y/1300)+250*noise(x/400,y/650))
                vv.append((x,y,z))
        foundations=[]
        if forum:
            for wing,yy in enumerate((cy-5500,cy+5500)):
                j=round((yy-y0)/(y1-y0)*ny)
                row=min((vv[j*(nx+1)+i] for i in range(nx+1)),key=lambda p:abs(p[2]-floor*(.40 if wing==0 else .50)))
                px,py,pz=row
                foundations.append((px-600,py,pz+60))
                for n,(xx,yy,zz) in enumerate(vv):
                    blend=(1-smooth(1800,2600,abs(yy-py)))*smooth(px-1700,px-900,xx)*(1-smooth(px+900,px+1600,xx))
                    zz=zz+(pz-zz)*blend
                    # Recessed elevation in a continuous rock buttress. Its upper
                    # resistant bed supports the shallow brow instead of leaving
                    # an isolated roof floating in front of a receding slope.
                    face=px-600
                    root=(1-smooth(1750,2600,abs(yy-py)))*(1-smooth(face-200,face+100,xx))*smooth(face-4500,face-2500,xx)
                    rock_top=pz+3650+90*noise(xx/750,yy/600)
                    zz+=max(0,rock_top-zz)*root
                    vv[n]=(xx,yy,zz)
        for j in range(ny):
            for i in range(nx):
                a=j*(nx+1)+i;b=a+1;c=a+nx+1
                tt.extend(((a,b,c),(b,c+1,c)))
        if forum:
            # Local walking connectivity: both triangles must satisfy a 50-degree
            # slope limit, and cells inside the canyon solid are excluded.
            from collections import deque
            import json
            from pathlib import Path
            walk=set();seeds=[];targets=set();dx=(x1-x0)/nx;dy=(y1-y0)/ny
            limit=math.tan(math.radians(50))**2
            for j in range(ny):
                for i in range(nx):
                    a=j*(nx+1)+i
                    p0,p1,p2,p3=vv[a],vv[a+1],vv[a+nx+1],vv[a+nx+2]
                    xx=(p0[0]+p3[0])/2;yy=(p0[1]+p3[1])/2;zz=sum(v[2] for v in (p0,p1,p2,p3))/4
                    slope=max(((p1[2]-p0[2])/dx)**2+((p2[2]-p0[2])/dy)**2,
                              ((p3[2]-p2[2])/dx)**2+((p3[2]-p1[2])/dy)**2)
                    rock_x=front(yy,zz)+SHIFT-2800*(max(0,zz)/crown(yy))**5-civic_cut(yy,zz,cy,cz,ry,depth)
                    if slope>limit or xx<rock_x-50:continue
                    key=(i,j);walk.add(key)
                    if zz<ground(xx,yy)+100:seeds.append(key)
                    if abs(xx-(mx-9000))<650 and abs(yy-cy)<650 and abs(zz-floor)<20:targets.add(key)
            queue=deque(seeds);seen=set(seeds)
            while queue:
                i,j=queue.popleft()
                for key in ((i-1,j),(i+1,j),(i,j-1),(i,j+1)):
                    if key in walk and key not in seen:seen.add(key);queue.append(key)
            report=dict(slope_limit_degrees=50,ground_cells=len(seeds),landing_cells=len(targets),ground_reaches_forum=bool(seen & targets),floor_cm=floor)
            assert targets and seeds and not report['ground_reaches_forum'],report
            path=Path(__file__).resolve().parents[1]/'Saved/AtlanteanReview';path.mkdir(exist_ok=True)
            (path/'walkability.json').write_text(json.dumps(report,indent=2))
            u.log('FORUM_FLIGHT_ONLY '+json.dumps(report))
        result=actor(label,mesh('Atlantean_'+label,vv,tt,stone,recompute_normals=True),tags=tags)
        if forum:
            # Select actual hillside rows: no detached pedestals or guessed support.
            from pathlib import Path
            import json
            (Path(__file__).resolve().parents[1]/'Saved/AtlanteanReview/foundations.json').write_text(json.dumps(foundations))
            for wing,(px,py,pz) in enumerate(foundations):
                rock_lip('Foundation shallow brow %d'%wing,px,py,pz+3500)
                lower=2100;upper=1050;uz=pz+lower+200
                for sign in (-1,1):
                    yy=py+sign*1150
                    masonry('Foundation temple %d lower pier %d'%(wing,sign),px-60,yy,pz,1100,lower,6000)
                    place('Foundation temple %d spiral %d'%(wing,sign),'SpiralColumn',px+90,yy,pz,lower,90)
                    masonry('Foundation temple %d upper pier %d'%(wing,sign),px-180,yy,uz,1100,upper,6000)
                    place('Foundation temple %d upper pilaster %d'%(wing,sign),'ColumnIonic1',px+20,yy,uz,upper,90)
                    span('Foundation temple %d crown %d'%(wing,sign),'Cornice',px+20,yy,uz+upper,1450,90,depth_scale=.3)
                place('Foundation temple %d portal'%wing,'StoneArch',px+120,py,pz,lower*.9,90)
                place('Foundation temple %d upper niche'%wing,'StoneArch',px+120,py,uz,upper*.85,90)
                span('Foundation temple %d entablature'%wing,'Cornice',px+50,py,pz+lower,3700,90,depth_scale=.35)
        return result

    def rock_lip(label,x,y,z):
        # Most of this resistant bed is inside the mountain. Only a 3 m lip
        # projects beyond the facade; its irregular rim is not a deep cave roof.
        n=64;vv=[(x-1000,y,z+330),(x-1000,y,z)] ;tt=[]
        for top in (True,False):
            for i in range(n):
                a=math.tau*i/n;wear=1+.035*noise(i*.37,y/700)
                vv.append((x-1000+1300*math.cos(a)*wear,y+2300*math.sin(a)*wear,z+(330 if top else 0)+65*noise(i*.31,y/900)))
        for i in range(n):
            j=(i+1)%n;a=2+i;b=2+j;c=2+n+i;d=2+n+j
            tt.extend(((0,a,b),(1,d,c),(a,c,b),(b,c,d)))
        return actor(label,mesh(label,vv,tt,stone,recompute_normals=True),tags=tags)

    def masonry(label,x,y,z,width,height,depth=700):
        # Subdivided cut stone: battered edges and local loss, not pristine cubes.
        nx,ny,nz=4, max(4,int(width/220)), max(4,int(height/220))
        vertices=[];triangles=[]
        lo=(x-depth,y-width/2,z);hi=(x,y+width/2,z+height)
        for axis,side,na,nb in ((0,0,ny,nz),(0,1,ny,nz),(1,0,nx,nz),(1,1,nx,nz),(2,0,nx,ny),(2,1,nx,ny)):
            axes=[q for q in range(3) if q!=axis];base=len(vertices)
            for j in range(nb+1):
                for i in range(na+1):
                    p=[0.,0.,0.];p[axis]=hi[axis] if side else lo[axis]
                    p[axes[0]]=lo[axes[0]]+(hi[axes[0]]-lo[axes[0]])*i/na
                    p[axes[1]]=lo[axes[1]]+(hi[axes[1]]-lo[axes[1]])*j/nb
                    edge=min(i/na,1-i/na,j/nb,1-j/nb)
                    loss=(12+28*noise(p[1]/390,p[2]/260))*(1-smooth(0,.18,edge))
                    # Identical displacement on shared edges keeps the worn solid closed.
                    for q in range(3):
                        p[q]-=max(0,loss)*(2*(p[q]-lo[q])/max(1,hi[q]-lo[q])-1)
                    vertices.append(tuple(p))
            # Set geometric outward winding; mesh() handles UE handedness.
            positive=(axis!=1)
            for j in range(nb):
                for i in range(na):
                    a=base+j*(na+1)+i;b=a+1;c=a+na+1;d=c+1
                    ts=[(a,b,c),(b,d,c)]
                    if bool(side)!=positive:ts=[(q,t,r) for q,r,t in ts]
                    triangles.extend(ts)
        return actor(label,mesh('Atlantean_'+label,vertices,triangles,stone,recompute_normals=True),tags=tags)

    def pediment(label,x,y,z,width,rise):
        # Broken triangular crowns, integrated into the upper rock-cut storey.
        d=420
        v=[(xx,yy,zz) for xx in (x-d,x) for yy,zz in ((y-width/2,z),(y+width/2,z),(y,z+rise))]
        t=[(0,2,1),(3,4,5),(0,1,4),(0,4,3),(1,2,5),(1,5,4),(2,0,3),(2,3,5)]
        return actor(label,mesh('Atlantean_'+label,v,t,stone,recompute_normals=True),tags=tags)

    # Full two-storey rock-cut elevations. Most columns are engaged in stone
    # piers and share continuous architraves, rather than forming loose fences.
    for i,(cy,cz,ry,rz,depth) in enumerate(temples):
        if i in (2,3): continue  # These two facades are carved in the forum foundation.
        mx=front(cy,cz)+SHIFT;fx=mx-depth*.58;floor=cz+100
        natural_bench('Sanctuary canyon bench %d'%i,cy,cz,ry,depth)
        h=rz*.90;upper=rz*.47;upper_z=floor+h+300
        for side in (-1,1):
            yy=cy+side*ry*.53
            masonry('Temple %d carved lower wing %d'%(i,side),fx-70,yy,floor,ry*.66,h,depth*.57)
            for j in (0,1):
                y=cy+side*ry*(.29+j*.47)
                place('Temple %d engaged lower column %d %d'%(i,side,j),
                      'SpiralColumn' if i in (0,2) else 'ColumnIonic1',fx,y,floor,h,90)
            masonry('Temple %d upper pier %d'%(i,side),fx-180,yy,upper_z,ry*.64,upper,depth*.52)
            for offset in (-.20,.20):
                place('Temple %d upper pilaster %d %.1f'%(i,side,offset),'ColumnTuscan1',fx-90,yy+ry*offset,upper_z,upper,90)
            span('Temple %d upper crown %d'%(i,side),'Cornice',fx-70,yy,upper_z+upper,ry*.74)
            pediment('Temple %d broken pediment %d'%(i,side),fx+20,yy,upper_z+upper+100,ry*.70,rz*.20)
        span('Temple %d continuous entablature'%i,'Cornice',fx+40,cy,floor+h,ry*1.82)
        span('Temple %d lower moulding'%i,'Cornice',fx+60,cy,floor+h-130,ry*1.86)
        place('Temple %d deep axial portal'%i,'StoneArch',mx-depth*.70,cy,floor,h*.83,90)
        place('Temple %d altar'%i,'GreekAltar',mx-depth*.56,cy,floor,350,90)
        # The central upper shrine is a relief against the remaining mountain.
        masonry('Temple %d upper shrine backing'%i,fx-300,cy,upper_z,ry*.38,upper,depth*.5)
        place('Temple %d upper niche'%i,'StoneArch',fx-100,cy,upper_z,upper*.90,90)
        for side in (-1,1):
            place('Temple %d shrine column %d'%(i,side),'ColumnTuscan1',fx+30,cy+side*ry*.17,upper_z,upper,90)
        span('Temple %d shrine capital'%i,'Cornice',fx+80,cy,upper_z+upper,ry*.46)

    cy,cz,ry,rz,depth=forum
    mx=front(cy,cz)+SHIFT;cx=mx-9000;floor=cz+110
    natural_bench('Flight forum canyon bench',cy,cz,ry,depth,forum=True)
    # Flatten and bury the authored relief so it reads as an inlaid pavement.
    _place_width(actor,'Forum circle mosaic',kit['ForumMosaic'],cx,cy,floor+1.6,4200,0,tags,height_scale=.025)
    # Back-wall altar architecture stays behind the wings, with open sky above.
    rear=mx-depth+2200
    from functools import lru_cache
    @lru_cache(maxsize=None)
    def cliff_vertex(j,k):
        yy=-70000+112000*j/640
        end=smooth(-70000,-59000,yy)*(1-smooth(30000,42000,yy))
        top=500+(crown(yy)-500)*end
        zz=-100+(top+100)*k/180
        xx=front(yy,zz)+SHIFT-2800*(k/180)**5-civic_cut(yy,zz,cy,cz,ry,depth)
        return xx,zz
    def sampled_cliff(yy,zz):
        yf=(yy+70000)*640/112000;j=max(0,min(639,int(yf)));t=yf-j
        top0=cliff_vertex(j,180)[1];top1=cliff_vertex(j+1,180)[1]
        k=max(0,min(179,int((zz+100)/((1-t)*top0+t*top1+100)*180)))
        xa,za=cliff_vertex(j,k);xb,zb=cliff_vertex(j+1,k)
        xc,zc=cliff_vertex(j,k+1);xd,zd=cliff_vertex(j+1,k+1)
        diagonal=(1-t)*zc+t*zb
        if zz<=diagonal:
            w=(zz-((1-t)*za+t*zb))/(zc-za)
            return xa*(1-t-w)+xb*t+xc*w
        w=(zz-diagonal)/(zd-zb)
        return xc*(1-t)+xb*(t-w)+xd*w

    # Three deeply inset shrines below the flight reliefs; every fragment
    # follows the actual rock face, instead of sitting on a freestanding wall.
    for shrine,offset in enumerate((-4700,0,4700)):
        yc=cy+offset;z0=floor+80
        xp=sampled_cliff(yc,z0+1700)
        place('Forum carved sanctuary arch %d'%shrine,'ArchTemple',xp-70,yc,z0,3100,90)
        supports=[]
        for side in (-1,1):
            yy=yc+side*1250;xx=sampled_cliff(yy,z0+1500)+100
            supports.append((xx,yy))
            place('Forum sanctuary engaged column %d %d'%(shrine,side),'SpiralColumn',xx,yy,z0,3100,90)
            # Recessed secondary pilasters enrich the door surround.
            yp=yc+side*820
            place('Forum inner pilaster %d %d'%(shrine,side),'ColumnIonic1',sampled_cliff(yp,z0+1000)-30,yp,z0,2200,90)
        (xa,ya),(xb,yb)=supports
        angle=math.degrees(math.atan2(yb-ya,xb-xa));length=math.hypot(xb-xa,yb-ya)+350
        for dz,width in ((3100,length),(3300,length*.90)):
            span('Forum sanctuary moulding %d %d'%(shrine,dz),'Cornice',(xa+xb)/2,(ya+yb)/2,z0+dz,width,angle,depth_scale=.3)
        # Short carved crown remains below the raised Icarus composition.
        place('Forum upper carved niche %d'%shrine,'StoneArch',sampled_cliff(yc,z0+3600)+30,yc,z0+3350,650,90)
    rear=sampled_cliff(cy,floor+1700)
    for side in (-1,1):
        x=mx-depth*.76;y=cy+side*4200
        # Warp the authored sculpture onto the existing cliff, vertex by
        # vertex. There is no separate plaque, backing block or pedestal.
        import gzip,json
        from pathlib import Path
        path=Path(__file__).resolve().parents[1]/'Saved/YunshaSource/icarus_relief_geometry.json.gz'
        with gzip.open(path,'rt',encoding='utf-8') as stream:relief=json.load(stream)
        vertices=[];figure_z=floor+4200
        for lx,ly,lz in relief['vertices']:
            yy=y-lx;zz=figure_z+lz
            wall=sampled_cliff(yy,zz)
            vertices.append((wall+130+ly*.60,yy,zz))
        actor('Colossal sandstone Icarus relief %d'%side,
              mesh('AtlanteanIcarusConforming%d'%side,vertices,relief['triangles'],stone,recompute_normals=True),tags=tags)
    place('Hermetic caduceus rear relief','Hermes',rear+120,cy,floor+600,2400,90)
    place('Forum ceremonial altar','GreekAltar',rear+1900,cy,floor,650,90)


    # Architectural reliefs are embedded directly along the curved canyon
    # shoulders. No masonry boxes are added to the rounded rock outcrop.
    def canyon_x(yy,zz):
        return front(yy,zz)+SHIFT-2800*(zz/crown(yy))**5-civic_cut(yy,zz,cy,cz,ry,depth)
    for side in (-1,1):
        for j,offset in enumerate((7200,8100)):
            yy=cy+side*offset;zz=floor+60
            points=[]
            for k in (-1,1):
                yp=yy+k*650;xp=canyon_x(yp,zz+450)+100
                points.append((xp,yp))
                place('Forum cliff pilaster %d %d %d'%(side,j,k),'ColumnIonic1',xp,yp,zz,900,90)
            (xa,ya),(xb,yb)=points
            angle=math.degrees(math.atan2(yb-ya,xb-xa))
            span('Forum cliff cornice %d %d'%(side,j),'Cornice',(xa+xb)/2,(ya+yb)/2,zz+900,math.hypot(xb-xa,yb-ya)+180,angle,depth_scale=.3)
            place('Forum cliff niche %d %d'%(side,j),'StoneArch',canyon_x(yy,zz+400)+90,yy,zz,750,angle)

    # Exposed carved elevations stand at the back of small natural rock treads.
    # Interior rooms beyond these facades are intentionally not generated.
    for i,(cy,cz,ry,rz,depth) in enumerate(living):
        rear,lip,reach=dwelling_form(cy,cz,ry,rz)
        xp=rear+SHIFT+100;floor=cz+100
        height=min(1400,rz*1.25)
        place('Dwelling exposed portal %02d'%i,'StoneArch',
              xp,cy,floor,height,90)
        points=[]
        for side in (-1,1):
            yy=cy+side*ry*.52
            place('Dwelling engaged column %02d %d'%(i,side),
                  'SpiralColumn' if i%5==0 else 'ColumnTuscan1',xp+25,yy,floor,height*1.12,90)
        span('Dwelling carved lintel %02d'%i,'Cornice',xp+20,cy,floor+height*1.12,
             ry*1.30,90,depth_scale=.3)
        if chamber_state(cy) != 'open':
            for piece in range(3):
                vv=[];tt=[];rings=8;sectors=12
                sx=160+piece*35;sy=150+piece*45;sz=180+(2-piece)*100
                for k in range(rings+1):
                    latitude=math.pi*k/rings
                    for q in range(sectors):
                        angle=math.tau*q/sectors
                        wear=1+.14*noise(q*1.3+piece,k*.9+i)
                        vv.append((xp+80+sx*math.sin(latitude)*math.cos(angle)*wear,
                                   cy+(piece-1)*180+sy*math.sin(latitude)*math.sin(angle)*wear,
                                   floor+sz*.6+sz*math.cos(latitude)*wear))
                for k in range(rings):
                    for q in range(sectors):
                        a=k*sectors+q;b=k*sectors+(q+1)%sectors
                        tt.extend(((a,a+sectors,b),(b,a+sectors,b+sectors)))
                actor('Dwelling fallen stone %d %d'%(i,piece),mesh('DwellingRubble%d_%d'%(i,piece),vv,tt,stone,recompute_normals=True),tags=tags)
    return temples
