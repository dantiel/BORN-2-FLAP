"""Atlantean dressing of the Yunsha grotto society (Greek + Egyptian + organic).

Composes the imported modular kit into temple facades (columns, arch, cornice,
altar), a flight-platform forum (circle mosaic, rear crescent, paired Icarus
statues, caduceus relief, altar), hero spiral columns, and faint sandstone-tinted wall
bands. All positions are Unreal centimetres; the escarpment lives at x=-80000
offset from the generation-space origin.
"""
import math
import unreal as u
from yunsha_escarpment import noise, smooth, crown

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

    def terrace(label,cx,cy,z,rx,ry,thickness=180):
        # The usable top is flat, but its perimeter and supporting rock are not.
        # Civic podiums reach the terrain; smaller ledges root back into the cliff.
        civic=label.startswith(('Sanctuary','Flight'))
        dwelling=label.startswith('Dwelling')
        drop=max(thickness,z-ground(cx+rx*.5,cy)+220) if civic else (max(1500,thickness) if dwelling else thickness)
        n=96; rings=18 if civic else 10
        verts=[(cx,cy,z)];tris=[]
        for k in range(rings+1):
            t=k/rings
            radius=1-.16*math.sin(math.pi*t)+(.34*t*t if civic else -.12*t)
            retreat=(rx*.60 if civic else rx*.85)*t
            for i in range(n):
                angle=math.tau*i/n
                # Long wind-cut flutes are interrupted by tilted resistant beds.
                grain=noise(math.cos(angle)*3+cx*.00013,math.sin(angle)*3+cy*.00017)
                beds=.035*math.sin(t*21+angle*.6)+.025*noise(angle*3,t*12)
                worn=1+(.018 if k==0 else .09)*grain+(beds if k else 0)
                x=cx-retreat+rx*radius*worn*math.cos(angle)
                y=cy+ry*radius*worn*math.sin(angle)
                zz=z-drop*t
                verts.append((x,y,zz))
        # Split the flat top from the sidewall normal fan; long rock roots must
        # not pull the landing normals sideways and streak the triplanar texture.
        top=len(verts);verts.extend(verts[1:n+1])
        for i in range(n):
            j=(i+1)%n;tris.append((0,top+i,top+j))
            for k in range(rings):
                a=1+k*n+i;b=1+k*n+j
                tris.extend(((a,a+n,b),(b,a+n,b+n)))
        return actor(label,mesh('Atlantean_'+label,verts,tris,stone,recompute_normals=True),tags=tags)

    def natural_bench(label,cy,cz,ry,depth,forum=False):
        # A continuous terrain heightfield, with no slab rim or overhang. The
        # forecourt lies behind the old canyon face; its apron is a broad hill.
        mx=front(cy,cz)+SHIFT;floor=cz+(110 if forum else 95)
        x0,x1=mx-depth*1.10,mx+7200
        y0,y1=cy-ry*1.55,cy+ry*1.55
        nx,ny=max(48,int((x1-x0)/220)),max(48,int((y1-y0)/220))
        vv=[];tt=[]
        for j in range(ny+1):
            y=y0+(y1-y0)*j/ny
            for i in range(nx+1):
                x=x0+(x1-x0)*i/nx
                # Rounded mesa lobe, rooted westward into the uncut mountain.
                rx=8500 if forum else depth*.72
                cx=mx-(4200 if forum else depth*.28)
                dy=(y-cy)/ry
                front_dx=max(0,(x-cx)/rx)
                radius=math.sqrt(front_dx*front_dx+dy*dy)
                radius+=.018*noise(x/2100,y/1700)
                side=.85*(1-smooth(.88,1.04,radius))+.15*(1-smooth(1.0,1.25,radius))
                fall=1
                base=ground(x,y)-35
                h=side*fall
                z=base+(floor-base)*h
                z+=h*(1-h)*(170*noise(x/1200,y/900)+80*noise(x/300,y/400))
                vv.append((x,y,z))
        for j in range(ny):
            for i in range(nx):
                a=j*(nx+1)+i;b=a+1;c=a+nx+1
                tt.extend(((a,b,c),(b,c+1,c)))
        return actor(label,mesh('Atlantean_'+label,vv,tt,stone,recompute_normals=True),tags=tags)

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
        mx=front(cy,cz)+SHIFT;fx=mx-depth*.40;floor=cz+100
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
    mx=front(cy,cz)+SHIFT;cx=mx-6500;floor=cz+110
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
        xx=front(yy,zz)+SHIFT-2800*(k/180)**5-depth*(1-smooth(.86,1.25,abs(yy-cy)/ry))*smooth(cz-160,cz+70,zz)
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

    for side in (-1,1):
        for offset in (1600,8200):
            y=cy+side*offset
            masonry('Forum rear pier %d %d'%(side,offset),rear-60,y,floor,500,3100,1000)
            place('Forum rear column %d %d'%(side,offset),'SpiralColumn' if offset==8200 else 'ColumnTuscan1',rear,y,floor,3100,90)
        span('Forum altar cornice %d'%side,'Cornice',rear,cy+side*4900,floor+3100,7000,depth_scale=.25)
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
    place('Rear shrine carved arch','ArchTemple',rear-200,cy,floor,3300,90)

    # Architectural reliefs are embedded directly along the curved canyon
    # shoulders. No masonry boxes are added to the rounded rock outcrop.
    def canyon_x(yy,zz):
        return front(yy,zz)+SHIFT-2800*(zz/crown(yy))**5-depth*(1-smooth(.86,1.25,abs(yy-cy)/ry))
    for side in (-1,1):
        for j,offset in enumerate((9600,11300)):
            yy=cy+side*offset;zz=floor+400
            points=[]
            for k in (-1,1):
                yp=yy+k*650;xp=canyon_x(yp,zz+1100)+100
                points.append((xp,yp))
                place('Forum cliff pilaster %d %d %d'%(side,j,k),'ColumnIonic1',xp,yp,zz,2200,90)
            (xa,ya),(xb,yb)=points
            angle=math.degrees(math.atan2(yb-ya,xb-xa))
            span('Forum cliff cornice %d %d'%(side,j),'Cornice',(xa+xb)/2,(ya+yb)/2,zz+2200,math.hypot(xb-xa,yb-ya)+180,angle,depth_scale=.3)
            place('Forum cliff niche %d %d'%(side,j),'StoneArch',canyon_x(yy,zz+900)+90,yy,zz,1750,angle)

    # Dwelling scale is retained, with individual thresholds and sparse portals.
    for i,(cy,cz,ry,rz,depth) in enumerate(living):
        mx=front(cy,cz)+SHIFT
        terrace('Dwelling threshold %02d'%i,mx-depth*.32,cy,cz+95,depth*.58,ry*.72,140)
        if i%6==0:
            place('Dwelling carved portal %02d'%i,'CarvedDoor' if i%12==0 else 'StoneArch',
                  mx-depth*.74,cy,cz+100,min(1250,rz*1.15),0 if i%12==0 else 90)
    return temples
