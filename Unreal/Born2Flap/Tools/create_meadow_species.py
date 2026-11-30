"""Procedural meadow species for Ravenstonefield, v1: wheat + nettle.

Builds SM_Wheat / SM_Nettle (tiny cross-quad static meshes, OBJ import) and
their procedural materials M_Wheat / M_Nettle in /Game/Ravenstonefield.

The C++ meadow builder (Born2FlapRavenMeadow.cpp BuildFieldDetails) instances
these via HISMs inside the Face-driven species colonies; create_tree_wind.py
adds their weed-style wind sway (WEEDS tier).

Materials carry the rain-wet response built in (darken + gloss via
MPC_Weather.Wetness), so the colonies read wet in rain without the surface
wrap. Idempotent: materials are rebuilt, meshes are re-imported in place.
"""
from pathlib import Path
import unreal as u

ROOT = Path(__file__).resolve().parent
DEST = '/Game/Ravenstonefield'
lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
MPC_PATH = '/Game/Weather/MPC_Weather'


def write_obj(name, verts, faces):
    lines = ['# B2F procedural meadow species', 'o ' + name]
    for x, y, z in verts:
        lines.append('v %.4f %.4f %.4f' % (x, y, z))
    for x, y, _ in verts:
        lines.append('vt %.4f %.4f' % (x * 0.02, y * 0.02))
    for f in faces:
        lines.append('f ' + ' '.join('%d/%d' % (i, i) for i in f))
    path = ROOT / '.build-tmp' / (name + '.obj')
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return path


def quad(a, b, c, d):
    return [(a, b, c), (a, c, d)]  # 1-based


def import_mesh(source, name):
    task = u.AssetImportTask()
    task.filename = str(source)
    task.destination_path = DEST + '/Meshes'
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    for p in task.imported_object_paths:
        asset = u.load_asset(p)
        if isinstance(asset, u.StaticMesh):
            asset.set_editor_property('allow_cpu_access', True)
            ela.save_loaded_asset(asset)
            return asset
    raise RuntimeError('No StaticMesh imported for ' + name)


def node(m, kind, **kw):
    n = lib.create_material_expression(m, getattr(u, 'MaterialExpression' + kind))
    for k, v in kw.items():
        n.set_editor_property(k, v)
    return n


def connect(a, b, pin, out=''):
    assert lib.connect_material_expressions(a, out, b, pin)


def output(n, prop, pin=''):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, 'MP_' + prop))


def custom(m, code, inputs, size=1):
    n = node(m, 'Custom', code=code,
             output_type=getattr(u.CustomMaterialOutputType, 'CMOT_FLOAT' + (str(size) if size > 1 else '1')))
    entries = []
    for name in inputs:
        e = u.CustomInput()
        e.set_editor_property('input_name', name)
        entries.append(e)
    n.set_editor_property('inputs', entries)
    for name, source in inputs.items():
        connect(source, n, name)
    return n


