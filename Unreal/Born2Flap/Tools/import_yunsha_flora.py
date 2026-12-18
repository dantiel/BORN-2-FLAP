"""One-time import of user-supplied Lunya lake flora (lotus + realistic reeds).

Sources are NOT in the Objaverse mirror (fetch_yunsha_sources.py), so they are
downloaded manually from Sketchfab / any CC0 host and dropped into
Saved/YunshaSource/Flora/. Run this commandlet once the GLBs are present:

    UnrealEditor-Cmd.exe ... -run=pythonscript -script="Tools/import_yunsha_flora.py"

It imports each GLB into Content/WorldAssets/Yunsha and rebuilds its materials
as masked two-sided foliage (the same path import_yunsha_assets.py uses for the
OasisPalm), then flags the meshes for ISM use + CPU access for the batch actors.

Expected files (any subset):
    LotusPlants.glb   - "Lotus flower plants 3d model free" (CC-BY, Sketchfab)
    LotusFlower02.glb - "Lotus Flower #02" (Standard license - check rights)
    LotusLeafCluster.glb - lotus leaf cluster (CC0 preferred)
    Cattails.glb      - realistic cattail/reed cluster (CC0 preferred)
    Reeds.glb         - Phragmites/sedge reed tuft (CC0 preferred)
    WaterLily.glb     - floating water-lily pad + bloom (Nymphaea, CC0)
    Pickerelweed.glb  - emergent purple-spike water plant (Pontederia, CC0)
    Arrowhead.glb     - emergent sagittate-leaf water plant (Sagittaria, CC0)
    Duckweed.glb      - floating surface mat (Lemna, CC0)
"""
from pathlib import Path
import os
import unreal as u
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from create_nature_assets import import_file
from project_guard import require_project
require_project()

lib = u.EditorAssetLibrary
edit = u.MaterialEditingLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
root = Path(__file__).resolve().parents[1] / 'Saved/YunshaSource/Flora'
src = root if root.exists() else Path(__file__).resolve().parents[1] / 'Saved/YunshaSource'


def foliage_material(folder, slot, textures, two_sided=True):
    """Masked two-sided foliage material wired to the imported base texture."""
    path = folder + '/Materials/M_Flora%d' % slot
    mat = u.load_asset(path) if lib.does_asset_exist(path) else tools.create_asset(
        'M_Flora%d' % slot, folder + '/Materials', u.Material, u.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property('blend_mode', u.BlendMode.BLEND_MASKED)
    mat.set_editor_property('two_sided', two_sided)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    mat.set_editor_property('opacity_mask_clip_value', .3)
    diffuse = textures.get('base', textures.get('diffuse'))
    if diffuse is not None:
        sample = edit.create_material_expression(mat, u.MaterialExpressionTextureSample)
        sample.texture = diffuse
        edit.connect_material_property(sample, 'RGB', u.MaterialProperty.MP_BASE_COLOR)
        edit.connect_material_property(sample, 'RGB', u.MaterialProperty.MP_SUBSURFACE_COLOR)
        edit.connect_material_property(sample, 'A', u.MaterialProperty.MP_OPACITY_MASK)
    else:
        col = edit.create_material_expression(mat, u.MaterialExpressionConstant3Vector)
        col.constant = u.LinearColor(.16, .42, .22, 1)
        edit.connect_material_property(col, '', u.MaterialProperty.MP_BASE_COLOR)
    rough = edit.create_material_expression(mat, u.MaterialExpressionConstant)
    rough.r = .8
    edit.connect_material_property(rough, '', u.MaterialProperty.MP_ROUGHNESS)
    for prop in ('used_with_nanite', 'b_used_with_nanite', 'used_with_instanced_static_meshes'):
        try:
            mat.set_editor_property(prop, True)
        except Exception:
            pass
    edit.recompile_material(mat)
    lib.save_loaded_asset(mat)
    return mat


def import_one(name, filename):
    folder = '/Game/WorldAssets/Yunsha/' + name
    source = src / filename
    if not source.exists():
        u.log_warning('YUNSHA_FLORA_SKIP ' + name + ' (missing ' + str(source) + ')')
        return None
    imported = [u.load_asset(p) for p in lib.list_assets(folder)] if lib.does_directory_exist(folder) else []
    meshes = [o for o in imported if isinstance(o, u.StaticMesh)]
    if not meshes:
        imported = import_file(source, folder)
        meshes = [o for o in imported if isinstance(o, u.StaticMesh)]
    if not meshes:
        meshes = [u.load_asset(p) for p in lib.list_assets(folder) if isinstance(u.load_asset(p), u.StaticMesh)]
    if not meshes:
        raise RuntimeError('No imported mesh for ' + name)
    sm = meshes[0]
    sm.get_editor_property('body_setup').set_editor_property('collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    sm.set_editor_property('allow_cpu_access', True)
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    nanite = editor.get_nanite_settings(sm)
    nanite.enabled = False  # foliage: thin authored leaves/plumes
    editor.set_nanite_settings(sm, nanite, True)
    # Collect imported textures per slot, then wire a foliage material.
    all_tex = [t for t in imported if isinstance(t, u.Texture2D)]
    by_name = {t.get_name().lower(): t for t in all_tex}
    for slot in range(len(sm.static_materials)):
        textures = {'base': all_tex[slot] if slot < len(all_tex) else None}
        # Prefer an explicit diffuse/albedo/base map when named predictably.
        for key in ('basecolor', 'albedo', 'diffuse', 'base_colour'):
            for name_, tex in by_name.items():
                if key in name_:
                    textures['base'] = tex
                    break
        mat = foliage_material(folder, slot, textures)
        sm.set_material(slot, mat)
    lib.save_loaded_asset(sm)
    u.log('YUNSHA_FLORA_IMPORTED ' + name + ' ' + sm.get_path_name() + ' ' + str(sm.get_bounds()))
    return sm


if __name__ == '__main__':
    for name_, file_ in [('LotusPlants', 'LotusPlants.glb'),
                         ('LotusFlower02', 'LotusFlower02.glb'),
                         ('LotusLeafCluster', 'LotusLeafCluster.glb'),
                         ('Cattails', 'Cattails.glb'),
                         ('Reeds', 'Reeds.glb'),
                         ('WaterLily', 'WaterLily.glb'),
                         ('Pickerelweed', 'Pickerelweed.glb'),
                         ('Arrowhead', 'Arrowhead.glb'),
                         ('Duckweed', 'Duckweed.glb')]:
        if os.environ.get('B2F_YUNSHA_FLORA_ONLY', '') and name_ not in os.environ['B2F_YUNSHA_FLORA_ONLY'].split(','):
            continue
        import_one(name_, file_)
    u.SystemLibrary.execute_console_command(None, 'quit')