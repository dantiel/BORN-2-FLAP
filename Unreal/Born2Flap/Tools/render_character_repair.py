"""Deterministic before/candidate character review; does not save assets."""
import json,time,traceback
from pathlib import Path
import unreal as u
PRODUCTION='-B2FCharacterProductionReview' in u.SystemLibrary.get_command_line()
OUT=Path(__file__).resolve().parents[3]/'.setup/character-repair'/('render-production' if PRODUCTION else 'render')
OUT.mkdir(parents=True,exist_ok=True)
world=u.EditorLoadingAndSavingUtils.new_blank_map(False)
sub=u.get_editor_subsystem(u.EditorActorSubsystem)
for pitch,yaw,intensity in ((-35,-45,6),(-25,140,3)):
 a=sub.spawn_actor_from_class(u.DirectionalLight,u.Vector(0,0,500),u.Rotator(pitch=pitch,yaw=yaw))
 a.light_component.set_editor_property('intensity',intensity)
floor=sub.spawn_actor_from_class(u.StaticMeshActor,u.Vector(0,0,-10))
floor.static_mesh_component.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube'))
floor.set_actor_scale3d(u.Vector(22,12,.2))
people=[]
specs=[('John before','SK_John',False,182),('John repaired','SK_John',True,182),
       ('Isis before','SK_Isis',False,196),('Isis repaired','SK_Isis',True,196),
       ('Avian M','SK_AvianWindM',False,180),('Avian F','SK_AvianWindF',False,170)]
for i,(label,base,candidate,height) in enumerate(specs):
 mesh=u.load_asset('/Game/Actor/'+base+'/SkeletalMeshes/'+base)
 assert mesh
 b=mesh.get_bounds();scale=height/(b.box_extent.z*2)
 a=sub.spawn_actor_from_class(u.Actor,u.Vector((i-2.5)*230,0,-(b.origin.z-b.box_extent.z)*scale),u.Rotator(yaw=180))
 data=u.get_engine_subsystem(u.SubobjectDataSubsystem)
 handles=data.k2_gather_subobject_data_for_instance(a)
 handle,reason=data.add_new_subobject(u.AddNewSubobjectParams(parent_handle=handles[0],new_class=u.PoseableMeshComponent))
 c=u.SubobjectDataBlueprintFunctionLibrary.get_object(u.SubobjectDataBlueprintFunctionLibrary.get_data(handle))
 assert isinstance(c,u.PoseableMeshComponent),str(reason)
 c.set_skinned_asset_and_update(mesh)
 a.set_actor_scale3d(u.Vector(scale,scale,scale))
 c.set_editor_property('bounds_scale',3.0)
 folder='/Game/Actor/ImportRepairCandidates/'+base if candidate else '/Game/Actor/'+base+'/SkeletalMeshes'
 people.append((c,folder,base,mesh))
camera=sub.spawn_actor_from_class(u.CameraActor,u.Vector(0,-1200,145))
camera.set_actor_rotation(u.MathLibrary.find_look_at_rotation(camera.get_actor_location(),u.Vector(0,0,95)),False)
u.log('CHARACTER_CAMERA '+str(camera.get_actor_location())+' '+str(camera.get_actor_rotation()))
camera.camera_component.set_editor_property('field_of_view',67)
u.SystemLibrary.execute_console_command(world,'r.EyeAdaptationQuality 0')
u.SystemLibrary.execute_console_command(world,'r.AntiAliasingMethod 0')
samples=[('reference',None,0),('idle','Idle',.5),('walk','Walk',.25),('run','Run',.4),
         ('throw','Throw',.55),('catch','Catch',.5),('stand','Standing',.5),('strafe','StrafeRight',.5),('backward','WalkBackward',.5)]
report={'screen_columns':list(reversed([s[0].replace('before','saved') if PRODUCTION else s[0] for s in specs])),
        'production':PRODUCTION,'captures':[]}
state=dict(index=0,task=None,after=time.monotonic()+8,started=time.monotonic(),wall=time.time(),busy=False)
u.EditorPythonScripting.set_keep_python_script_alive(True)
def finish(error=None):
 report['error']=error;report['passed']=error is None and len(report['captures'])==len(samples)
 (OUT/'report.json').write_text(json.dumps(report,indent=2))
 u.log('CHARACTER_RENDER '+json.dumps(report))
 u.unregister_slate_post_tick_callback(state['handle'])
 u.EditorPythonScripting.set_keep_python_script_alive(False)
 u.SystemLibrary.execute_console_command(world,'quit')
def tick(delta):
 if state['busy']:return
 state['busy']=True
 try:
  now=time.monotonic()
  if now-state['started']>600:raise RuntimeError('Capture timeout')
  if now<state['after']:return
  if state['task'] is not None:
   if not state['task'].is_task_done():return
   path=OUT/(samples[state['index']][0]+'.png')
   assert path.exists() and path.stat().st_mtime>=state['wall']
   report['captures'].append(str(path));state['index']+=1;state['task']=None;state['after']=now+1
   if state['index']==len(samples):finish()
   return
  name,suffix,fraction=samples[state['index']]
  for c,folder,base,mesh in people:
   seq=u.load_asset(folder+'/'+base+suffix) if suffix else None
   if suffix:assert seq,folder+'/'+base+suffix
   pose=(u.AnimPoseExtensions.get_anim_pose_at_time(seq,seq.get_play_length()*fraction,u.AnimPoseEvaluationOptions())
         if seq else u.AnimPoseExtensions.get_reference_pose(mesh.skeleton))
   for bone in pose.get_bone_names():
    t=u.AnimPoseExtensions.get_bone_pose(pose,bone,u.AnimPoseSpaces.WORLD)
    c.set_bone_transform_by_name(bone,t,u.BoneSpaces.COMPONENT_SPACE)
   u.Born2FlapCharacterPreview.refresh_pose(c)
   for bone in pose.get_bone_names():
    expected=u.AnimPoseExtensions.get_bone_pose(pose,bone,u.AnimPoseSpaces.WORLD)
    actual=c.get_bone_transform_by_name(bone,u.BoneSpaces.COMPONENT_SPACE)
    assert (expected.translation-actual.translation).length()<.02,(base,str(bone),str(expected),str(actual))
    a,b=expected.rotation,actual.rotation
    assert abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.9999,(base,str(bone),'rotation mismatch')
  u.EditorLevelLibrary.set_level_viewport_camera_info(camera.get_actor_location(),camera.get_actor_rotation())
  state['task']=u.AutomationLibrary.take_high_res_screenshot(1800,900,str(OUT/(name+'.png')),camera=camera,delay=2)
  assert state['task'].is_valid_task()
 except Exception:finish(traceback.format_exc())
 finally:state['busy']=False
state['handle']=u.register_slate_post_tick_callback(tick)