def build_material(name, lo, hi):
    path = DEST + '/Materials/' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else \
        tools.create_asset(name, DEST + '/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    m.set_editor_property('used_with_nanite', True)
    wet = node(m, 'CollectionParameter', collection=u.load_asset(MPC_PATH), parameter_name='Wetness')
    p = node(m, 'WorldPosition')
    code = ('float n = sin(P.x * 0.13) * sin(P.y * 0.19) * sin(P.z * 0.23);\n'
            'float3 c = lerp(float3(%s), float3(%s), smoothstep(-0.2, 0.2, n));\n'
            'return lerp(c, c * 0.64, W);' % (lo, hi))
    color = custom(m, code, {'P': p, 'W': wet}, 3)
    output(color, 'BASE_COLOR')
    rough = custom(m, 'return lerp(0.88, 0.52, W);', {'W': wet}, 1)
    output(rough, 'ROUGHNESS')
    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_MEADOW compile errors in %s: %s' % (path, ' | '.join(rc)))
    if not ela.save_loaded_asset(m):
        raise RuntimeError('Could not save ' + path + '; close the game before importing.')
    u.log('B2F_MEADOW material ' + path)


def build_wheat():
    # All cm, Z-up, base at origin. Crossed billboard quads give volume.
    v = []
    f = []

    def V(x, y, z):
        v.append((x, y, z))
        return len(v)

    # Stem (crossed)
    for ax in (0, 1):
        p1 = V(-0.8 if ax == 0 else 0.0, -0.8 if ax == 1 else 0.0, 0.0)
        p2 = V(0.8 if ax == 0 else 0.0, 0.8 if ax == 1 else 0.0, 0.0)
        p3 = V(0.8 if ax == 0 else 0.0, 0.8 if ax == 1 else 0.0, 70.0)
        p4 = V(-0.8 if ax == 0 else 0.0, -0.8 if ax == 1 else 0.0, 70.0)
        f += quad(p1, p2, p3, p4)
    # Two flag leaves, opposite sides
    for sx in (1, -1):
        p1 = V(0.8 * sx, 0.0, 30.0)
        p2 = V(7.0 * sx, 0.0, 45.0)
        p3 = V(6.2 * sx, 0.0, 45.8)
        p4 = V(0.8 * sx, 0.0, 31.0)
        f += quad(p1, p2, p3, p4)
    # Ear: three tapering segments on each axis (crossed)
    segs = [(70.0, 76.5, 2.6, 1.9), (76.5, 83.0, 1.9, 1.2), (83.0, 89.0, 1.2, 0.5)]
    for ax in (0, 1):
        for z0, z1, w0, w1 in segs:
            p1 = V(-w0 if ax == 0 else 0.0, -w0 if ax == 1 else 0.0, z0)
            p2 = V(w0 if ax == 0 else 0.0, w0 if ax == 1 else 0.0, z0)
            p3 = V(w1 if ax == 0 else 0.0, w1 if ax == 1 else 0.0, z1)
            p4 = V(-w1 if ax == 0 else 0.0, -w1 if ax == 1 else 0.0, z1)
            f += quad(p1, p2, p3, p4)
    return write_obj('SM_Wheat', v, f)


def build_nettle():
    # Serrated fan: stem + jagged leaf pairs, plus a top tuft.
    v = []
    f = []

    def V(x, y, z):
        v.append((x, y, z))
        return len(v)

    for ax in (0, 1):
        p1 = V(-1.0 if ax == 0 else 0.0, -1.0 if ax == 1 else 0.0, 0.0)
        p2 = V(1.0 if ax == 0 else 0.0, 1.0 if ax == 1 else 0.0, 0.0)
        p3 = V(1.0 if ax == 0 else 0.0, 1.0 if ax == 1 else 0.0, 58.0)
        p4 = V(-1.0 if ax == 0 else 0.0, -1.0 if ax == 1 else 0.0, 58.0)
        f += quad(p1, p2, p3, p4)
    for z, tilt in [(12.0, 0.55), (24.0, 0.45), (36.0, 0.32), (48.0, 0.18)]:
        for sx in (1, -1):
            p1 = V(1.0 * sx, 0.0, z)
            p2 = V(5.2 * sx, 0.0, z + 3.4 * tilt + 2.6)
            p3 = V(4.6 * sx, 0.0, z + 3.8 * tilt + 3.2)
            p4 = V(1.0 * sx, 0.0, z + 0.9)
            f += quad(p1, p2, p3, p4)
            p1 = V(5.2 * sx, 0.0, z + 3.4 * tilt + 2.6)
            p2 = V(8.6 * sx, 0.0, z + 6.8 * tilt + 6.0)
            p3 = V(7.9 * sx, 0.0, z + 7.2 * tilt + 6.4)
            p4 = V(4.6 * sx, 0.0, z + 3.8 * tilt + 3.2)
            f += quad(p1, p2, p3, p4)
    for sx in (1, -1):
        p1 = V(1.0 * sx, 0.0, 56.0)
        p2 = V(3.4 * sx, 0.0, 66.0)
        p3 = V(2.8 * sx, 0.0, 66.6)
        p4 = V(1.0 * sx, 0.0, 57.0)
        f += quad(p1, p2, p3, p4)
    return write_obj('SM_Nettle', v, f)


def main():
    build_material('M_Wheat', '.62,.52,.23', '.88,.77,.42')
    build_material('M_Nettle', '.09,.19,.06', '.17,.29,.09')
    import_mesh(build_wheat(), 'SM_Wheat')
    import_mesh(build_nettle(), 'SM_Nettle')
    u.log('B2F_MEADOW_SPECIES_READY')


main()
