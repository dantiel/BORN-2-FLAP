"""One-time import of the 13-model Atlantean modular kit (Greek/organic).

Retains Content/WorldAssets/Yunsha/<Name> in Git LFS. Map generation only
reads these portable imports; no network, numpy or Sketchfab token needed.
Run:  .setup/regen-yunsha-import-atlantean.ps1  (UnrealEditor-Cmd Python)
"""
from pathlib import Path
import os
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from create_nature_assets import import_file
from project_guard import require_project
require_project()

root = Path(__file__).resolve().parents[1] / 'Saved/YunshaSource'
lib = u.EditorAssetLibrary

# slug -> Content folder name (PascalCase, matching imported() lookup).
NAMES = {
    'greek_wall': 'GreekWall',
    'spiral_column': 'SpiralColumn',
    'forum_mosaic': 'ForumMosaic',
    'arch_temple': 'ArchTemple',
    'cornice': 'Cornice',
    'icarus': 'Icarus',
    'hermes': 'Hermes',
    'carved_door': 'CarvedDoor',
    'arch_lowpoly': 'ArchLowpoly',
    'stone_arch': 'StoneArch',
    'ornate_roof': 'OrnateRoof',
    'greek_altar': 'GreekAltar',
    # 12 pre-split modular columns (Tools/prepare_yunsha_atlantean.py)
    'column_ionic_1': 'ColumnIonic1', 'column_ionic_2': 'ColumnIonic2', 'column_ionic_3': 'ColumnIonic3',
    'column_corinthian_1': 'ColumnCorinthian1', 'column_corinthian_2': 'ColumnCorinthian2', 'column_corinthian_3': 'ColumnCorinthian3',
    'column_tuscan_1': 'ColumnTuscan1', 'column_tuscan_2': 'ColumnTuscan2', 'column_tuscan_3': 'ColumnTuscan3',
    'column_scamozzi_1': 'ColumnScamozzi1', 'column_scamozzi_2': 'ColumnScamozzi2', 'column_scamozzi_3': 'ColumnScamozzi3',
}

selected = os.environ.get('B2F_YUNSHA_IMPORT_ONLY', '')

for slug, name in NAMES.items():
    if selected and slug not in selected.split(','):
        continue
    folder = '/Game/WorldAssets/Yunsha/' + name
    source = root / (slug + '.glb')
    if not source.exists():
        u.log_warning('YUNSHA_ATLANTEAN_MISSING ' + slug)
        continue
    if not lib.does_directory_exist(folder) or slug in os.environ.get('B2F_YUNSHA_REIMPORT', '').split(','):
        import_file(source, folder)
    objects = [u.load_asset(p) for p in lib.list_assets(folder)]
    meshes = [o for o in objects if isinstance(o, u.StaticMesh)]
    assert meshes, (slug, 'no static mesh imported')
    for sm in meshes:
        sm.get_editor_property('body_setup').set_editor_property(
            'collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        sm.set_editor_property('allow_cpu_access', True)
        try:
            editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
            settings = editor.get_nanite_settings(sm)
            before = str(settings)
            settings.enabled = True
            settings.keep_percent_triangles = 1.0
            settings.trim_relative_error = 0.0
            settings.fallback_percent_triangles = 1.0
            settings.fallback_relative_error = 0.0
            if str(settings) != before:
                editor.set_nanite_settings(sm, settings, True)
        except Exception as e:
            u.log_warning('YUNSHA_ATLANTEAN_NANITE ' + slug + ' ' + str(e))
        lib.save_loaded_asset(sm)
    u.log('YUNSHA_ATLANTEAN_IMPORTED %s -> %s meshes=%d bounds=%s' % (
        slug, name, len(meshes), str(meshes[0].get_bounds())))

u.SystemLibrary.execute_console_command(None, 'quit')