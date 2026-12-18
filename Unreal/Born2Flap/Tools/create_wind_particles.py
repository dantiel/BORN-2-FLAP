"""Build individual wind-borne particles under /Game/Nature/Wind.

Run via UnrealEditor-Cmd -ExecutePythonScript (see
.setup/regen-wind-particles.ps1) BEFORE the game runs. These are level-agnostic
meshes shared by every world; the runtime (Born2FlapWindLeaves) loads them by
path and falls back to the old /Game/Nature/SM_Leaf* meshes if absent.

Each mesh is a SINGLE individual element — one leaf, one maple samara, one
linden bract, one cherry petal — not a clump or billboard, so the wind reads
as a loose flurry of separate objects instead of a repeated cluster.
"""
import math
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from project_guard import require_project
require_project()

A = u.AssetToolsHelpers.get_asset_tools()
E = u.EditorAssetLibrary
M = u.MaterialEditingLibrary
ROOT = '/Game/Nature/Wind'
E.make_directory(ROOT)


# --- material --------------------------------------------------------------
def expr(mat, kind, **props):
    n = M.create_material_expression(mat, getattr(u, 'MaterialExpression' + kind))
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n


def out(n, prop, output=''):
    M.connect_material_property(n, output, getattr(u.MaterialProperty, 'MP_' + prop))


