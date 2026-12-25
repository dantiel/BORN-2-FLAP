"""Murex Spire Aerodrome — "the Living Hub". Deterministic procedural airport.

Canonical concept: docs/murex-spire-aerodrome.md. Seed 290926 is the single
source of truth for the whole layout. All geometry is code-authored primitives
(no downloads, no scans) following the established generator pattern
(create_yunsha_map.py). World units are centimetres.

Layout: a 4x4 km airport core and distant horizon; a continuous Murex shell
lying along +X with a park-facing aperture, recessed glazed main hall, one
upward tower spine and six diminishing airside gate spines with scale aircraft.
The architectural proportions follow golden-ratio growth and Fibonacci rhythm.
"""
import math
import re
import random
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from murex_shell_geometry import (
    build_scene, MATERIAL_HINTS, CHALK, NACRE, OCHRE, BODY_X, AXIS_Y, AXIS_Z,
    GLASS_CLOUD_METRES, GLASS_BRONZE, GLASS_PLATINUM, GLASS_CHAMPAGNE, GLASS_ROSEGOLD, GLASS_BRASS,
    AXIS_DIP, LAMELLAE_PER_TURN, LAMELLA_CONTRAST, LAMELLA_WARP_PER_METRE,
    TOWER_BASE, TOWER_DECK, GALLERY,
)
from world_surface import triplanar_material
from project_guard import require_project
require_project()

A = u.AssetToolsHelpers.get_asset_tools()
E = u.EditorAssetLibrary
M = u.MaterialEditingLibrary
ROOT = '/Game/Murex'
rng = random.Random(290926)

# --- GDD parameter table (docs/murex-spire-aerodrome.md) -------------------
SEED = 290926
RUNWAY_LENGTH = 3200.0      # m, along the baseline
RUNWAY_HALF = 160000.0      # cm
RUNWAY_HALF_W = 3000.0      # cm (60 m)
HOTSPOT_DENSITY = 1.0
CORE = 200000.0             # cm (2 km half-extent -> 4x4 km core)
REVISION = 'cabritii-mantle-mosaic-v5'
HORIZON_RADIUS = 920000.0
GOLDEN_ANGLE = math.tau / ((1 + math.sqrt(5)) / 2) ** 2
BASINS = [(-150000.0, 150000.0, 32000.0, 22000.0),
          (135000.0, 145000.0, 28000.0, 20000.0),
          (150000.0, -140000.0, 26000.0, 18000.0)]

for folder in ('Maps', 'Meshes', 'Materials'):
    E.make_directory(ROOT + '/' + folder)
world = u.EditorLoadingAndSavingUtils.new_blank_map(False)
world.get_world_settings().set_editor_property('force_no_precomputed_lighting', True)
generated_meshes = set()

# --------------------------------------------------------------------------
# Material graph helpers (pin names per the verified UE5.8 convention)
# --------------------------------------------------------------------------
def expr(mat, kind, **properties):
    n = M.create_material_expression(mat, getattr(u, 'MaterialExpression' + kind))
    for k, v in properties.items():
        n.set_editor_property(k, v)
    return n

def link(a, b, pin, output=''):
    assert M.connect_material_expressions(a, output, b, '' if pin == 'Input' else pin), \
        'Invalid material connection ' + pin

def out(n, prop, output=''):
    M.connect_material_property(n, output, getattr(u.MaterialProperty, 'MP_' + prop))

def scalar(m, value):
    return expr(m, 'Constant', r=value)

def color(m, c):
    return expr(m, 'Constant3Vector', constant=u.LinearColor(*c, 1))

