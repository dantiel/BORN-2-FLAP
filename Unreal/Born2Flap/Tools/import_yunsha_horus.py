"""One-time import of the two Horus statuettes for the Lunya scholar's gardens.

Sources ship in Saved/YunshaSource (HorusFalcon_prepared.glb from the Polycam
scan; HorusStatuette_src/source/Horus FBX.fbx, a game-ready static FBX).  Both
are display statuary: complex-as-simple collision, CPU access on, Nanite off
so the thin authored detail keeps its silhouette.

Run (editor closed, headless):
    UnrealEditor-Cmd Born2Flap.uproject -ExecutePythonScript=".../import_yunsha_horus.py" -unattended -nop4 -nosplash -nullrhi -stdout
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_PROJECT = Path(__file__).resolve().parents[1]
_ROOT = _PROJECT / 'Saved/YunshaSource'


def _import_glb(name, src, folder):
    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = folder
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])


def _import_fbx(name, src, folder):
    options = u.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.import_mesh = True
    options.import_as_skeletal = False
    options.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
    options.original_import_type = u.FBXImportType.FBXIT_STATIC_MESH
    options.import_animations = False

    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = folder
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    task.factory = u.FbxFactory()
    TOOLS.import_asset_tasks([task])


def _finalise(name, folder):
    objects = [u.load_asset(p) for p in LIB.list_assets(folder)]
    meshes = [o for o in objects if isinstance(o, u.StaticMesh)]
    assert len(meshes) == 1, (name, len(meshes))
    sm = meshes[0]
    sm.get_editor_property('body_setup').set_editor_property(
        'collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    sm.set_editor_property('allow_cpu_access', True)
    # Display statuary: keep conventional rendering (no Nanite area inflation).
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    settings = editor.get_nanite_settings(sm)
    settings.enabled = False
    editor.set_nanite_settings(sm, settings, True)
    LIB.save_loaded_asset(sm)
    u.log('HORUS_IMPORTED %s %s %s' % (name, sm.get_path_name(), sm.get_bounds()))
    return sm


def _fix_materials(name, sm, folder):
    """Replace any broken material slot (e.g. an FBX whose texture path did not
    resolve, leaving a dangling `material0` reference) with a valid lit stone."""
    edit = u.MaterialEditingLibrary
    tools = u.AssetToolsHelpers.get_asset_tools()
    for slot in range(len(sm.static_materials)):
        mat = sm.static_materials[slot].material_interface
        if mat is not None and LIB.does_asset_exist(mat.get_path_name()):
            continue
        path = folder + '/Materials/M_%sStone%d' % (name, slot)
        fix = u.load_asset(path) if LIB.does_asset_exist(path) else tools.create_asset(
            'M_%sStone%d' % (name, slot), folder + '/Materials', u.Material, u.MaterialFactoryNew())
        edit.delete_all_material_expressions(fix)
        fix.set_editor_property('two_sided', True)
        base = edit.create_material_expression(fix, u.MaterialExpressionConstant3Vector)
        base.set_editor_property('constant', u.LinearColor(.11, .11, .13, 1.0))
        edit.connect_material_property(base, '', u.MaterialProperty.MP_BASE_COLOR)
        rough = edit.create_material_expression(fix, u.MaterialExpressionConstant)
        rough.r = .55
        edit.connect_material_property(rough, '', u.MaterialProperty.MP_ROUGHNESS)
        edit.recompile_material(fix)
        LIB.save_loaded_asset(fix)
        sm.set_material(slot, fix)
        u.log('HORUS_MAT_FIXED %s slot %d -> %s' % (name, slot, fix.get_name()))
    LIB.save_loaded_asset(sm)


def run():
    entries = [
        ('HorusFalcon', 'HorusFalcon_prepared.glb', 'glb'),
        ('HorusStatuette', 'HorusStatuette_src/source/Horus FBX.fbx', 'fbx'),
    ]
    for name, rel, kind in entries:
        folder = '/Game/WorldAssets/Yunsha/' + name
        src = _ROOT / rel
        assert src.exists(), 'Missing source ' + str(src)
        if not LIB.does_directory_exist(folder) or name in __import__('os').environ.get('B2F_YUNSHA_REIMPORT', '').split(','):
            if kind == 'glb':
                _import_glb(name, src, folder)
            else:
                _import_fbx(name, src, folder)
        sm = _finalise(name, folder)
        _fix_materials(name, sm, folder)
    u.SystemLibrary.execute_console_command(None, 'quit')


run()