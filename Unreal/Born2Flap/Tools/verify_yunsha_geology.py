"""Check saved geology meshes, refresh smooth normals, and probe collision."""
import json
import sys
import ast
from pathlib import Path
import unreal as u
sys.path.insert(0,str(Path(__file__).resolve().parent))
from project_guard import require_project
require_project()
from yunsha_geology import VIEWS, make_materials
HERE=Path(__file__).resolve().parent
A=u.AssetToolsHelpers.get_asset_tools()
E=u.EditorAssetLibrary
M=u.MaterialEditingLibrary
ROOT='/Game/Yunsha'
source=ast.parse((HERE/'create_yunsha_map.py').read_text(encoding='utf-8'))
helpers={'expr','link','out','scalar','color','custom','material_usage_flags','material'}
exec(compile(ast.Module(body=[n for n in source.body if isinstance(n,ast.FunctionDef) and n.name in helpers],type_ignores=[]),str(HERE/'create_yunsha_map.py'),'exec'))
make_materials(material,expr,custom,out)
from yunsha_wind_binding import repair as repair_wind_bindings
repair_wind_bindings()
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
meshes=set()
for a in u.EditorLevelLibrary.get_all_level_actors():
    for index,(position,target) in enumerate(VIEWS,24):
        if 'YunshaView%d'%index in [str(t) for t in a.tags]:
            a.modify()
            a.set_actor_location_and_rotation(u.Vector(*position),u.MathLibrary.find_look_at_rotation(u.Vector(*position),u.Vector(*target)),False,False)
    tags=[str(t) for t in a.tags]
    if not isinstance(a,u.StaticMeshActor) or not any(t in tags for t in ('YunshaGeology','YunshaEscarpment')):
        continue
    if 'YunshaGeologyScan' in [str(t) for t in a.tags]:continue
    sm=a.static_mesh_component.static_mesh
    assert sm and sm.get_num_lods()>0
    if a.get_actor_label().startswith('Yunsha Summit_'):
        a.tags=list(a.tags)+(['YunshaSummitPOI'] if 'YunshaSummitPOI' not in tags else [])
        if a.get_actor_label().endswith('_bronze'):
            bronze=u.load_asset('/Game/Yunsha/Materials/M_SunGold')
            sm.set_material(0,bronze)
            a.static_mesh_component.set_material(0,bronze)
    bs=editor.get_lod_build_settings(sm,0)
    bs.recompute_normals=True
    bs.recompute_tangents=True
    bs.use_full_precision_u_vs=True
    bs.generate_lightmap_u_vs=False
    editor.set_lod_build_settings(sm,0,bs)
    assert u.EditorAssetLibrary.save_loaded_asset(sm)
    assert sm.get_editor_property('body_setup').get_editor_property('collision_trace_flag')==u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
    if 'YunshaGeology' in tags:meshes.add(sm.get_path_name())
from yunsha_sculpture import SITES, EDGES
forms={'shoulder':0,'anchor':0,'arch':2,'window':2,'double':3,'fin':3,'tafoni':2,'mesa':2}
expected=len(EDGES)+len(SITES)+2+sum(forms[kind] for x,y,kind in SITES)+25+6
expected+=sum(1 for a in u.EditorLevelLibrary.get_all_level_actors() if isinstance(a,u.StaticMeshActor) and ((a.get_actor_label().startswith('Yunsha Mist spire') and not a.get_actor_label().endswith('talus')) or a.get_actor_label().startswith('Yunsha Narrows buttress')))
assert len(meshes)==expected,(len(meshes),expected)
report={'meshes':len(meshes),'collision_mode':'complex-as-simple','normals_rebuilt':True}
# Probe the added collision meshes here. Original terrain collision is checked
# in Tools/test_yunsha.py at runtime; its saved tiles do not expose collision
# in this null-RHI editor session.
for name,x,y in [('arch',-155000,42000),('grotto-shoulder',-146000,36000),('grotto-extension',-140000,24000),('erg',-204000,-103000)]:
    result=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(x,y,90000),u.Vector(x,y,-5000),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
    if isinstance(result,tuple):
        result=next((v for v in result if isinstance(v,u.HitResult)),None)
    assert result is not None and result.to_tuple()[0],name
    location=result.to_tuple()[5]
    u.log('YUNSHA_GEOLOGY_HIT '+name+' '+str(location))
    report[name]={'hit':True,'z':location.z}
    if name in ('arch','grotto-extension'):
        assert location.z>u.Born2FlapYunsha.ground_height(x,y)+5000
    if name=='erg':
        assert location.z>u.Born2FlapYunsha.ground_height(x,y)+1000
    u.log('YUNSHA_GEOLOGY_TRACE '+name+' '+str(location))
# An arch must have a traversable opening, not merely an arch-shaped facade.
import math
from yunsha_escarpment import noise
x,y=-155000,42000
a=.4+.9*noise(x/60000,y/60000)
nx,ny=-math.sin(a),math.cos(a)
clear=[]
# The first arch joins the tall grotto shoulder. Check a vertical band above
# that shoulder, not a ray inside its rock; require a ten-metre flight opening.
for height in range(4000,7001,250):
    z=u.Born2FlapYunsha.ground_height(x,y)+height
    hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(x-nx*6000,y-ny*6000,z),u.Vector(x+nx*6000,y+ny*6000,z),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
    if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
    if hit is None or not hit.to_tuple()[0]:clear.append(height)
u.log('YUNSHA_ARCH_CLEAR_HEIGHTS '+str(clear))
assert any(all(h+250*k in clear for k in range(5)) for h in clear),'No ten-metre arch flight opening'
report['arch_opening_clear']=True
report['arch_opening_heights_above_ground']=clear
report_path=Path(u.Paths.project_saved_dir())/'YunshaMetrics/geology-validation.json'
report_path.write_text(json.dumps(report,indent=2))
assert u.EditorLoadingAndSavingUtils.save_map(world,'/Game/Yunsha/Maps/YUNSHA')
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
for index,(position,target) in enumerate(VIEWS,24):
    cameras=[a for a in u.EditorLevelLibrary.get_all_level_actors() if 'YunshaView%d'%index in [str(t) for t in a.tags]]
    assert len(cameras)==1
    assert (cameras[0].get_actor_location()-u.Vector(*position)).length()<1,index
u.log('YUNSHA_GEOLOGY_VALIDATED '+json.dumps(report))
