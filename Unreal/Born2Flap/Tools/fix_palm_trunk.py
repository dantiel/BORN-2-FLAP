"""Fix the Yunsha OasisPalm trunk: slot 3 is lambert5SG (opaque trunk, 2013
verts) which the original import never rebuilt, so it renders as the grey glTF
default. Build M_PalmFrond3 (OPAQUE wood) from OasisPalm_prepared_texture_3 and
bind it to mesh slot 3. Idempotent.

Run headless via UnrealEditor-Cmd -ExecutePythonScript (see .setup).
"""
import sys
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from project_guard import require_project
require_project()

E = u.EditorAssetLibrary
M = u.MaterialEditingLibrary
A = u.AssetToolsHelpers.get_asset_tools()

MESH_PATH = '/Game/WorldAssets/Yunsha/OasisPalm/OasisPalm_prepared/StaticMeshes/OasisPalm_prepared'
MAT_DIR = '/Game/WorldAssets/Yunsha/OasisPalm/Materials'
TEX_PATH = '/Game/WorldAssets/Yunsha/OasisPalm/OasisPalm_prepared/Textures/OasisPalm_prepared_texture_3'
MAT_NAME = 'M_PalmFrond3'
MAT_PATH = MAT_DIR + '/' + MAT_NAME


def build_trunk_material():
    tex = u.load_asset(TEX_PATH)
    assert tex, 'trunk texture missing: ' + TEX_PATH
    mat = u.load_asset(MAT_PATH) if E.does_asset_exist(MAT_PATH) else A.create_asset(
        MAT_NAME, MAT_DIR, u.Material, u.MaterialFactoryNew())
    M.delete_all_material_expressions(mat)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_DEFAULT_LIT)
    sample = M.create_material_expression(mat, u.MaterialExpressionTextureSample)
    sample.texture = tex
    M.connect_material_property(sample, 'RGB', u.MaterialProperty.MP_BASE_COLOR)
    rough = M.create_material_expression(mat, u.MaterialExpressionConstant)
    rough.r = 0.85
    M.connect_material_property(rough, '', u.MaterialProperty.MP_ROUGHNESS)
    for prop in ('used_with_nanite', 'b_used_with_nanite', 'used_with_instanced_static_meshes'):
        try:
            mat.set_editor_property(prop, True)
        except Exception:
            pass
    rc = M.recompile_material(mat)
    if rc:
        u.log_warning('PALM_TRUNK compile errors: %s' % ' | '.join(rc))
    assert E.save_loaded_asset(mat), 'could not save ' + MAT_PATH
    u.log('PALM_TRUNK built ' + MAT_PATH)
    return mat


def main():
    mat = build_trunk_material()
    sm = u.load_asset(MESH_PATH)
    assert sm, 'palm mesh missing'
    slots = list(sm.static_materials)
    if len(slots) < 4:
        u.log_warning('PALM_TRUNK mesh has only %d slots, expected 4' % len(slots))
    old = slots[3].material_interface
    old_name = old.get_name() if old else 'NULL'
    sm.set_material(3, mat)
    E.save_loaded_asset(sm)
    u.log('PALM_TRUNK bound slot 3 (was %s) -> M_PalmFrond3' % old_name)


if __name__ == '__main__':
    main()
    u.SystemLibrary.execute_console_command(None, 'quit')
