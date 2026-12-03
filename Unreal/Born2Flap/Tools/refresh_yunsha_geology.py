"""Rebuild only the aeolian geology layer in the saved playable YUNSHA map."""
import ast
import json
import re
import shutil
import sys
from datetime import datetime
from pathlib import Path
import unreal as u

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from project_guard import require_project
require_project()
from yunsha_geology import TAG, VIEWS, build, make_materials
from yunsha_wind_binding import repair as repair_wind_bindings

project=HERE.parent
backup=project/'Saved'/'GeologyBackups'/datetime.now().strftime('%Y%m%d-%H%M%S')
backup.mkdir(parents=True,exist_ok=True)
shutil.copy2(project/'Content/Yunsha/Maps/YUNSHA.umap',backup/'YUNSHA.umap')
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
A=u.AssetToolsHelpers.get_asset_tools()
E=u.EditorAssetLibrary
M=u.MaterialEditingLibrary
ROOT='/Game/Yunsha'
generated_meshes=set()
# Same helper reuse as repair_yunsha_sand.py; never executes the full generator.
source=ast.parse((HERE/'create_yunsha_map.py').read_text(encoding='utf-8'))
helpers={'expr','link','out','scalar','color','custom','material_usage_flags','material','mesh','actor'}
exec(compile(ast.Module(body=[n for n in source.body if isinstance(n,ast.FunctionDef) and n.name in helpers],type_ignores=[]),str(HERE/'create_yunsha_map.py'),'exec'))
for a in u.EditorLevelLibrary.get_all_level_actors():
    if TAG in [str(t) for t in a.tags]:
        u.EditorLevelLibrary.destroy_actor(a)
materials=make_materials(material,expr,custom,out)
from yunsha_summits import resize_existing
resized_spires=resize_existing()
repair_wind_bindings()
count=build(mesh,actor,u.Born2FlapYunsha.ground_height,materials)
from yunsha_summits import clear_landings
clear_landings()
landscape_mesh_count=len(generated_meshes)
# Finish the rock volume behind the existing northern grotto facades. Keep
# every temple, mural and furnished interior actor in place.
grotto_asset=project/'Content/Yunsha/Meshes/SM_BronzeMountain.uasset'
if grotto_asset.exists():shutil.copy2(grotto_asset,backup/'SM_BronzeMountain.uasset')
from yunsha_escarpment import build as build_grotto
for a in u.EditorLevelLibrary.get_all_level_actors():
    if 'YunshaEscarpment' in [str(t) for t in a.tags]:u.EditorLevelLibrary.destroy_actor(a)
def grotto_actor(label,sm,**kwargs):
    return actor(label,sm,(-80000,0,0),**kwargs)
build_grotto(mesh,grotto_actor,materials[0],None,dress=False)
for index,(position,target) in enumerate(VIEWS,24):
    camera=u.EditorLevelLibrary.spawn_actor_from_class(u.CameraActor,u.Vector(*position),u.MathLibrary.find_look_at_rotation(u.Vector(*position),u.Vector(*target)))
    camera.tags=[TAG,'YunshaView%d'%index]
    camera.set_actor_label('Yunsha geology view %d'%index)
count+=len(VIEWS)
assert u.EditorLoadingAndSavingUtils.save_dirty_packages(True,True)
assert u.EditorLoadingAndSavingUtils.save_current_level()
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
actors=[a for a in u.EditorLevelLibrary.get_all_level_actors() if TAG in [str(t) for t in a.tags]]
assert len(actors)==count,(len(actors),count)
report={'actors':count,'meshes':landscape_mesh_count,'grotto_rebuilt':True,'reloaded':True,'backup':str(backup),'resized_spires':resized_spires}
(project/'Saved'/'YunshaMetrics').mkdir(exist_ok=True)
(project/'Saved'/'YunshaMetrics'/'geology.json').write_text(json.dumps(report,indent=2))
u.log('YUNSHA_GEOLOGY_SAVED_RELOADED '+json.dumps(report))