def custom(mat, code, inputs):
    n = expr(mat, 'Custom', code=code, output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins = []
    for name in inputs:
        p = u.CustomInput()
        p.set_editor_property('input_name', name)
        pins.append(p)
    n.set_editor_property('inputs', pins)
    for name, value in inputs.items():
        link(value, n, name)
    return n


def texsample(mat, path, uv=None, normal=False):
    n = expr(mat, 'TextureSample', texture=u.load_asset(path))
    if normal:
        n.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    if uv:
        link(uv, n, 'UVs')
    return n


def texcoord(mat, u_scale=1.0, v_scale=1.0):
    n = expr(mat, 'TextureCoordinate')
    n.set_editor_property('u_tiling', u_scale)
    n.set_editor_property('v_tiling', v_scale)
    return n


NOISE_HLSL = ('float2 p=P.xy/Scale; float2 f=frac(p); p=floor(p);\n'
              'f = f*f*(3.0-2.0*f);\n'
              'float a = frac(sin(dot(p, float2(12.9898,78.233)))*43758.5453);\n'
              'float b = frac(sin(dot(p+float2(1,0), float2(12.9898,78.233)))*43758.5453);\n'
              'float c = frac(sin(dot(p+float2(0,1), float2(12.9898,78.233)))*43758.5453);\n'
              'float d = frac(sin(dot(p+float2(1,1), float2(12.9898,78.233)))*43758.5453);\n'
              'float n = lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);\n'
              'return float3(n, n, n);')


# Three-octave value-noise, normalised to a 1 +/- Grain multiplier, used as a
# world-space aggregate grain for pavement so it tiles seamlessly across slabs.
FBM_HLSL = ('float2 q = P.xy / Scale;\n'
            'float f = 0.0; float amp = 0.5; float2 s = q;\n'
            'for (int i = 0; i < 4; i++) {\n'
            '    float2 g = floor(s); float2 fr = frac(s);\n'
            '    fr = fr * fr * (3.0 - 2.0 * fr);\n'
            '    float a = frac(sin(dot(g, float2(12.9898,78.233))) * 43758.5453);\n'
            '    float b = frac(sin(dot(g + float2(1,0), float2(12.9898,78.233))) * 43758.5453);\n'
            '    float c = frac(sin(dot(g + float2(0,1), float2(12.9898,78.233))) * 43758.5453);\n'
            '    float d = frac(sin(dot(g + float2(1,1), float2(12.9898,78.233))) * 43758.5453);\n'
            '    f += amp * lerp(lerp(a,b,fr.x), lerp(c,d,fr.x), fr.y);\n'
            '    amp *= 0.5; s *= 2.03;\n'
            '}\n'
            'float v = 1.0 + Grain * (f * 2.0 - 1.0);\n'
            'return float3(v, v, v);')


# Crisp world-space tile joints (dark lines) for concrete panels.
JOINT_HLSL = ('float2 f = frac(P.xy / JointSize);\n'
              'float2 d = min(f, 1.0 - f);\n'
              'float2 grid = 1.0 - smoothstep(0.0, JointWidth, d);\n'
              'float joint = 1.0 - max(grid.x, grid.y) * JointDepth;\n'
              'return float3(joint, joint, joint);')


# Discrete crushed-stone aggregate: one rounded pebble per grid cell with a
# jittered centre and size. Reads as exposed aggregate, not smooth noise.
SPECKLE_HLSL = ('float2 p = P.xy / Scale;\n'
                'float2 id = floor(p);\n'
                'float2 f = frac(p);\n'
                'float2 rnd = frac(sin(id * float2(127.1, 311.7)) * 43758.5453);\n'
                'float2 ctr = 0.32 + 0.36 * rnd;\n'
                'float rad = 0.14 + 0.18 * frac(rnd.y * 7.31);\n'
                'float d = length(f - ctr);\n'
                'float peb = 1.0 - smoothstep(rad, rad + 0.06, d);\n'
                'return float3(peb, peb, peb);')

def material(name, tint, metal=0.0, rough=0.9, noise_scale=0.0, noise_amount=0.15,
             emissive=0.0, glass=False, translucent=False, opacity=1.0):
    path = ROOT + '/Materials/M_' + name
    mat = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('M_' + name, ROOT + '/Materials', u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    base = color(mat, tint)
    if noise_scale > 0:
        n = custom(mat, NOISE_HLSL, {'P': expr(mat, 'WorldPosition'), 'Scale': scalar(mat, noise_scale)})
        blend = expr(mat, 'LinearInterpolate')
        link(color(mat, (1 - noise_amount, 1 - noise_amount, 1 - noise_amount)), blend, 'A')
        link(color(mat, (1 + noise_amount, 1 + noise_amount, 1 + noise_amount)), blend, 'B')
        link(n, blend, 'Alpha')
        mul = expr(mat, 'Multiply')
        link(base, mul, 'A')
        link(blend, mul, 'B')
        base = mul
    out(base, 'BASE_COLOR')
    out(scalar(mat, rough), 'ROUGHNESS')
    out(scalar(mat, metal), 'METALLIC')
    if emissive > 0:
        glow = expr(mat, 'Multiply')
        link(base, glow, 'A')
        link(scalar(mat, emissive), glow, 'B')
        out(glow, 'EMISSIVE_COLOR')
    if glass:
        mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        f = expr(mat, 'Fresnel', exponent=2.2, base_reflect_fraction=0.06)
        mul = expr(mat, 'Multiply')
        link(f, mul, 'A')
        link(scalar(mat, 0.55), mul, 'B')
        alpha = expr(mat, 'Add')
        link(mul, alpha, 'A')
        link(scalar(mat, 0.28), alpha, 'B')
        out(alpha, 'OPACITY')
        out(scalar(mat, 0.92), 'METALLIC')
        out(scalar(mat, 0.05), 'ROUGHNESS')
        spec = expr(mat, 'Multiply')
        link(f, spec, 'A')
        link(scalar(mat, 0.6), spec, 'B')
        out(spec, 'SPECULAR')
    elif translucent:
        mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        out(scalar(mat, opacity), 'OPACITY')
    mat.set_editor_property("used_with_nanite", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mat.set_editor_property('two_sided', True)
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


def paved(name, tint, rough=0.9, grain_scale=300., grain_amt=0.25, metal=0.0,
          macro_scale=0., macro_amt=0.0, joint_size=0., joint_depth=0.0,
          agg_tint=None, agg_amt=0.0, speckle_scale=0., stain_scale=0., stain_amt=0.0):
    """Procedural pavement: multi-octave aggregate grain, optional exposed
    aggregate, weathering stains and tile joints — all world-space so seams
    tile across slabs."""
    path = ROOT + '/Materials/M_' + name
    mat = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('M_' + name, ROOT + '/Materials', u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    base = color(mat, tint)
    grain = custom(mat, FBM_HLSL, {'P': expr(mat, 'WorldPosition'),
                                   'Scale': scalar(mat, grain_scale),
                                   'Grain': scalar(mat, grain_amt)})
    mul = expr(mat, 'Multiply')
    link(base, mul, 'A')
    link(grain, mul, 'B')
    base = mul
    if agg_tint is not None:
        # Exposed aggregate: discrete crushed-stone speckle blended toward a
        # darker stone tone, so it reads as real pebbles rather than noise.
        spk = custom(mat, SPECKLE_HLSL, {'P': expr(mat, 'WorldPosition'),
                                         'Scale': scalar(mat, speckle_scale)})
        amp = expr(mat, 'Multiply')
        link(spk, amp, 'A')
        link(scalar(mat, agg_amt), amp, 'B')
        agg = expr(mat, 'LinearInterpolate')
        link(base, agg, 'A')
        link(color(mat, agg_tint), agg, 'B')
        link(amp, agg, 'Alpha')
        base = agg
    if macro_scale > 0:
        mac = custom(mat, NOISE_HLSL, {'P': expr(mat, 'WorldPosition'), 'Scale': scalar(mat, macro_scale)})
        amp = expr(mat, 'Multiply')
        link(scalar(mat, 2.0 * macro_amt), amp, 'A')
        link(mac, amp, 'B')
        bias = expr(mat, 'Add')
        link(amp, bias, 'A')
        link(scalar(mat, 1.0 - macro_amt), bias, 'B')
        patch = expr(mat, 'Multiply')
        link(base, patch, 'A')
        link(bias, patch, 'B')
        base = patch
    if stain_scale > 0:
        # Large-scale weathering: water marks, tire tracks, sun-bleached patches.
        st = custom(mat, NOISE_HLSL, {'P': expr(mat, 'WorldPosition'), 'Scale': scalar(mat, stain_scale)})
        dark = color(mat, (1.0 - stain_amt, 1.0 - stain_amt, 1.0 - stain_amt))
        s_lerp = expr(mat, 'LinearInterpolate')
        link(color(mat, (1.0, 1.0, 1.0)), s_lerp, 'A')
        link(dark, s_lerp, 'B')
        link(st, s_lerp, 'Alpha')
        smul = expr(mat, 'Multiply')
        link(base, smul, 'A')
        link(s_lerp, smul, 'B')
        base = smul
    if joint_size > 0:
        jt = custom(mat, JOINT_HLSL, {'P': expr(mat, 'WorldPosition'),
                                      'JointSize': scalar(mat, joint_size),
                                      'JointWidth': scalar(mat, 0.06),
                                      'JointDepth': scalar(mat, joint_depth)})
        jmul = expr(mat, 'Multiply')
        link(base, jmul, 'A')
        link(jt, jmul, 'B')
        base = jmul
    out(base, 'BASE_COLOR')
    out(scalar(mat, rough), 'ROUGHNESS')
    out(scalar(mat, metal), 'METALLIC')
    mat.set_editor_property('used_with_nanite', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('two_sided', True)
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


def real_grass():
    path = ROOT + '/Materials/M_TerrainGrass'
    mat = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('M_TerrainGrass', ROOT + '/Materials', u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    # Moderate tiling so actual blade detail shows (not the old 0.12 stretch).
    uv = texcoord(mat, 3.0, 3.0)
    diffuse = texsample(mat, '/Game/Nature/T_CampusGrass_Diffuse', uv)
    # World-space dry/lush wash: warm tan in dry patches, deep green in wet, so
    # the field reads as varied meadow rather than one flat colour.
    mac = custom(mat, NOISE_HLSL, {'P': expr(mat, 'WorldPosition'), 'Scale': scalar(mat, 2600.)})
    tone = expr(mat, 'LinearInterpolate')
    link(color(mat, (0.62, 0.80, 0.38)), tone, 'A')   # lush: deepen green
    link(color(mat, (1.04, 0.92, 0.60)), tone, 'B')   # dry: warm tan
    link(mac, tone, 'Alpha')
    tinted = expr(mat, 'Multiply'); link(diffuse, tinted, 'A'); link(tone, tinted, 'B')
    # Fine world-space patch to break up visible texture tiling.
    fine = custom(mat, NOISE_HLSL, {'P': expr(mat, 'WorldPosition'), 'Scale': scalar(mat, 380.)})
    famp = expr(mat, 'Multiply'); link(fine, famp, 'A'); link(scalar(mat, 0.22), famp, 'B')
    fbias = expr(mat, 'Add'); link(famp, fbias, 'A'); link(scalar(mat, 0.89), fbias, 'B')
    patch = expr(mat, 'Multiply'); link(tinted, patch, 'A'); link(fbias, patch, 'B')
    out(patch, 'BASE_COLOR')
    out(texsample(mat, '/Game/Nature/T_CampusGrass_Rough', uv), 'ROUGHNESS')
    out(texsample(mat, '/Game/Nature/T_CampusGrass_nor_dx', uv, normal=True), 'NORMAL')
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_nanite', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


def park_grass():
    """Short, mown lawn for the entrance park. Dense tiling of the same grass
    texture so it reads as cut grass, not the wild meadow of the airside."""
    path = ROOT + '/Materials/M_ParkGrass'
    mat = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('M_ParkGrass', ROOT + '/Materials', u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    uv = texcoord(mat, 2.0, 2.0)
    out(texsample(mat, '/Game/Nature/T_CampusGrass_Diffuse', uv), 'BASE_COLOR')
    out(texsample(mat, '/Game/Nature/T_CampusGrass_Rough', uv), 'ROUGHNESS')
    out(texsample(mat, '/Game/Nature/T_CampusGrass_nor_dx', uv, normal=True), 'NORMAL')
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_nanite', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


# Real high-res seamless PBR surfaces (Saved/WorldTextureSource) replace the
# old flat procedural pavement/ground. Macro weathering + panel joints stay
# world-space in the material so the texture never reads as a repeating decal.
asphalt = triplanar_material('/Game/Murex/Materials/M_Asphalt', 'asphalt', (1, 1, 1),
                             metres=3.0, rough_min=0.5, macro_scale=3000., macro_amt=0.08)
asphalt_dark = triplanar_material('/Game/Murex/Materials/M_AsphaltDark', 'asphalt', (0.62, 0.62, 0.64),
                                  metres=3.0, rough_min=0.5, macro_scale=3000., macro_amt=0.06)
concrete = triplanar_material('/Game/Murex/Materials/M_Concrete', 'concrete', (1, 1, 1),
                              metres=3.0, rough_min=0.5, joint_size=480., joint_depth=0.38,
                              macro_scale=1900., macro_amt=0.03)
grass = triplanar_material('/Game/Murex/Materials/M_TerrainGrass', 'rocky_meadow', (1, 1, 1),
                           metres=2.5, rough_min=0.5)
wetland = material('Wetland', (0.10, 0.15, 0.14), metal=0.15, rough=0.42)
white_paint = material('WhitePaint', (0.86, 0.86, 0.84), rough=0.5, emissive=0.05)
yellow_paint = material('YellowPaint', (0.80, 0.62, 0.15), rough=0.5, emissive=0.05)
steel = material('Steel', (0.42, 0.44, 0.48), metal=0.85, rough=0.38)
glass_mat = material('Glass', (0.55, 0.72, 0.82), glass=True)
tower_shaft = material('TowerShaft', (0.62, 0.60, 0.56), rough=0.85, noise_scale=400, noise_amount=0.10)
skyline = material('Skyline', (0.52, 0.56, 0.66), rough=1.0, emissive=0.12)
horizon_ground = material('HorizonGround', (0.45, 0.48, 0.38), rough=1.0)
hill = material('Hill', (0.42, 0.46, 0.34), rough=1.0, noise_scale=800, noise_amount=0.30)
amber_light = material('AmberLight', (1.0, 0.75, 0.25), rough=0.4, emissive=10)
green_light = material('GreenLight', (0.15, 1.0, 0.4), rough=0.4, emissive=10)
red_light = material('RedLight', (1.0, 0.15, 0.1), rough=0.4, emissive=10)
laser_lens = material('LaserLens', (0.1, 1.0, 0.5), rough=0.3, emissive=14)
beam_mat = material('Beam', (0.2, 1.0, 0.6), rough=0.5, emissive=3.0, translucent=True, opacity=0.18)
orange = material('Orange', (0.9, 0.4, 0.1), rough=0.7, emissive=0.2)
dark_door = material('DarkDoor', (0.08, 0.08, 0.10), rough=0.7)
radar_white = material('RadarWhite', (0.85, 0.85, 0.85), rough=0.5, emissive=0.08)

# --------------------------------------------------------------------------
# Mesh / actor helpers (mirrors create_yunsha_map.py)
# --------------------------------------------------------------------------
def mesh_core(name, verts, tris, mat, collision=True, uvs=None, additional=(), face_slots=None, face_tints=None):
    name = re.sub(r'[^A-Za-z0-9_]', '_', name)
    path = ROOT + '/Meshes/SM_' + name
    generated_meshes.add(path)
    sm = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('SM_' + name, ROOT + '/Meshes', u.StaticMesh, None)
    md = sm.create_static_mesh_description()
    md.reserve_new_vertices(len(verts))
    md.reserve_new_vertex_instances(len(verts))
    md.reserve_new_polygons(len(tris))
    groups,slots = [],[]
    for slot, surface in enumerate((mat,*additional)):
        pg = md.create_polygon_group()
        slot_name = 'Surface' if slot==0 else f'Glazing{slot}'
        md.set_polygon_group_material_slot_name(pg,slot_name)
        groups.append(pg)
        slots.append(u.StaticMaterial(material_interface=surface, material_slot_name=slot_name))
    sm.set_editor_property('static_materials',slots)
    ids, vertex_ids = [],[]
    for index, (x, y, z) in enumerate(verts):
        v = md.create_vertex()
        md.set_vertex_position(v, u.Vector(x, y, z))
        i = md.create_vertex_instance(v)
        md.set_vertex_instance_uv(i, u.Vector2D(*uvs[index]) if uvs is not None else u.Vector2D(x / 400, y / 400), 0)
        ids.append(i)
        vertex_ids.append(v)
    glass_corners = {}
    for index,(a,b,c) in enumerate(tris):
        slot=face_slots[index] if face_slots is not None else 0
        if slot and face_tints is not None:
            # One optical coating per pane. Preserve the shell pigment UV on
            # the other side of a leading edge using a second vertex instance.
            tint=face_tints[index]
            corners=[]
            for vertex in (a,c,b):
                key=(vertex,tint)
                if key not in glass_corners:
                    corner=md.create_vertex_instance(vertex_ids[vertex])
                    md.set_vertex_instance_uv(corner,u.Vector2D(*tint),0)
                    glass_corners[key]=corner
                corners.append(glass_corners[key])
            md.create_triangle(groups[slot],corners)
        else:
            md.create_triangle(groups[slot],[ids[a],ids[c],ids[b]])
    sm.set_editor_property('allow_cpu_access', True)
    if collision:
        body = sm.get_editor_property('body_setup')
        if body is None:
            sm.build_from_static_mesh_descriptions([md], False, False)
            body = sm.get_editor_property('body_setup')
        body.set_editor_property('collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        # These architectural surfaces must block from above and below, while
        # keeping their actual openings instead of enclosing them in hulls.
        body.set_editor_property('double_sided_geometry', True)
    # Build after the collision flags are configured, so physics is cooked
    # with the same two-sided surface policy on fresh and existing assets.
    sm.build_from_static_mesh_descriptions([md], False, False)
    for slot,surface in enumerate((mat,*additional)):
        sm.set_material(slot,surface)
    assert E.save_loaded_asset(sm)
    return sm

def loft(name, rings, mat, caps=True, collision=True):
    """rings: [(z, [(x,y), ...])]; same vertex count per ring. Caps via fans."""
    verts = []
    tris = []
    n = len(rings[0][1])
    for z, pts in rings:
        for x, y in pts:
            verts.append((x, y, z))
    for j in range(len(rings) - 1):
        for i in range(n):
            a = j * n + i
            b = j * n + (i + 1) % n
            c = (j + 1) * n + i
            d = (j + 1) * n + (i + 1) % n
            tris.extend([(a, b, c), (b, d, c)])
    if caps:
        top_z, top_pts = rings[-1]
        cx = sum(p[0] for p in top_pts) / n
        cy = sum(p[1] for p in top_pts) / n
        verts.append((cx, cy, top_z))
        top = len(verts) - 1
        base = (len(rings) - 1) * n
        for i in range(n):
            tris.append((top, base + (i + 1) % n, base + i))
        bot_z, bot_pts = rings[0]
        cx = sum(p[0] for p in bot_pts) / n
        cy = sum(p[1] for p in bot_pts) / n
        verts.append((cx, cy, bot_z))
        bot = len(verts) - 1
        for i in range(n):
            tris.append((bot, i, (i + 1) % n))
    return mesh_core(name, verts, tris, mat, collision)

def strip(name, x0, x1, profile, mat, collision=True, thickness=0.0):
    """Sweep a (y,z) polyline along X from x0 to x1; optional thickness extrudes
    the ribbon upward into a solid strip (paint markings read as thin slabs)."""
    n = len(profile)
    verts = [(x0, y, z) for y, z in profile] + [(x1, y, z) for y, z in profile]
    tris = []
    for i in range(n - 1):
        a, b, c, d = i, i + 1, n + i, n + i + 1
        tris.extend([(a, b, c), (b, d, c)])
    if thickness > 0:
        base = len(verts)
        verts += [(x0, y, z + thickness) for y, z in profile] + \
                 [(x1, y, z + thickness) for y, z in profile]
        for i in range(n - 1):
            a, b, c, d = base + i, base + i + 1, base + n + i, base + n + i + 1
            tris.extend([(a, c, b), (b, c, d)])
        for yi, zi in (profile[0], profile[-1]):
            k = len(verts)
            verts += [(x0, yi, zi), (x1, yi, zi),
                      (x1, yi, zi + thickness), (x0, yi, zi + thickness)]
            tris.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])
    return mesh_core(name, verts, tris, mat, collision)

def fan(name, z, pts, mat, collision=True):
    cx = sum(p[0] for p in pts) / len(pts)
    cy = sum(p[1] for p in pts) / len(pts)
    verts = [(cx, cy, z)] + [(x, y, z) for x, y in pts]
    tris = [(0, 1 + i, 1 + (i + 1) % len(pts)) for i in range(len(pts))]
    return mesh_core(name, verts, tris, mat, collision)

def horizon_skirt():
    # The inner edge reuses *every* coordinate of the four terrain boundaries,
    # including corner heights. Radial projection maps it to the outer circle.
    half = int(CORE)
    perimeter = []
    for t in range(-half,half,1000):
        perimeter.append((t,-half))
    for t in range(-half,half,1000):
        perimeter.append((half,t))
    for t in range(half,-half,-1000):
        perimeter.append((t,half))
    for t in range(half,-half,-1000):
        perimeter.append((-half,t))
    verts = [(x,y,grass_z(x,y)) for x,y in perimeter]
    verts += [(x*HORIZON_RADIUS/math.hypot(x,y), y*HORIZON_RADIUS/math.hypot(x,y), -400.)
              for x,y in perimeter]
    tris = []
    n = len(perimeter)
    for i in range(n):
        j = (i+1)%n
        tris.extend(((i,i+n,j+n),(i,j+n,j)))
    return mesh_core('HorizonSkirt',verts,tris,horizon_ground,collision=False)


def circle(r, n=24):
    return [(r * math.cos(i * math.tau / n), r * math.sin(i * math.tau / n)) for i in range(n)]

def ellipse(rx, ry, n=32):
    return [(rx * math.cos(i * math.tau / n), ry * math.sin(i * math.tau / n)) for i in range(n)]

def actor(label, sm, p=(0, 0, 0), scale=(1, 1, 1), rot=None, collision=True, tags=()):
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*p), rot or u.Rotator())
    a.set_actor_label('Murex ' + label)
    a.tags = ['Murex', *tags]
    c = a.static_mesh_component
    c.set_static_mesh(sm)
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    a.set_actor_scale3d(u.Vector(*scale))
    return a

BATCHES = {}
def batch(kind, mat, collision=True, shape='Cube'):
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch, u.Vector())
    a.set_actor_label('Murex batch ' + kind)
    a.tags = ['Murex']
    c = a.instances
    c.set_static_mesh(u.load_asset('/Engine/BasicShapes/'+shape))
    c.set_material(0, mat)
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    BATCHES[kind] = c
    return c

def inst(kind, p, size, rot=None):
    BATCHES[kind].add_instance(
        u.Transform(location=u.Vector(*p),
                    rotation=rot or u.Rotator(),
                    scale=u.Vector(*(v / 100 for v in size))), False)

# --------------------------------------------------------------------------
# 0.5 Real-asset foliage: trees, conifers, ferns, grass tufts and rocks
#     scattered across the core by deterministic noise. Skips hard surfaces
#     and wetland bowls so the runway, apron and water stay clear.
# --------------------------------------------------------------------------
FOLIAGE_TREES = ['/Game/Nature/SM_Tree0', '/Game/Nature/SM_Tree1', '/Game/Ravenstonefield/Meshes/SM_AutumnTree']
FOLIAGE_CONIFERS = ['/Game/Nature/SM_Fir0', '/Game/Nature/SM_Fir1', '/Game/Nature/SM_Fir2']
FOLIAGE_FERNS = ['/Game/Nature/SM_Fern0', '/Game/Nature/SM_Leaf0', '/Game/Nature/SM_Leaf1']
FOLIAGE_GRASS = ['/Game/Nature/SM_Grass0', '/Game/Nature/SM_Grass1', '/Game/Nature/SM_Grass2']
FOLIAGE_ROCKS = ['/Game/Nature/SM_Rock0', '/Game/Nature/SM_Rock1', '/Game/Nature/SM_Rock2', '/Game/Nature/SM_Rock3']
FOLIAGE_FLOWERS = [
    '/Game/Nature/anthurium_botany_01/anthurium_botany_01/StaticMeshes/anthurium_botany_01_a',
    '/Game/Nature/anthurium_botany_01/anthurium_botany_01/StaticMeshes/anthurium_botany_01_b',
    '/Game/Nature/anthurium_botany_01/anthurium_botany_01/StaticMeshes/anthurium_botany_01_c',
    '/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_01_LOD0',
    '/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_02_LOD0',
    '/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_03_LOD0',
]
FOLIAGE_RICH_GRASS = [
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_mid_a_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_mid_b_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_mid_c_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_small_a_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_small_b_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_tiny_a_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_tiny_b_LOD0',
]
FOLIAGE_LARGE_TREES = [
    '/Game/Nature/island_tree_01/island_tree_01/StaticMeshes/island_tree_01',
    '/Game/Nature/jacaranda_tree/jacaranda_tree/StaticMeshes/jacaranda_tree',
]
FOLIAGE_TROPICAL = [
    '/Game/Nature/calathea_orbifolia_01/calathea_orbifolia_01/StaticMeshes/calathea_orbifolia_01_a',
    '/Game/Nature/calathea_orbifolia_01/calathea_orbifolia_01/StaticMeshes/calathea_orbifolia_01_b',
    '/Game/Nature/calathea_orbifolia_01/calathea_orbifolia_01/StaticMeshes/calathea_orbifolia_01_c',
    '/Game/Nature/calathea_orbifolia_01/calathea_orbifolia_01/StaticMeshes/calathea_orbifolia_01_d',
    '/Game/Nature/calathea_orbifolia_01/calathea_orbifolia_01/StaticMeshes/calathea_orbifolia_01_e',
    '/Game/Nature/fern_02/fern_02/StaticMeshes/fern_02_a',
    '/Game/Nature/fern_02/fern_02/StaticMeshes/fern_02_b',
    '/Game/Nature/fern_02/fern_02/StaticMeshes/fern_02_c',
    '/Game/Nature/fern_02/fern_02/StaticMeshes/fern_02_d',
]
FOLIAGE_MOSS_ROCKS = [
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock01',
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock02',
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock03',
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock04',
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock05',
    '/Game/Nature/rock_moss_set_01/rock_moss_set_01/StaticMeshes/rock_moss_set_01_rock06',
]
FOLIAGE_SHRUBS = [
    '/Game/Nature/fir_sapling_medium/fir_sapling_medium/StaticMeshes/fir_sapling_medium_a_LOD0',
    '/Game/Nature/fir_sapling_medium/fir_sapling_medium/StaticMeshes/fir_sapling_medium_b_LOD0',
    '/Game/Nature/fir_sapling_medium/fir_sapling_medium/StaticMeshes/fir_sapling_medium_c_LOD0',
]
FOLIAGE_TALL_GRASS = [
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_tall_a_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_tall_b_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_tall_c_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_a_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_b_LOD0',
    '/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_c_LOD0',
]


def in_basin(x, y):
    for cx, cy, rx, ry in BASINS:
        if ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 < 1.0:
            return True
    return False


def foliage_batch(kind, mesh_path, collision=True):
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch, u.Vector())
    a.set_actor_label('Murex foliage ' + kind)
    a.tags = ['Murex', 'MurexFoliage']
    c = a.instances
    c.set_static_mesh(u.load_asset(mesh_path))
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    return c


def trunk_batch():
    """Invisible trunk colliders. The canopy is authored NoCollision so the bird
    can fly through the branches; only the trunk (a slim cylinder, not the old
    cube-like whole-canopy box) stays solid."""
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch, u.Vector())
    a.set_actor_label('Murex trunk colliders')
    a.tags = ['Murex', 'MurexFoliage', 'MurexTrunkCollider']
    c = a.instances
    c.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cylinder'))
    c.set_collision_profile_name('BlockAll')
    c.set_visibility(False)
    c.set_cast_shadow(False)
    return c


def foliage_scale(mesh_path, target_cm):
    h = 2.0 * u.load_asset(mesh_path).get_bounds().box_extent.z
    return max(0.05, target_cm / max(1.0, h))


def scatter_foliage():
    frng = random.Random(SEED + 4096)

    # Broadleaf trees get a thin trunk; conifers a thicker core (dense needle
    # canopy, but still passable at the outer fringe). Fractions are of the
    # target tree height in cm.
    TRUNK_BROAD = (0.30, 0.055)
    TRUNK_CONIFER = (0.42, 0.10)
    trunks = trunk_batch()

    def add_trunk(x, y, z, height_cm, spec):
        th, tr = spec
        th_cm = height_cm * th
        tr_cm = height_cm * tr
        trunks.add_instance(u.Transform(
            location=u.Vector(x, y, z + th_cm * 0.5),
            rotation=u.Rotator(),
            scale=u.Vector(tr_cm / 50.0, tr_cm / 50.0, th_cm / 100.0)), False)

    def place(kind, mesh_paths, target_cm, cell, prob, collision, trunk=None, jitter=0.35):
        batches = [(foliage_batch(kind, p, collision), foliage_scale(p, target_cm)) for p in mesh_paths]
        half = int(cell * 0.3)
        for gy in range(int(-CORE), int(CORE), cell):
            for gx in range(int(-CORE), int(CORE), cell):
                x = gx + cell // 2
                y = gy + cell // 2
                x += frng.uniform(-half, half)
                y += frng.uniform(-half, half)
                if in_hard(x, y) or in_basin(x, y) or (-151000 < x < -96000 and -71200 < y < -31500):
                    continue
                if frng.random() > prob:
                    continue
                b, s = frng.choice(batches)
                s *= 1.0 + frng.uniform(-jitter, jitter)
                gz = grass_z(x, y)
                b.add_instance(u.Transform(
                    location=u.Vector(x, y, gz),
                    rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
                    scale=u.Vector(s, s, s)), False)
                if trunk is not None:
                    add_trunk(x, y, gz, target_cm, trunk)

    # Rocky-meadow character: sparse grass, plentiful shrubs/bushes and rocks,
    # and a light dusting of flowers -- livelier than bare gravel but never as
    # dense as the Ravenstonefield meadow. Trees/conifers anchor the far fringe.
    place('Tree', FOLIAGE_TREES, 700.0, 6000, 0.20, False, trunk=TRUNK_BROAD)
    place('Conifer', FOLIAGE_CONIFERS, 650.0, 7000, 0.11, False, trunk=TRUNK_CONIFER)
    place('Shrub', FOLIAGE_SHRUBS, 170.0, 2600, 0.34, False)
    place('Fern', FOLIAGE_FERNS, 120.0, 2500, 0.36, False)
    place('Tropical', FOLIAGE_TROPICAL, 150.0, 3200, 0.20, False)
    place('TallGrass', FOLIAGE_TALL_GRASS, 120.0, 2200, 0.46, False)
    place('GrassTuft', FOLIAGE_GRASS, 80.0, 2000, 0.56, False)
    place('Flower', FOLIAGE_FLOWERS, 90.0, 3600, 0.09, False)
    place('Rock', FOLIAGE_ROCKS, 140.0, 3200, 0.24, True)
    place('MossRock', FOLIAGE_MOSS_ROCKS, 160.0, 3000, 0.18, True)

    # Entrance-park trees: real meshes at the shell scene's golden-angle anchors.
    park_kinds = FOLIAGE_TREES + FOLIAGE_CONIFERS[:1]
    park_batches = [foliage_batch('ParkTree%d' % i, p, False) for i, p in enumerate(park_kinds)]
    park_scales = [foliage_scale(p, 850.0) for p in park_kinds]
    for (px, py, h, variant) in shell_scene.landmarks.get('park_trees', ()):
        k = variant % len(park_kinds)
        park_batches[k].add_instance(u.Transform(
            location=u.Vector(px * 100.0, py * 100.0, 30.0),
            rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
            scale=u.Vector(park_scales[k], park_scales[k], park_scales[k])), False)
        add_trunk(px * 100.0, py * 100.0, 30.0, 850.0,
                  TRUNK_CONIFER if k >= len(FOLIAGE_TREES) else TRUNK_BROAD)


def scatter_outer_forest():
    """Larger trees just behind the perimeter fence and a denser forest ring
    further out on the horizon skirt. Visual only (NoCollision) — the fence is
    the airport boundary and the skirt surface beyond is non-solid."""
    frng = random.Random(SEED + 16384)

    def horizon_z(x, y):
        r = math.hypot(x, y)
        if r <= CORE:
            return grass_z(x, y)
        s = CORE / r
        inner = grass_z(x * s, y * s)
        t = (r - CORE) / (HORIZON_RADIUS - CORE)
        return inner + t * (-400.0 - inner)

    large_batches = [(foliage_batch('ForestLarge%d' % i, p, False),
                      foliage_scale(p, 1500.0)) for i, p in enumerate(FOLIAGE_LARGE_TREES)]
    tree_batches = [(foliage_batch('ForestTree%d' % i, p, False),
                     foliage_scale(p, 1100.0)) for i, p in enumerate(FOLIAGE_TREES)]
    conifer_batches = [(foliage_batch('ForestConifer%d' % i, p, False),
                        foliage_scale(p, 950.0)) for i, p in enumerate(FOLIAGE_CONIFERS)]
    all_batches = large_batches + tree_batches + conifer_batches

    def ring(r0, r1, count, seed):
        rng = random.Random(SEED + seed)
        for _ in range(count):
            r = r0 + (r1 - r0) * math.sqrt(rng.random())
            a = rng.uniform(0.0, math.tau)
            x, y = r * math.cos(a), r * math.sin(a)
            b, s = rng.choice(all_batches)
            s *= 1.0 + rng.uniform(-0.35, 0.35)
            b.add_instance(u.Transform(
                location=u.Vector(x, y, horizon_z(x, y)),
                rotation=u.Rotator(yaw=rng.uniform(0.0, 360.0)),
                scale=u.Vector(s, s, s)), False)

    # Band just behind the fence: large individual trees, moderately dense.
    ring(CORE + 8000.0, 380000.0, 1500, 11)
    # Forest some metres further out: denser, taller canopy.
    ring(380000.0, 650000.0, 4200, 17)


def scatter_park_flora():
    """Naturalistic park planting: rich grass tufts and flower drifts on the
    central lawn, plus a deliberate bed hugging the bronze terminal sculpture.
    Kept clear of the drop-off loop, promenade and sculpture plinth."""
    frng = random.Random(SEED + 8192)
    park = shell_scene.landmarks['park']
    cx, cy = park[0] * 100.0, park[1] * 100.0
    ent = shell_scene.landmarks['entrance']
    ex, ey = ent[0] * 100.0, ent[1] * 100.0
    sc = shell_scene.landmarks.get('sculpture', (park[0], park[1], 0.0))
    sx, sy = sc[0] * 100.0, sc[1] * 100.0

    flower_batches = [foliage_batch('ParkFlower%d' % i, p, False) for i, p in enumerate(FOLIAGE_FLOWERS)]
    flower_scales = [foliage_scale(p, 130.0) for p in FOLIAGE_FLOWERS]
    rich_batches = [foliage_batch('ParkRichGrass%d' % i, p, False) for i, p in enumerate(FOLIAGE_RICH_GRASS)]
    rich_scales = [foliage_scale(p, 95.0) for p in FOLIAGE_RICH_GRASS]

    def promenade_dist(x, y):
        dx, dy = ex - cx, ey - cy
        l2 = dx * dx + dy * dy
        t = 0.0 if l2 == 0 else max(0.0, min(1.0, ((x - cx) * dx + (y - cy) * dy) / l2))
        return math.hypot(x - (cx + t * dx), y - (cy + t * dy))

    def on_lawn(x, y):
        if (x - cx) ** 2 / 18500.0 ** 2 + (y - cy) ** 2 / 7800.0 ** 2 > 1.0:
            return False
        if promenade_dist(x, y) < 1500.0:
            return False
        if math.hypot(x - sx, y - sy) < 900.0:
            return False
        return True

    # Dense golden-angle grass tufts across the central lawn.
    for i in range(4000):
        a = i * GOLDEN_ANGLE
        r = 18500.0 * math.sqrt((i + 0.5) / 4000)
        x = cx + r * math.cos(a)
        y = cy + r * math.sin(a) * 0.42
        if not on_lawn(x, y) or frng.random() > 0.90:
            continue
        b, s = frng.choice(list(zip(rich_batches, rich_scales)))
        jitter = 0.75 + frng.random() * 0.6
        b.add_instance(u.Transform(location=u.Vector(x, y, 16.0),
                                   rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
                                   scale=u.Vector(s * jitter, s * jitter, s)), False)

    # Short mown grass tufts covering the whole lawn — real cut-grass 3D detail
    # under the dense grass texture, so the park reads as mown turf, not a slab.
    short_batches = [foliage_batch('ParkShortGrass%d' % i, p, False) for i, p in enumerate(FOLIAGE_GRASS)]
    short_scales = [foliage_scale(p, 42.0) for p in FOLIAGE_GRASS]
    for i in range(7000):
        a = i * GOLDEN_ANGLE
        r = 18500.0 * math.sqrt((i + 0.5) / 7000)
        x = cx + r * math.cos(a)
        y = cy + r * math.sin(a) * 0.42
        if not on_lawn(x, y):
            continue
        b, s = frng.choice(list(zip(short_batches, short_scales)))
        s *= 0.8 + frng.random() * 0.5
        b.add_instance(u.Transform(location=u.Vector(x, y, 6.0),
                                   rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
                                   scale=u.Vector(s, s, s)), False)

    # Flower drifts scattered more sparsely.
    for i in range(320):
        a = i * GOLDEN_ANGLE
        r = 15000.0 * math.sqrt((i + 0.5) / 320)
        x = cx + r * math.cos(a)
        y = cy + r * math.sin(a) * 0.42
        if not on_lawn(x, y) or frng.random() > 0.55:
            continue
        b, s = frng.choice(list(zip(flower_batches, flower_scales)))
        b.add_instance(u.Transform(location=u.Vector(x, y, 18.0),
                                   rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
                                   scale=u.Vector(s, s, s)), False)

    # A deliberate flower bed ringing the sculpture plinth.
    for k in range(30):
        a = k * math.tau / 30 + frng.uniform(-0.1, 0.1)
        r = (shell_scene.landmarks.get('sculpture_radius', 0)+1.)*100 + frng.uniform(0.0, 140.0)
        x, y = sx + r * math.cos(a), sy + r * math.sin(a)
        if promenade_dist(x, y) < 1500.0:
            continue
        b, s = frng.choice(list(zip(flower_batches, flower_scales)))
        b.add_instance(u.Transform(location=u.Vector(x, y, 18.0),
                                   rotation=u.Rotator(yaw=frng.uniform(0.0, 360.0)),
                                   scale=u.Vector(s, s, s)), False)


# --------------------------------------------------------------------------
# 1. Terrain: colliding core (grass + hard surfaces + wetland bowls)
# --------------------------------------------------------------------------
# Polygon interiors of these rectangles are disjoint. The column of heights
# is in cm; land, pavement and markings retain their order at the seams.
CONNECTORS = (-130000, -40000, 40000, 123750)
RUNWAY_Z = 8.0     # paved tops sit clear of the grass crest (grass_z max ~ -4)
BLAST_Z = 6.0
TAXI_Z = 10.0
APRON_Z = 14.0
PAD_Z = 16.0
MARK_Z = 3.0       # paint markings float this far above their slab top
PAVEMENT = [
    ('RunwayStrip', -RUNWAY_HALF, RUNWAY_HALF, -3300, 3300, asphalt, RUNWAY_Z),
    ('BlastWest', -168000, -RUNWAY_HALF, -3300, 3300, asphalt_dark, BLAST_Z),
    ('BlastEast', RUNWAY_HALF, 168000, -3300, 3300, asphalt_dark, BLAST_Z - 1.0),
    ('TaxiSpine', -155000, 155000, -11500, -6500, asphalt, TAXI_Z),
    ('Apron', -150000, -50000, -44000, -11500, asphalt, APRON_Z),
]
PAVEMENT.extend((f'TaxiConnector{i}', x-1250, x+1250, -6500, -3300,
                 asphalt, TAXI_Z) for i,x in enumerate(CONNECTORS))
PAVEMENT.extend((f'HangarPad{i}', x-5500, x+5500, -53000, -40000,
                 concrete, PAD_Z) for i,x in enumerate((70000,91000,112000,133000)))


def in_hard(x, y):
    return any(x0 <= x <= x1 and y0 <= y <= y1
               for _,x0,x1,y0,y1,_,_ in PAVEMENT)


def grass_z(x, y):
    z = 14 * math.sin(x * 1.1e-4 + 1.3) * math.sin(y * 9e-5 + 0.7) \
        + 7 * math.sin(x * 3.1e-4 + 4.1) * math.cos(y * 2.7e-4 + 2.2)
    for cx, cy, rx, ry in BASINS:
        t = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
        if t < 1:
            z -= 330 * (1 - t) ** 2
    return z - 25

TILE = 50000.0   # 500 m tiles, 10 m cells
for ti in range(8):
    for tj in range(8):
        x0 = -CORE + ti * TILE
        y0 = -CORE + tj * TILE
        verts = []
        tris = []
        for j in range(51):
            for i in range(51):
                verts.append((x0 + i * 1000, y0 + j * 1000, grass_z(x0 + i * 1000, y0 + j * 1000)))
        for j in range(50):
            for i in range(50):
                k = j * 51 + i
                tris.extend([(k, k + 1, k + 51), (k + 1, k + 52, k + 51)])
        actor('grass %d %d' % (ti, tj), mesh_core('Grass_%d_%d' % (ti, tj), verts, tris, grass))

def slab(name, x0, x1, y0, y1, mat, z=0.0, cell=1000.0, thickness=60.0):
    """Axis-aligned paved slab with real thickness: a top face at z, a bottom
    face sunk below the grass floor (so edges never expose a void), and four
    side walls. Reads as a solid build-up, not a floating decal."""
    nx = int(math.ceil((x1 - x0) / cell))
    ny = int(math.ceil((y1 - y0) / cell))
    zb = z - thickness
    verts = []
    tris = []
    top = []
    for j in range(ny + 1):
        for i in range(nx + 1):
            top.append(len(verts))
            verts.append((x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny, z))
    bot = []
    for j in range(ny + 1):
        for i in range(nx + 1):
            bot.append(len(verts))
            verts.append((x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny, zb))
    def idx(arr, i, j):
        return arr[j * (nx + 1) + i]
    for j in range(ny):
        for i in range(nx):
            a, b, c, d = idx(top, i, j), idx(top, i + 1, j), idx(top, i, j + 1), idx(top, i + 1, j + 1)
            tris.extend([(a, b, c), (b, d, c)])
    for j in range(ny):
        for i in range(nx):
            a, b, c, d = idx(bot, i, j), idx(bot, i + 1, j), idx(bot, i, j + 1), idx(bot, i + 1, j + 1)
            tris.extend([(a, c, b), (b, c, d)])
    def wall(p0, p1, p2, p3):
        k = len(verts)
        verts.extend([p0, p1, p2, p3])
        tris.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])
    wall((x1, y0, zb), (x1, y1, zb), (x1, y1, z), (x1, y0, z))
    wall((x0, y1, zb), (x0, y0, zb), (x0, y0, z), (x0, y1, z))
    wall((x0, y1, zb), (x1, y1, zb), (x1, y1, z), (x0, y1, z))
    wall((x1, y0, zb), (x0, y0, zb), (x0, y0, z), (x1, y0, z))
    return actor(name, mesh_core(name, verts, tris, mat))

