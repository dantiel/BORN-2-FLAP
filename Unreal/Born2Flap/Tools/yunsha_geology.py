"""Shared mesh/material adapter for YUNSHA's sparse sandstone geology."""
import math
import random
from yunsha_escarpment import noise, smooth
from yunsha_sculpture import VIEWS

TAG = 'YunshaGeology'


def grid(x0, y0, nx, ny, step, ground, height):
    verts, tris = [], []
    for j in range(ny + 1):
        for i in range(nx + 1):
            x, y = x0 + i * step, y0 + j * step
            h=height(x,y)
            # Feather the dune toe into the terrain. A 90cm buried edge cut
            # across a still-steep slope and left a visible shading boundary.
            verts.append((x, y, ground(x, y) - 1 + h*smooth(0,350,h)))
    for j in range(ny):
        for i in range(nx):
            k = j * (nx + 1) + i
            # The generator's mesh adapter reverses these to UE winding.
            tris.extend(((k, k + 1, k + nx + 1),
                         (k + 1, k + nx + 2, k + nx + 1)))
    return verts, tris


def build(mesh, actor, ground, materials):
    from yunsha_sculpture import build as sculpt, dress_scans, connect_existing
    count = 0
    def emit(name, geometry, mat):
        nonlocal count
        verts, tris = geometry
        actor(name, mesh(name, verts, tris, mat, recompute_normals=True), tags=[TAG]+(['YunshaSummitPOI'] if name.startswith('Summit_') else []))
        count += 1
    sculpt(emit, ground, materials)
    from yunsha_summits import build as build_summits
    build_summits(emit, materials)
    connect_existing(emit, ground, materials)
    count += dress_scans(actor, materials, TAG, ground)
    build_dunes(emit, ground, materials)
    return count


def build_dunes(emit, ground, materials):
    r = random.Random(281126)
    # Preserve the already-saved dune sea while the northern geology changes.
    for _ in range(33):r.random()
    # Dune-only southwest sea. Every dune stays well outside Lunya's flat basin.
    for j in range(5):
        for i in range(5):
            cx = -263000+i*30000+r.uniform(-5000,5000)
            cy = -144000+j*37000+r.uniform(-4500,4500)
            phase, height = r.random()*math.tau, r.uniform(1600,4300)
            def dune(x,y,cx=cx,cy=cy,phase=phase,height=height):
                dx,dy=x-cx,y-cy
                along,across=.86*dx+.51*dy,-.51*dx+.86*dy
                v=across/17000
                crest=along-6800*(v*v-.3)-900*math.sin(v*3+phase)
                width=9000-5500*smooth(-1400,2100,crest)
                edge=(1-smooth(17000,23000,abs(dx)))*(1-smooth(17000,23000,abs(dy)))
                return height*math.exp(-1.7*(crest/width)**2-1.8*v**4)*edge
            emit('ErgCrescent_%d_%d'%(i,j),grid(cx-23000,cy-23000,92,92,500,ground,dune),materials[3])


def make_materials(material, expr, custom, out):
    import unreal as u
    result=[]
    texture='/Game/Shiomori/Cliffs/Textures/T_Cliff_rock_face_03_Diffuse'
    for name,tint in [('AeolianOchre',(.72,.39,.19)),('AeolianChalk',(.83,.66,.43)),
                      ('AeolianIron',(.53,.23,.105)),('ErgSilica',(1.,.76,.44)),
                      ('AeolianBuriedBed',(.72,.39,.19))]:
        m=material(name,tint)
        p,n=expr(m,'WorldPosition'),expr(m,'VertexNormalWS')
        tex=expr(m,'TextureObject',texture=u.load_asset(texture))
        tint_code='float3(%s)' % ','.join(str(v) for v in tint)
        normal_inputs={'P':p,'N':n}
        if name=='ErgSilica':
            from yunsha_sand import normal_code, normal_inputs as sand_inputs
            from yunsha_oasis import ground_material
            ground_material(m,expr,custom,out,'/Game/Shiomori/Textures/T_Sand_Diffuse')
            out(custom(m,normal_code(),sand_inputs(m,expr)),'NORMAL')
            m.set_editor_property('tangent_space_normal',False)
            u.MaterialEditingLibrary.recompile_material(m)
            assert u.EditorAssetLibrary.save_loaded_asset(m)
            result.append(m)
            continue
        else:
            code='''float3 w=pow(abs(N),4);w/=max(.0001,w.x+w.y+w.z);
            float3 detail=Texture2DSample(T,TSampler,P.yz/700).rgb*w.x+Texture2DSample(T,TSampler,P.xz/700).rgb*w.y+Texture2DSample(T,TSampler,P.xy/700).rgb*w.z;
            float bed=P.z+410*sin(P.x*.00012)+230*sin(P.y*.00019)+90*sin(P.x*.0011+P.y*.0008);
            float strata=.5+.5*sin(bed*.0023+2.1*sin(bed*.00071)+.8*sin(P.x*.00041+P.y*.00037));
            float varnish=.5+.5*sin(P.x*.00053+sin(P.y*.00031)*3+P.z*.0008);
            float3 stone=TINT*(.88+.12*strata)*(.84+.16*varnish)*(0.65+detail*.65);
            float sand=smoothstep(.68,.96,N.z)*.22;
            return lerp(stone,float3(.78,.57,.32),sand);'''
            normal_inputs['T']=expr(m,'TextureObject',texture=u.load_asset('/Game/Shiomori/Cliffs/Textures/T_Cliff_rock_face_03_nor_dx'))
            normal='''float strata=cos(P.z*.0023+2.1*sin(P.z*.00071));
            float3 tangent=float3(0,0,1)-N*N.z;
            float3 w=pow(abs(N),4);w/=max(.0001,w.x+w.y+w.z);
            float3 tx=Texture2DSample(T,TSampler,P.yz/380).rgb*2-1;
            float3 ty=Texture2DSample(T,TSampler,P.xz/380).rgb*2-1;
            float3 tz=Texture2DSample(T,TSampler,P.xy/380).rgb*2-1;
            float3 grain=float3(0,tx.x,tx.y)*w.x+float3(ty.x,0,ty.y)*w.y+float3(tz.x,tz.y,0)*w.z;
            return normalize(N+tangent*.055*strata+grain*.35);'''
        if name=='AeolianBuriedBed':
            # Dark mineral varnish on low exposed beds avoids pale path-like
            # bands across the sand. Their relief, not a bright outline,
            # establishes the geological connections.
            code=code.replace('return lerp(stone,float3(.78,.57,.32),sand);',
                              'return lerp(stone,float3(.78,.57,.32),sand)*.38;')
        out(custom(m,code.replace('TINT',tint_code),{'P':p,'N':n,'T':tex}),'BASE_COLOR')
        out(custom(m,normal,normal_inputs),'NORMAL')
        m.set_editor_property('tangent_space_normal',False)
        u.MaterialEditingLibrary.recompile_material(m)
        assert u.EditorAssetLibrary.save_loaded_asset(m)
        result.append(m)
    return result
