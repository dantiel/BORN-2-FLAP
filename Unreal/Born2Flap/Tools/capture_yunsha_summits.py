"""Render summit destinations, reduced sandstone groups and sand transitions."""
import json
import sys
import time
import traceback
from pathlib import Path
import unreal as u
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from yunsha_summits import selected
from yunsha_sculpture import VIEWS
OUT=HERE.parents[2]/'.setup/yunsha-summit-review'
OUT.mkdir(parents=True,exist_ok=True)
world=u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
assert world
sites=selected()
views=[(name,(x+2200,y-3100,z+1800),(x,y,z+200)) for name,x,y,z in sites]
views.extend([('Sandstone scale',*VIEWS[0]),('Smaller arch',*VIEWS[1]),
              ('Dune transitions',(-225000,-125000,6500),(-205000,-105000,1700))])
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
        u.log('SUMMIT_COLLISION '+name+' '+str(hit.to_tuple() if hit else None))
    report['error']=error
    report['passed']=error is None and not report['collision_errors'] and len(report['captures'])==len(views)
    (OUT/'report.json').write_text(json.dumps(report,indent=2))
    u.log('YUNSHA_SUMMIT_REVIEW '+json.dumps(report))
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