for name,x0,x1,y0,y1,mat,z in PAVEMENT:
    slab(name,x0,x1,y0,y1,mat,z)

# Wetland water discs filling the bowls to the -230 shoreline.
for bi, (cx, cy, rx, ry) in enumerate(BASINS):
    actor('wetland %d' % bi,
          fan('WetlandDisc%d' % bi, -230.0, ellipse(rx * 0.5, ry * 0.5, 40), wetland, collision=False),
          p=(cx, cy, 0), collision=False)

# --------------------------------------------------------------------------
# 2. Runway markings + lights + perimeter fence
# --------------------------------------------------------------------------
batch('WhitePaint', white_paint, collision=False)
batch('YellowPaint', yellow_paint, collision=False)
batch('Steel', steel)
batch('Amber', amber_light, collision=False)
batch('Green', green_light, collision=False)
batch('Red', red_light, collision=False)
batch('Dark', dark_door)
batch('LaserLens', laser_lens, collision=False)
batch('Beam', beam_mat, collision=False)

# Centerline dashes every 30 m.
for x in range(-159000, 159000, 3000):
    inst('WhitePaint', (x, 0, RUNWAY_Z + MARK_Z), (450, 45, 2))
# Continuous edge lines.
for sign in (-1, 1):
    actor('edge line %d' % sign,
          strip('EdgeLine%d' % sign, -RUNWAY_HALF, RUNWAY_HALF, [(sign * 2900, RUNWAY_Z + MARK_Z), (sign * 2930, RUNWAY_Z + MARK_Z)], white_paint, collision=False, thickness=2.0),
          collision=False)