def material(name, tint, rough=0.85):
    path = ROOT + '/M_' + name
    mat = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('M_' + name, ROOT, u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    c = expr(mat, 'Constant3Vector', constant=u.LinearColor(*tint, 1.0))
    out(c, 'BASE_COLOR')
    out(expr(mat, 'Constant', r=rough), 'ROUGHNESS')
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_nanite', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    M.recompile_material(mat)
    assert E.save_loaded_asset(mat)
    return mat


# --- mesh ------------------------------------------------------------------
def flat_mesh(name, outline, mat):
    """Single flat element fanned from its centroid. `outline` is a list of
    (x, y) cm pairs lying in the XY plane; +Z is the leaf normal (double-sided
    material renders both faces)."""
    path = ROOT + '/SM_' + name
    sm = u.load_asset(path) if E.does_asset_exist(path) \
        else A.create_asset('SM_' + name, ROOT, u.StaticMesh, None)
    n = len(outline)
    cx = sum(p[0] for p in outline) / n
    cy = sum(p[1] for p in outline) / n
    verts = [(cx, cy, 0.0)] + [(x, y, 0.0) for x, y in outline]
    tris = [(0, 1 + i, 1 + (i + 1) % n) for i in range(n)]
    md = sm.create_static_mesh_description()
    md.reserve_new_vertices(len(verts))
    md.reserve_new_vertex_instances(len(verts))
    md.reserve_new_polygons(len(tris))
    pg = md.create_polygon_group()
    md.set_polygon_group_material_slot_name(pg, 'Surface')
    sm.set_editor_property('static_materials',
                           [u.StaticMaterial(material_interface=mat, material_slot_name='Surface')])
    ids = []
    for (x, y, z) in verts:
        v = md.create_vertex()
        md.set_vertex_position(v, u.Vector(x, y, z))
        i = md.create_vertex_instance(v)
        md.set_vertex_instance_uv(i, u.Vector2D(x / 40.0 + 0.5, y / 40.0 + 0.5), 0)
        ids.append(i)
    for a, b, c in tris:
        md.create_triangle(pg, [ids[a], ids[c], ids[b]])   # flip winding -> +Z normal
    try:
        sm.set_editor_property('allow_cpu_access', True)
    except Exception:
        pass
    sm.build_from_static_mesh_descriptions([md], False, False)
    sm.set_material(0, mat)
    assert E.save_loaded_asset(sm)
    u.log('B2F_WINDPARTICLE ' + path)
    return sm


# --- outlines --------------------------------------------------------------
def ellipse_outline(rx, ry, n=32):
    return [(rx * math.cos(i * 2.0 * math.pi / n), ry * math.sin(i * 2.0 * math.pi / n))
            for i in range(n)]


def heart_outline(n=40, length=14.0, width=10.0):
    """Heart-shaped leaf: pointed tip at -Y, cleft notch at +Y (CCW)."""
    pts = []
    for i in range(n):
        t = 2.0 * math.pi * i / n
        x = 16.0 * math.sin(t) ** 3
        y = 13.0 * math.cos(t) - 5.0 * math.cos(2 * t) - 2.0 * math.cos(3 * t) - math.cos(4 * t)
        pts.append((x, y))
    pts = pts[::-1]
    ymin = min(p[1] for p in pts)
    yspan = max(p[1] for p in pts) - ymin
    return [(x * width / 32.0, (y - ymin) * length / yspan - length / 2.0) for (x, y) in pts]


def samara_outline():
    """Maple samara (helicopter seed): round seed + a long flat wing along +X."""
    return [
        (0.0, 1.4), (-0.9, 0.7), (-0.9, -0.7), (0.0, -1.4),   # seed
        (0.9, -0.5),                                           # seed->wing neck
        (7.2, -0.7), (8.0, 0.0), (7.2, 0.7),                   # wing tip
        (0.9, 0.5),                                            # back to seed
    ]


def linden_outline():
    """Linden (tilia) bract: a long narrow bract leaf with a tiny seed at one end."""
    return [
        (0.9, 1.0), (-1.0, 0.9), (-4.6, 0.9), (-5.4, 0.4),     # bract upper edge
        (-4.6, -0.9), (-1.0, -0.9), (0.9, -0.9),               # bract lower edge
        (1.4, -0.3), (1.4, 0.3),                               # seed
    ]


def petal_outline(n=22, length=4.0, width=3.2):
    """Sakura petal: rounded teardrop with a small notch at the tip (+Y)."""
    pts = []
    for i in range(n + 1):
        t = i / n
        ang = -math.pi / 2.0 + math.pi * t
        x = (width / 2.0) * math.sin(ang)
        y = length * math.cos(ang)          # 1 at bottom(-), -1 at tip(+)
        pts.append((x, -y - length * 0.35))
    # notch at the tip: pull the tip point inward
    tip = pts[0]
    pts[0] = (0.0, tip[1] - length * 0.45)
    return pts


# --- build ----------------------------------------------------------------
def main():
    # Names are unprefixed — the helpers add the SM_/M_ prefix themselves.
    green = material('WindLeafGreen', (0.36, 0.58, 0.27))
    gold = material('WindLeafGold', (0.76, 0.50, 0.20))
    samara_mat = material('WindSamara', (0.58, 0.47, 0.30))
    linden_mat = material('WindLinden', (0.72, 0.73, 0.44))
    petal_mat = material('WindPetal', (0.96, 0.76, 0.82))

    flat_mesh('WindLeaf0', ellipse_outline(5.5, 9.0), green)
    flat_mesh('WindLeaf1', heart_outline(), gold)
    flat_mesh('WindSamara', samara_outline(), samara_mat)
    flat_mesh('WindLinden', linden_outline(), linden_mat)
    flat_mesh('WindPetal', petal_outline(), petal_mat)

    # Excise any earlier double-prefixed assets from a prior buggy run.
    for junk in ('SM_SM_WindLeaf0', 'SM_SM_WindLeaf1', 'SM_SM_WindSamara',
                 'SM_SM_WindLinden', 'SM_SM_WindPetal', 'M_M_WindLeafGreen',
                 'M_M_WindLeafGold', 'M_M_WindSamara', 'M_M_WindLinden',
                 'M_M_WindPetal'):
        p = ROOT + '/' + junk
        if E.does_asset_exist(p):
            E.delete_asset(p)
    u.log('B2F_WINDPARTICLE_BUILT 5 meshes under /Game/Nature/Wind')


if __name__ == '__main__':
    main()