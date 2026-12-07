"""Render the Atlantean cliff society and verify its landing and approach collision."""
import json
import sys
import time
import traceback
from pathlib import Path
import unreal as u
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from yunsha_escarpment import caves,front

OUT=HERE.parent/'Saved/AtlanteanReview'
OUT.mkdir(parents=True,exist_ok=True)
world=u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
assert world
living,temples,forum=caves()
y,z,ry,rz,d=forum
x=front(y,z)-80000
sites=[('Forum bench',x-6500,y,z+110)]
views=[('01-cliff-society',(-95000,-12000,18000),(-124000,-18000,6500)),
       ('02-flight-forum',(x+11000,y-14500,z+11000),(x-6500,y,z+1400)),
       ('03-forum-approach',(x+3500,y,z+3800),(x-10000,y,z+2400)),
       ('04-mosaic',(x-3500,y-2200,z+4000),(x-6500,y,z+110)),
       ('07-rock-podium',(x+15000,y-9000,z+1000),(x,y,z*.55)),
       ('08-icarus-face',(x-5000,y+4200,z+6400),(x-d+1800,y+4200,z+5500))]
y,z,ry,rz,d=temples[1];x=front(y,z)-80000
views.append(('05-temple',(x+7500,y-4500,z+3500),(x-2000,y,z+1800)))
y,z,ry,rz,d=living[0];x=front(y,z)-80000
views.append(('06-dwellings',(x+7000,y-3500,z+2000),(x-1500,y,z+800)))
report={'sites':sites,'captures':[],'collision_errors':[]}
camera=u.EditorLevelLibrary.spawn_actor_from_class(u.CameraActor,u.Vector())
state=dict(index=0,task=None,after=time.monotonic()+10,started=time.monotonic(),busy=False)
u.EditorPythonScripting.set_keep_python_script_alive(True)


def finish(error=None):
    # Loaded mesh physics is asynchronous: trace after the editor has ticked
    # and finished loading, not in the same frame as load_map().
    for name,x,y,z in sites:
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(x+850,y,z+400),u.Vector(x+850,y,z-500),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        if not hit or not hit.to_tuple()[0]:report['collision_errors'].append('No summit collision under '+name)
        elif abs(hit.to_tuple()[5].z-z)>=100:report['collision_errors'].append('Summit height mismatch '+name)
        u.log('ATLANTEAN_COLLISION '+name+' '+str(hit.to_tuple() if hit else None))
    # Keep the canonical dwelling entry and its rear wall usable after reshaping.
    for name,start,end,expected in [
        ('grotto open mouth',(-122000,-54400,6500),(-125000,-54400,6500),False),
        ('grotto rear wall',(-125000,-54400,6500),(-128000,-54400,6500),True),
        ('grotto floor',(-125000,-54400,6500),(-125000,-54400,4900),True),
        ('forum clear arrival',(sites[0][1]+12000,-9000,sites[0][3]+1100),(sites[0][1]+600,-9000,sites[0][3]+1100),False)]:
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(*start),u.Vector(*end),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        blocked=bool(hit and hit.to_tuple()[0])
        if blocked!=expected:report['collision_errors'].append(name)
        u.log('ATLANTEAN_CLEARANCE '+name+' blocked='+str(blocked))
    report['error']=error
    report['passed']=error is None and not report['collision_errors'] and len(report['captures'])==len(views)
    (OUT/'report.json').write_text(json.dumps(report,indent=2))
    u.log('YUNSHA_ATLANTEAN_REVIEW '+json.dumps(report))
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
            path=OUT/(views[state['index']][0]+'.png')
            assert path.exists() and path.stat().st_size>10000
            report['captures'].append(str(path))
            state['index']+=1;state['task']=None;state['after']=now+2
            if state['index']==len(views):finish()
            return
        name,loc,target=views[state['index']]
        rotation=u.MathLibrary.find_look_at_rotation(u.Vector(*loc),u.Vector(*target))
        camera.set_actor_location_and_rotation(u.Vector(*loc),rotation,False,False)
        u.EditorLevelLibrary.set_level_viewport_camera_info(u.Vector(*loc),rotation)
        state['task']=u.AutomationLibrary.take_high_res_screenshot(1600,900,str(OUT/(name+'.png')),camera=camera,delay=3)
        assert state['task'].is_valid_task()
    except Exception:
        finish(traceback.format_exc())
    finally:state['busy']=False


state['handle']=u.register_slate_post_tick_callback(tick)