# Threshold bars at both ends.
for sgn in (-1, 1):
    for i in range(8):
        inst('WhitePaint', (sgn * (158500 - i * 500), 1300 if i % 2 else -1300, RUNWAY_Z + MARK_Z), (180, 2600, 2))
# Aiming-point bars 300 m inside each threshold.
for sgn in (-1, 1):
    for sy in (-1550, 1550):
        inst('WhitePaint', (sgn * 132250, sy, RUNWAY_Z + MARK_Z), (4500, 900, 2))
# Taxiway centerlines.
for x in range(-152000, 152000, 3000):
    inst('YellowPaint', (x, -9000, TAXI_Z + MARK_Z), (300, 30, 2))
for cx in (-130000, -40000, 40000, 123750):
    for dy in (-5500, -4500):
        inst('YellowPaint', (cx, dy, TAXI_Z + MARK_Z), (300, 30, 2))

# Touchdown zone: six bar pairs every 18.3 m inside each aiming point.
for sgn in (-1, 1):
    for k in range(1, 7):
        x = sgn * (132250 - k * 1830)
        for sy in (-1550, 1550):
            inst('WhitePaint', (x, sy, RUNWAY_Z + MARK_Z), (2250, 180, 2))
# Hold-short double lines where each taxi connector meets the runway.
for cx in CONNECTORS:
    for dy in (-3750, -3600):
        inst('YellowPaint', (cx, dy, TAXI_Z + MARK_Z), (2600, 20, 2))
