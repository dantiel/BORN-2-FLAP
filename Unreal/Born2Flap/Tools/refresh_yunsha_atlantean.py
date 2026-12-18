"""Rebuild only the inhabited escarpment and its Atlantean architecture."""
import ast, math, re, sys, shutil, json, os
from datetime import datetime
from pathlib import Path
import unreal as u
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from project_guard import require_project
require_project()
project=HERE.parent
backup=project/'Saved/AtlanteanBackups'/datetime.now().strftime('%Y%m%d-%H%M%S')
backup.mkdir(parents=True,exist_ok=True)
# Keep source and generated assets together so a source revert cannot silently
# invalidate the next map regeneration.
(backup/'Tools').mkdir(exist_ok=True)
for filename in ('yunsha_escarpment.py','yunsha_atlantean.py','capture_yunsha_atlantean.py'):
    shutil.copy2(HERE/filename,backup/'Tools'/filename)
shutil.copy2(project/'Content/Yunsha/Maps/YUNSHA.umap',backup/'YUNSHA.umap')
for folder in ('Meshes','Materials'):
    shutil.copytree(project/'Content/Yunsha'/folder,backup/folder)
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
A=u.AssetToolsHelpers.get_asset_tools(); E=u.EditorAssetLibrary; M=u.MaterialEditingLibrary
ROOT='/Game/Yunsha'; generated_meshes=set()
source=ast.parse((HERE/'create_yunsha_map.py').read_text(encoding='utf-8'))
helpers={'expr','link','out','scalar','color','custom','material_usage_flags','material','mesh','actor','imported','place_asset'}
exec(compile(ast.Module(body=[n for n in source.body if isinstance(n,ast.FunctionDef) and n.name in helpers],type_ignores=[]),str(HERE/'create_yunsha_map.py'),'exec'))
from yunsha_escarpment import build,front,caves
from yunsha_atlantean import build as dress
# Retain consolidated multipart scenes as one reusable asset each.
from create_nature_assets import import_file
assembled={'spiral_column':'SpiralColumn','forum_mosaic':'ForumMosaic','cornice':'Cornice','hermes':'Hermes','carved_door':'CarvedDoor','stone_arch':'StoneArch'}
for slug,name in assembled.items():
    folder='/Game/WorldAssets/Yunsha/AtlanteanAssembled/'+name
    if not E.does_directory_exist(folder) or name in os.environ.get('B2F_ATLANTEAN_REIMPORT','').split(','):
        import_file(project/'Saved/YunshaSource'/(slug+'_assembled.glb'),folder)
    for path in E.list_assets(folder):
        sm=u.load_asset(path)
        if isinstance(sm,u.StaticMesh):
            body=sm.get_editor_property('body_setup');changed=False
            if body.get_editor_property('collision_trace_flag')!=u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE:
                body.set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE);changed=True
            editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
            settings=editor.get_nanite_settings(sm)
            if not settings.enabled:
                settings.enabled=True;editor.set_nanite_settings(sm,settings,True);changed=True
            if changed:assert E.save_loaded_asset(sm)
# Preflight before removing any actors.
for name in ('SpiralColumn','Icarus','ForumMosaic','Cornice','ArchTemple','Hermes','CarvedDoor','StoneArch','GreekAltar','ColumnTuscan1','ColumnIonic1'):
    sm=imported(name);u.log('ATLANTEAN_ASSET '+name+' '+str(sm.get_bounds()))
assert (project/'Saved/YunshaSource/icarus_relief_geometry.json.gz').is_file(), 'Run prepare_yunsha_reliefs.py first'
caves()  # Validate the packing before changing the loaded map.
removed=0
for a in u.EditorLevelLibrary.get_all_level_actors():
    if set(map(str,a.tags)) & {'YunshaEscarpment','YunshaAtlantean','YunshaMural'}:
        u.EditorLevelLibrary.destroy_actor(a);removed+=1
rock=u.load_asset(ROOT+'/Materials/M_AeolianOchre')
# Existing talus belongs to the same sandstone formation, not grey-blue granite.
for a in u.EditorLevelLibrary.get_all_level_actors():
    if 'Escarpment fallen rock' in a.get_actor_label() and isinstance(a,u.StaticMeshActor):
        for slot in range(a.static_mesh_component.get_num_materials()):
            a.static_mesh_component.set_material(slot,rock)
def shifted(label,sm,**kw): return actor(label,sm,(-80000,0,0),**kw)
living,temples,forum=build(mesh,shifted,rock,None,dress=False)
dress(imported,place_asset,actor,material,mesh,u.Born2FlapYunsha.ground_height,front,living,temples,forum,expr,link,out,scalar,color)
assert u.EditorLoadingAndSavingUtils.save_dirty_packages(True,True)
assert u.EditorLoadingAndSavingUtils.save_current_level()
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
actors=[a for a in u.EditorLevelLibrary.get_all_level_actors() if 'YunshaAtlantean' in map(str,a.tags)]
report=dict(removed=removed,architecture=len(actors),homes=len(living),temples=len(temples),forum=forum,backup=str(backup),reloaded=True)
(project/'Saved/AtlanteanReview').mkdir(exist_ok=True)
(project/'Saved/AtlanteanReview/build.json').write_text(json.dumps(report,indent=2))
u.log('YUNSHA_ATLANTEAN_SAVED_RELOADED '+json.dumps(report))
