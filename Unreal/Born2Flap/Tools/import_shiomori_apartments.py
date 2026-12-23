"""One-time import of the modular apartment block for Shiomori Bay.

Imports the scene-dressing-stripped FBX (Saved/ShiomoriSource/apartment_block.fbx,
produced by fbx_strip_apartment.py) as ONE combined static mesh, scales it from
metres to centimetres (the FBX ships UnitScaleFactor=1.0 but metre geometry, so
import_uniform_scale=100), then maps the 57 material slots onto a small palette
of flat PBR materials (white plaster / grey concrete / dark glass / wood / metal
/ roof) keyed by slot name.

Run (editor closed, headless):
    UnrealEditor-Cmd Born2Flap.uproject -ExecutePythonScript=".../import_shiomori_apartments.py" -unattended -nop4 -nosplash -nullrhi -stdout

Result: /Game/Shiomori/Meshes/SM_ApartmentBlock + /Game/Shiomori/Apartment/M_*
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_PROJECT = Path(__file__).resolve().parents[1]
_SRC = _PROJECT / 'Saved' / 'ShiomoriSource' / 'apartment_block.fbx'
_MESH_PATH = '/Game/Shiomori/Meshes/SM_ApartmentBlock'
_MAT_DIR = '/Game/Shiomori/Apartment'


def _import_mesh():
    assert _SRC.exists(), 'Missing stripped FBX: ' + str(_SRC)
    LIB.make_directory('/Game/Shiomori/Meshes')

    options = u.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.import_mesh = True
    options.import_as_skeletal = False
    options.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
    options.original_import_type = u.FBXImportType.FBXIT_STATIC_MESH
    options.import_animations = False
    # The FBX geometry is metre-scaled but carries UnitScaleFactor=1.0 (cm), so
    # Unreal would import a dollhouse. Multiply by 100 -> metres -> centimetres.
    try:
        options.set_editor_property('import_uniform_scale', 100.0)
    except Exception as e:
        u.log_warning('APARTMENT: import_uniform_scale unavailable: %s' % e)
    try:
        options.static_mesh_import_data.set_editor_property('combine_meshes', True)
    except Exception as e:
        u.log_warning('APARTMENT: combine_meshes unavailable: %s' % e)

    task = u.AssetImportTask()
    task.filename = str(_SRC)
    task.destination_path = '/Game/Shiomori/Meshes'
    task.destination_name = 'SM_ApartmentBlock'
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    task.factory = u.FbxFactory()
    TOOLS.import_asset_tasks([task])

    sm = u.load_asset(_MESH_PATH)
    assert isinstance(sm, u.StaticMesh), 'Apartment import produced no StaticMesh'
    return sm


def _finalise(sm):
    sm.get_editor_property('body_setup').set_editor_property(
        'collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    sm.set_editor_property('allow_cpu_access', True)
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    try:
        settings = editor.get_nanite_settings(sm)
        settings.enabled = False
        editor.set_nanite_settings(sm, settings, True)
    except Exception:
        pass
    LIB.save_loaded_asset(sm)


def _flat_material(name, color, rough=0.55, metal=0.0):
    path = _MAT_DIR + '/' + name
    if LIB.does_asset_exist(path):
        return u.load_asset(path)
    LIB.make_directory(_MAT_DIR)
    m = TOOLS.create_asset(name, _MAT_DIR, u.Material, u.MaterialFactoryNew())
    edit = u.MaterialEditingLibrary
    edit.delete_all_material_expressions(m)
    base = edit.create_material_expression(m, u.MaterialExpressionConstant3Vector)
    base.set_editor_property('constant', u.LinearColor(color[0], color[1], color[2], 1.0))
    edit.connect_material_property(base, '', u.MaterialProperty.MP_BASE_COLOR)
    roughnode = edit.create_material_expression(m, u.MaterialExpressionConstant)
    roughnode.r = rough
    edit.connect_material_property(roughnode, '', u.MaterialProperty.MP_ROUGHNESS)
    if metal > 0.0:
        metnode = edit.create_material_expression(m, u.MaterialExpressionConstant)
        metnode.r = metal
        edit.connect_material_property(metnode, '', u.MaterialProperty.MP_METALLIC)
    edit.recompile_material(m)
    LIB.save_loaded_asset(m)
    return m


# (slot keyword -> material) — first match wins, checked case-insensitively.
_PALETTE = [
    ('glass',  'M_AptGlass',    (0.05, 0.08, 0.10), 0.10, 0.1),
    ('curtin', 'M_AptGlass',    (0.05, 0.08, 0.10), 0.10, 0.1),
    ('wood',   'M_AptWood',     (0.35, 0.22, 0.12), 0.60, 0.0),
    ('steel',  'M_AptMetal',    (0.16, 0.17, 0.19), 0.40, 0.7),
    ('glossy', 'M_AptMetal',    (0.12, 0.12, 0.14), 0.30, 0.7),
    ('black_', 'M_AptMetal',    (0.12, 0.12, 0.14), 0.40, 0.7),
    ('string', 'M_AptMetal',    (0.16, 0.17, 0.19), 0.40, 0.7),
    ('roof',   'M_AptRoof',     (0.18, 0.17, 0.16), 0.70, 0.0),
    ('plaster','M_AptWall',     (0.82, 0.80, 0.77), 0.55, 0.0),
    ('pvc',    'M_AptWall',     (0.82, 0.80, 0.77), 0.45, 0.0),
    ('plastic','M_AptWall',     (0.80, 0.79, 0.76), 0.50, 0.0),
    ('venetian','M_AptWall',    (0.80, 0.79, 0.76), 0.50, 0.0),
    ('concrete','M_AptConcrete',(0.32, 0.32, 0.33), 0.85, 0.0),
    ('paving', 'M_AptConcrete', (0.32, 0.32, 0.33), 0.85, 0.0),
    ('cobble', 'M_AptConcrete', (0.30, 0.30, 0.31), 0.85, 0.0),
    ('floor',  'M_AptConcrete', (0.36, 0.35, 0.34), 0.70, 0.0),
    ('tiles',  'M_AptConcrete', (0.40, 0.40, 0.41), 0.45, 0.0),
    ('schody', 'M_AptConcrete', (0.32, 0.32, 0.33), 0.80, 0.0),
]


def _materials():
    cache = {}
    for key, name, color, rough, metal in _PALETTE:
        if name not in cache:
            cache[name] = _flat_material(name, color, rough, metal)
    cache.setdefault('M_AptWall', _flat_material('M_AptWall', (0.82, 0.80, 0.77), 0.55, 0.0))
    return cache


def _slot_material(slot_name, cache):
    s = slot_name.lower()
    for key, name, _c, _r, _m in _PALETTE:
        if key in s:
            return cache[name]
    return cache['M_AptWall']


def _remap_materials(sm, cache):
    for i in range(len(sm.static_materials)):
        slot = sm.static_materials[i]
        name = str(slot.material_slot_name)
        sm.set_material(i, _slot_material(name, cache))
        u.log('APARTMENT_SLOT %d %s -> %s' % (i, name, _slot_material(name, cache).get_name()))
    LIB.save_loaded_asset(sm)


def run():
    sm = _import_mesh()
    _finalise(sm)
    cache = _materials()
    _remap_materials(sm, cache)
    b = sm.get_bounds()
    u.log('APARTMENT_READY bounds_origin=%s box_extent=%s' % (b.origin, b.box_extent))
    u.SystemLibrary.execute_console_command(None, 'quit')


run()