# Taxiway edge lines along the spine.
for yedge in (-11460, -6540):
    actor('taxi edge %d' % yedge,
          strip('TaxiEdge%d' % yedge, -155000, 155000, [(yedge, TAXI_Z + MARK_Z), (yedge + 40, TAXI_Z + MARK_Z)], yellow_paint, collision=False, thickness=2.0),
          collision=False)

# Edge lights: amber posts along both edges, green/red at the thresholds.
for x in range(-162000, 162001, 6000):
    for sy in (-3100, 3100):
        inst('Steel', (x, sy, RUNWAY_Z), (14, 14, 70))
        inst('Amber', (x, sy, RUNWAY_Z + 77), (18, 18, 14))
for sgn, mat_kind in ((-1, 'Green'), (1, 'Red')):
    for sy in (-3100, 3100):
        inst('Steel', (sgn * 162000, sy, RUNWAY_Z), (14, 14, 70))
        inst(mat_kind, (sgn * 162000, sy, RUNWAY_Z + 77), (18, 18, 14))

# Perimeter safety fence at the core edge.
for y in (-195000, 195000):
    for x in range(-195000, 195001, 2500):
        inst('Steel', (x, y, 0), (12, 12, 260))
    inst('Steel', (0, y, 120), (390000, 10, 10))
    inst('Steel', (0, y, 240), (390000, 10, 10))
