"""Repair the saved skeletal shader permutation without reimporting CC4 rigs."""
import json,shutil
from datetime import datetime
from pathlib import Path
import unreal as u
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'.setup/character-repair'
backup=OUT/'backups'/datetime.now().strftime('%Y%m%d-%H%M%S')/'avian-materials'
backup.mkdir(parents=True,exist_ok=True)
report={}
for base in ('SK_AvianWindM','SK_AvianWindF'):
 path='/Game/Actor/'+base+'/Materials/Material_Pbr'
 disk=ROOT/'Unreal/Born2Flap/Content'/('Actor/'+base+'/Materials/Material_Pbr.uasset')
 shutil.copy2(disk,backup/(base+'.uasset'))
 mesh=u.load_asset('/Game/Actor/'+base+'/SkeletalMeshes/'+base)
 mat=u.load_asset(path)
 assert mat and mesh.materials[0].material_interface==mat
 before=mat.get_editor_property('used_with_skeletal_mesh')
 for prop,suffix in (('BASE_COLOR','Diffuse'),('NORMAL','Normal')):
  node=u.MaterialEditingLibrary.get_material_property_input_node(mat,getattr(u.MaterialProperty,'MP_'+prop))
  assert isinstance(node,u.MaterialExpressionTextureSample),prop
  assert node.texture.get_path_name().startswith('/Game/Actor/'+base+'/Textures/Material_Pbr_'+suffix)
 mat.set_editor_property('used_with_skeletal_mesh',True)
 errors=u.MaterialEditingLibrary.recompile_material(mat)
 assert not errors,errors
 assert u.EditorAssetLibrary.save_loaded_asset(mat,only_if_is_dirty=False)
 report[base]={'previous_skeletal_usage':before,'skeletal_usage':True,'material':path,'shader_errors':list(errors or [])}
(OUT/'avian-materials.json').write_text(json.dumps(report,indent=2))
u.log('AVIAN_MATERIALS_REPAIRED '+json.dumps(report))