for x in (-195000, 195000):
    for y in range(-195000, 195001, 2500):
        inst('Steel', (x, y, 0), (12, 12, 260))
    inst('Steel', (x, 0, 120), (10, 390000, 10))
    inst('Steel', (x, 0, 240), (10, 390000, 10))

# --------------------------------------------------------------------------
# 3?4. One sideways shell: aperture hall, tower spine, gate spines and park
# --------------------------------------------------------------------------
shell_materials = {
    'ShellIvory': material('ShellIvory', (.78, .72, .61), rough=.62, noise_scale=1800, noise_amount=.035),
    'ShellPearl': material('ShellPearl', (.92, .85, .72), rough=.39),
    'ShellSand': material('ShellSand', (.57, .45, .31), rough=.65),
    'WarmStone': material('WarmStone', (.68, .62, .50), rough=.77),
    'Bronze': material('Bronze', (.19, .15, .10), metal=.65, rough=.32),
    'SculptureBronze': material('SculptureBronze', (.66, .44, .18), metal=.92, rough=.13),
    'Glazing': material('ApertureGlass', (.13, .30, .36), glass=True),
    'AircraftWhite': material('AircraftWhite', (.87, .87, .83), metal=.15, rough=.29),
    'AircraftGlass': material('AircraftGlass', (.025, .065, .085), metal=.4, rough=.15),
    'AircraftGold': material('AircraftGold', (.43, .24, .075), metal=.4, rough=.36),
    'ParkGrass': park_grass(),
    'TreeTrunk': material('ParkBark', (.20, .13, .075), rough=.95),
    'TreeLeaf0': material('ParkLeaf0', (.12, .25, .065), rough=.95),
    'TreeLeaf1': material('ParkLeaf1', (.22, .34, .10), rough=.95),
    'TreeLeaf2': material('ParkLeaf2', (.30, .37, .12), rough=.95),
    'Bench': material('ParkBench', (.32, .19, .09), rough=.75),
    'Wheel': material('AircraftTyre', (.018, .02, .021), rough=.88),
    'CarBody': material('ParkCar', (.32, .37, .38), metal=.3, rough=.3),
    'AmberSoft': material('WarmLight', (1, .60, .25), rough=.4, emissive=2),
    'Concrete': concrete, 'Asphalt': asphalt, 'YellowPaint': yellow_paint, 'Red': red_light,
}
shell_materials['ModelPatina'] = material('ModelPatina', (.085, .29, .26), metal=.78, rough=.24)
# UV0 of the shell carries pigment and nacre weights evaluated in the growth
# coordinates. The lining can be polished independently of the weathered whorls.
def shell_porcelain():
    mat = material('ShellPorcelain', CHALK, rough=MATERIAL_HINTS['ShellPorcelain'][1])
    uv = texcoord(mat)
    # Fine growth lamellae turn around the real shell axis. Filter the signal
    # by its pixel footprint at flight distance and fade it into polished nacre.
    mineral = custom(mat, """
        float3 q = P.xyz * 0.01 - Origin;
        float radialZ = q.x * DipSin + q.z * DipCos;
        float axial = q.x * DipCos - q.z * DipSin;
        float az = atan2(-q.y, -radialZ);
        float phase = Count * az + sin(Warp * axial + 3.0 * sin(az));
        float lines = sin(phase) * saturate(1.0 - fwidth(phase) / 3.14159);
        float grain = cos(phase*3.0 + Warp*axial) * saturate(1.0-fwidth(phase));
        float3 base = lerp(Light, Dark, Pigment.x);
        return lerp(base * (1.0 + Contrast*(0.75*lines+0.25*grain)), Pearl, Pigment.y);
        """, {'Light':color(mat,CHALK), 'Dark':color(mat,OCHRE),
              'Pearl':color(mat,NACRE), 'Pigment':uv, 'P':expr(mat,'WorldPosition'),
              'Origin':color(mat,(BODY_X,AXIS_Y,AXIS_Z)), 'DipSin':scalar(mat,math.sin(AXIS_DIP)),
              'DipCos':scalar(mat,math.cos(AXIS_DIP)), 'Count':scalar(mat,LAMELLAE_PER_TURN),
              'Warp':scalar(mat,LAMELLA_WARP_PER_METRE), 'Contrast':scalar(mat,LAMELLA_CONTRAST)})
    out(mineral,'BASE_COLOR')
    gloss = custom(mat, 'return lerp(Outside, Inside, Pigment.y).xxx;',
                   {'Outside':scalar(mat,MATERIAL_HINTS['ShellPorcelain'][1]),
                    'Inside':scalar(mat,MATERIAL_HINTS['ShellPearl'][1]), 'Pigment':uv})
    out(gloss,'ROUGHNESS')
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


def abalone_glass(backed=False):
    mat = material('AbaloneMirror' if backed else 'AbaloneGlass', GLASS_PLATINUM,
                   rough=(.16 if backed else .12), metal=(.85 if backed else .68))
    if not backed:
        mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('translucency_lighting_mode',
                                u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    facing = expr(mat, 'Fresnel', exponent=1.5, base_reflect_fraction=.05)
    # Bronze -> brass -> champagne -> rose-gold -> platinum: a five-stop warm
    # metallic nacre ramp. The per-pane Coating UV (face_tints) shifts phase.
    args = {'P': expr(mat, 'WorldPosition'), 'Angle': facing, 'Coating': texcoord(mat),
            'Scale': scalar(mat, GLASS_CLOUD_METRES),
            'Bronze': color(mat, GLASS_BRONZE), 'Brass': color(mat, GLASS_BRASS),
            'Champagne': color(mat, GLASS_CHAMPAGNE), 'RoseGold': color(mat, GLASS_ROSEGOLD),
            'Platinum': color(mat, GLASS_PLATINUM)}
    film = custom(mat, """
        float3 q=P.xyz*0.01/Scale;
        float3 w=q+0.58*sin(q.yzx*1.72+sin(q.zxy*1.17));
        float n=0.50*sin(w.x+0.7*w.y)+0.29*sin(2.07*w.y+w.z)
                +0.15*sin(4.13*w.z+w.x)+0.06*sin(8.27*w.x-w.y);
        float2 coat=Coating.xy;
        if(any(coat<0.0)||any(coat>1.0)) coat=float2(0.5+0.40*n,0.5);
        float phase=frac(coat.x+0.032*n+Angle*(0.14+0.13*coat.y))*5.0;
        float t=smoothstep(0.0,1.0,frac(phase));
        float3 hue=phase<1.0 ? lerp(Bronze,Brass,t) :
                   phase<2.0 ? lerp(Brass,Champagne,t) :
                   phase<3.0 ? lerp(Champagne,RoseGold,t) :
                   phase<4.0 ? lerp(RoseGold,Platinum,t) : lerp(Platinum,Bronze,t);
        return hue*(0.71+0.43*coat.y);
        """, args)
    out(film, 'BASE_COLOR')
    # A small transmitted colour keeps the interference visible on the shaded
    # park side; the sky and sun supply the specular shimmer.
    glow = expr(mat, 'Multiply')
    link(film, glow, 'A')
    link(scalar(mat, .14), glow, 'B')
    out(glow, 'EMISSIVE_COLOR')
    out(scalar(mat, .92), 'SPECULAR')
    # Large transparent surfaces stay see-through at grazing angles while the
    # Fresnel edge keeps a metallic glint.
    alpha = custom(mat, 'return (0.20 + 0.38*Angle).xxx;', {'Angle': facing})
    if not backed:
        out(alpha, 'OPACITY')
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


shell_materials['AbaloneGlass'] = abalone_glass()
shell_materials['AbaloneMirror'] = abalone_glass(backed=True)
shell_materials['ShellPorcelain'] = shell_porcelain()
shell_scene = build_scene()
for item in shell_scene.meshes:
    sm = mesh_core(item['name'], [tuple(v*100 for v in p) for p in item['vertices']],
                   item['triangles'], shell_materials[item['material']], item['collision'],
                   uvs=item.get('pigment_uvs'),
                   additional=[shell_materials[m] for m in item.get('material_slots', ())[1:]],
                   face_slots=item.get('face_slots'), face_tints=item.get('face_tints'))
    actor(item['name'], sm, collision=item['collision'], tags=item['tags'])
    replica = shell_scene.replica
    if item['name'] in replica['meshes']:
        scale_factor = replica['scale']
        mini = actor('Scale model ' + item['name'], sm,
                     p=tuple(v*100 for v in replica['offset']), scale=(scale_factor,)*3,
                     collision=False, tags=('MurexSculpture', 'Mini' + item['name']))
        for slot, key in enumerate(item.get('material_slots', (item['material'],))):
            mini.static_mesh_component.set_material(slot, shell_materials[
                'ModelPatina' if key in ('AbaloneGlass', 'AbaloneMirror', 'Glazing', 'AircraftGlass')
                else 'SculptureBronze'])
for item in shell_scene.instances:
    kind = 'Shell_' + item['kind']
    if kind not in BATCHES:
        shape = ('Sphere' if item['kind'].startswith('TreeLeaf')
                 else 'Cylinder' if item['kind'] == 'TreeTrunk' else 'Cube')
        batch(kind, shell_materials[item['kind']],
              collision=item['kind'] not in ('AmberSoft', 'YellowPaint', 'Red'), shape=shape)
    rotation = (u.MathLibrary.find_look_at_rotation(u.Vector(), u.Vector(*item['direction']))
                if 'direction' in item else u.Rotator(yaw=item['yaw']))
    inst(kind, tuple(v*100 for v in item['position']), tuple(v*100 for v in item['size']), rotation)

batch('ModelFittings', shell_materials['SculptureBronze'], collision=False)
for item in shell_scene.replica['fittings']:
    s = shell_scene.replica['scale']
    p = tuple(100*(off + s*v) for off, v in zip(shell_scene.replica['offset'], item['position']))
    rot = (u.MathLibrary.find_look_at_rotation(u.Vector(), u.Vector(*item['direction']))
           if 'direction' in item else u.Rotator(yaw=item['yaw']))
    inst('ModelFittings', p, tuple(s*100*v for v in item['size']), rot)

# The terminal name and gate labels are architectural signs, not HUD overlays.
def sign(label, text, position, size=200, yaw=-90):
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.TextRenderActor, u.Vector(*position), u.Rotator(yaw=yaw))
    a.set_actor_label('Murex '+label)
    a.tags = ['Murex', 'MurexSign']
    a.text_render.set_text(text)
    a.text_render.set_world_size(size)
    a.text_render.set_text_render_color(u.Color(225, 211, 178, 255))
    return a
landmarks = shell_scene.landmarks
ex,ey,ez = landmarks['entrance']
sign('aperture name', 'M U R E X', ((ex-8)*100,(ey-5)*100,(ez+6)*100), 170)
for gate in shell_scene.gates:
    gx,gy,_=gate['tip']
    sign('gate %d'%gate['id'], 'M%02d'%gate['id'], (gx*100-150,gy*100+20,310), 120, 90)

# Foliage goes in after the shell is placed, so its anchors and hard-surface
# exclusions are all known.
scatter_foliage()
scatter_park_flora()
scatter_outer_forest()

# --------------------------------------------------------------------------
# 5. Hangars, radar masts, laser towers, sound cannons, windsock
# --------------------------------------------------------------------------
for hx in (70000, 91000, 112000, 133000):
    inst('Steel', (hx, -43000, 1000), (9000, 60, 2000))                  # back wall
    for hy in (-46300, -39700):
        inst('Steel', (hx, hy, 1000), (60, 6500, 2000))                  # side walls
    inst('Steel', (hx, -46300, 1900), (9000, 60, 200))                   # front lintel
    inst('Dark', (hx, -46320, 900), (8000, 20, 1800))                    # door
    arch = [( -43000 + 3250 * math.cos(math.pi * f / 16), 2000 + 3250 * math.sin(math.pi * f / 16))
            for f in range(17)]
    actor('hangar roof %d' % hx, strip('HangarRoof%d' % hx, hx, hx + 9000, arch, steel))

# Drone hangars: small steel boxes with dark doors.
for dx, dy in ((30000, -9000), (-100000, -9000), (70000, 10000)):
    inst('Steel', (dx, dy, 300), (1500, 900, 600))
    inst('Dark', (dx, dy - 460, 200), (1200, 20, 400))

# Radar masts: four corner posts, X-bracing, platform, arm, dish, beacon.
batch('RadarWhite', radar_white, collision=False)
for mx, my in ((-150000, -160000), (150000, 175000), (0, 185000)):
    for sx in (-450, 450):
        for sy in (-450, 450):
            inst('Steel', (mx + sx, my + sy, 2100), (30, 30, 4200))
    for s in range(3):
        z = 700 + s * 1400
        inst('Steel', (mx, my, z), (900, 20, 20), u.Rotator(pitch=45))
        inst('Steel', (mx, my, z), (20, 900, 20), u.Rotator(roll=45))
    inst('Steel', (mx, my, 4200), (1500, 1500, 30))
    inst('Steel', (mx + 600, my, 4230), (1200, 30, 30))
    inst('RadarWhite', (mx + 1300, my, 4230), (30, 600, 600), u.Rotator(pitch=15))
    inst('Red', (mx, my, 4300), (40, 40, 40))

# Laser towers: posts with green emitter heads sweeping the flock lanes.
for lx, ly in ((-80000, 7000), (80000, 7000), (-80000, -7000), (80000, -7000)):
    inst('Steel', (lx, ly, 450), (40, 40, 900))
    inst('Steel', (lx, ly, 950), (70, 70, 140))
    inst('LaserLens', (lx + 40, ly, 960), (60, 60, 20))
    inst('Beam', (lx + 2300, ly, 960), (4500, 20, 20), u.Rotator(yaw=45))

# Sound cannons: cone emitters on posts, angled outward.
cone_rings = [(h, circle(130 - 85 * h / 260, 12)) for h in (0, 130, 260)]
cone_mesh = loft('SoundCannon', cone_rings, steel)
for sx_, sy_ in ((-40000, 7000), (40000, 7000), (-40000, -7000), (40000, -7000)):
    inst('Steel', (sx_, sy_, 350), (50, 50, 700))
    actor('sound cannon %d %d' % (sx_, sy_), cone_mesh, p=(sx_, sy_, 700), rot=u.Rotator(pitch=-15))

# Windsock near the runway head.
inst('Steel', (0, 13000, 500), (20, 20, 1000))
inst('Steel', (0, 13000, 1050), (320, 12, 12))
sock_rings = [(h, circle(90 - 60 * h / 500, 12)) for h in (0, 250, 500)]
actor('windsock', loft('Windsock', sock_rings, orange, caps=False), p=(320, 13000, 1050), rot=u.Rotator(pitch=-12))

# --------------------------------------------------------------------------
# 6. Horizon ring (5-10 km, no collision) — the 10 km visual world
# --------------------------------------------------------------------------
batch('Skyline', skyline, collision=False)
batch('Turbine', radar_white, collision=False)
batch('HorizonSteel', steel, collision=False)

actor('horizon ground ring', horizon_skirt(), collision=False)

# Distant city: deterministic clusters of skyscraper silhouettes.
for ci in range(20):
    ang = ci * math.tau / 20 + rng.uniform(-0.12, 0.12)
    rad = rng.uniform(520000, 820000)
    cx = rad * math.cos(ang)
    cy = rad * math.sin(ang)
    for _ in range(rng.randint(4, 8)):
        jx = rng.uniform(-40000, 40000)
        jy = rng.uniform(-40000, 40000)
        inst('Skyline', (cx + jx, cy + jy, 0),
             (rng.uniform(6000, 22000), rng.uniform(6000, 22000), rng.uniform(6000, 42000)))

# Wind turbines on the ring.
for ti in range(8):
    ang = ti * math.tau / 8 + 0.35
    rad = rng.uniform(380000, 620000)
    tx = rad * math.cos(ang)
    ty = rad * math.sin(ang)
    inst('Turbine', (tx, ty, 8000), (260, 260, 16000))
    inst('Turbine', (tx + 500, ty, 16400), (800, 300, 260))
    for blade in range(3):
        inst('Turbine', (tx + 500, ty, 16400), (11000, 90, 240), u.Rotator(yaw=blade * 120))

# Water towers.
for wx, wy in ((-420000, 300000), (560000, -260000)):
    for sx in (-900, 900):
        for sy in (-900, 900):
            inst('HorizonSteel', (wx + sx, wy + sy, 3500), (100, 100, 7000))
    tank = [(h, circle(2200, 20)) for h in (7000, 9600)]
    actor('water tower tank', loft('WaterTowerTank', tank, radar_white, caps=True, collision=False),
          p=(wx, wy, 0), collision=False)

# Low hills.
for hi in range(8):
    ang = hi * math.tau / 8 + rng.uniform(-0.2, 0.2)
    rad = rng.uniform(420000, 800000)
    hx = rad * math.cos(ang)
    hy = rad * math.sin(ang)
    dome = [(z, circle(38000 * (1 - z / 12000) + 8000, 20)) for z in (-400, 4000, 8000, 12000)]
    actor('hill %d' % hi, loft('Hill%d' % hi, dome, hill, caps=True, collision=False), p=(hx, hy, 0), collision=False)

# --------------------------------------------------------------------------
# 7. Atmosphere + cameras + save
# --------------------------------------------------------------------------
sun = u.EditorLevelLibrary.spawn_actor_from_class(u.DirectionalLight, u.Vector(0, 0, 80000), u.Rotator(pitch=-39, yaw=67))
sun.light_component.set_mobility(u.ComponentMobility.MOVABLE)
sun.light_component.set_intensity(85000)
sun.light_component.set_atmosphere_sun_light(True)
sky = u.EditorLevelLibrary.spawn_actor_from_class(u.SkyLight, u.Vector())
sky.light_component.set_mobility(u.ComponentMobility.MOVABLE)
sky.light_component.set_editor_property('real_time_capture', True)
sky.light_component.set_intensity(1.0)
u.EditorLevelLibrary.spawn_actor_from_class(u.SkyAtmosphere, u.Vector())
fog = u.EditorLevelLibrary.spawn_actor_from_class(u.ExponentialHeightFog, u.Vector())
fog.component.set_editor_property('fog_density', 0.0016)

def cm(point):
    return tuple(value*100 for value in point)


gx,gy,gz = shell_scene.gates[-1]['tip']
overview = (-1192,-430,46)
sx,sy,sz = landmarks['tower_deck']
fx,fy,fz = landmarks['gallery']
views = [(cm(p),cm(target)) for p,target in (
    ((-1090,-746,158), overview),
    ((ex+34,ey-151,ez+39), (ex+2,ey,ez+40)),
    ((-1030,-82,152), (-1170,-421,51)),
    ((-1180,-203,161), landmarks['gallery']),
    ((gx+71,gy+84,47), (gx-22,gy-55,23)),
    ((ex-8,ey-65,ez+4), (ex,ey,ez+25)),
    ((sx+9,sy+14,sz+8),(sx,sy,sz+2.25)),
    ((fx-18,fy-50,fz+9),(fx,fy,fz)),
)]
for i, (p, target) in enumerate(views):
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.CameraActor, u.Vector(*p),
                                                    u.MathLibrary.find_look_at_rotation(u.Vector(*p), u.Vector(*target)))
    a.tags = ['MurexView%d' % i]
    a.set_actor_label('Murex view %d' % i)
u.EditorLevelLibrary.set_level_viewport_camera_info(u.Vector(*views[0][0]),
                                                    u.MathLibrary.find_look_at_rotation(u.Vector(*views[0][0]), u.Vector(*views[0][1])))

assert u.EditorLoadingAndSavingUtils.save_map(world, ROOT + '/Maps/MUREX')
# Keep unreferenced legacy meshes available for rollback; the saved map owns
# only this recipe's actors. Never remove unrelated user-authored assets.
import json
report_path = HERE.parents[2] / '.setup' / 'murex-redesign' / 'generated-scene.json'
report_path.parent.mkdir(parents=True, exist_ok=True)
report_path.write_text(json.dumps(dict(seed=SEED, revision=REVISION,
    meshes=len(generated_meshes), shell_triangles=sum(len(m['triangles']) for m in shell_scene.meshes),
    gates=shell_scene.gates, landmarks=shell_scene.landmarks, views=views), indent=2), encoding='utf-8')
u.log(f'MUREX_MAP_READY revision={REVISION} seed={SEED} whorls=7 degrees=2436 varices=21 levels=7 gates=6')
u.log('MUREX_MAP_SAVED /Game/Murex/Maps/MUREX')
if not globals().get('B2F_GENERATION_BATCH'):
    u.SystemLibrary.execute_console_command(None, 'quit')