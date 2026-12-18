"""Render the Atlantean cliff society and verify its landing and approach collision."""
import json
import sys
import time
import traceback
from pathlib import Path
import unreal as u
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from yunsha_escarpment import caves,front,dwelling_form,chamber_state

OUT=HERE.parent/'Saved/AtlanteanReview'
OUT.mkdir(parents=True,exist_ok=True)
world=u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
assert world
living,temples,forum=caves()
y,z,ry,rz,d=forum
x=front(y,z)-80000
sites=[('Forum bench',x-9000,y,z+110)]
views=[('01-cliff-society',(-95000,-12000,18000),(-124000,-18000,6500)),
       ('02-flight-forum',(x+11000,y-14500,z+11000),(x-9000,y,z+1400)),
       ('03-forum-approach',(x+3500,y,z+3800),(x-10000,y,z+2400)),
       ('04-mosaic',(x-3500,y-2200,z+4000),(x-9000,y,z+110)),
       ('07-rock-podium',(x+15000,y-9000,z+1000),(x,y,z*.55)),
       ('08-icarus-face',(x-5000,y+4200,z+6400),(x-d+1800,y+4200,z+5500))]
y,z,ry,rz,d=temples[1];x=front(y,z)-80000
views.append(('05-temple',(x+7500,y-4500,z+3500),(x-2000,y,z+1800)))
y,z,ry,rz,d=living[0];x=front(y,z)-80000
views.append(('06-dwellings',(x+7000,y-3500,z+2000),(x-1500,y,z+800)))
views.extend([('09-reverse-canyons',(-200000,-20000,28000),(-159000,-17000,11000)),
              ('10-sandstone-bridge',(-158000,-46000,17500),(-143500,-41000,11000))])
bridge=json.loads((OUT/'bridges.json').read_text())[0]
views[-1]=('10-sandstone-bridge',(bridge['x']-13000,bridge['y']-4500,bridge['top']+5000),(bridge['x'],bridge['y'],bridge['top']-700))
foundations=json.loads((OUT/'foundations.json').read_text())
for i,(px,py,pz) in enumerate(foundations):
    views.append(('11-foundation-%d'%i,(px+8000,py-3500,pz+5000),(px,py,pz+1600)))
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
    # Exposed dwelling facade and its landing tread replace the old deep cave.
    cy,cz,ry,rz,d=living[0]
    rear,lip,reach=dwelling_form(cy,cz,ry,rz)
    rear-=80000
    for name,start,end,expected in [
        ('dwelling clear approach',(rear+lip+1600,cy,cz+500),(rear+lip*.65,cy,cz+500),False),
        ('dwelling carved rear face',(rear+lip*.65,cy,cz+500),(rear-1800,cy,cz+500),True),
        ('dwelling landing tread',(rear+lip*.55,cy,cz+400),(rear+lip*.55,cy,cz-400),True),
        ('forum clear arrival',(sites[0][1]+12000,-9000,sites[0][3]+1100),(sites[0][1]+600,-9000,sites[0][3]+1100),False)]:
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(*start),u.Vector(*end),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        blocked=bool(hit and hit.to_tuple()[0])
        if blocked!=expected:report['collision_errors'].append(name)
        u.log('ATLANTEAN_CLEARANCE '+name+' blocked='+str(blocked))
    # Every dwelling needs a real tread, not just a convincing silhouette.
    for i,(cy,cz,ry,rz,d) in enumerate(living):
        rear,lip,reach=dwelling_form(cy,cz,ry,rz)
        px=rear-80000+lip*.55
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(px,cy,cz+450),u.Vector(px,cy,cz-450),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        if not hit or not hit.to_tuple()[0]:report['collision_errors'].append('Dwelling tread missing %02d'%i)
    # Verify an open chamber in the bedrock, behind its architectural frame.
    cy,cz,ry,rz,d=next(site for site in living if chamber_state(site[0])=='open')
    rear,lip,reach=dwelling_form(cy,cz,ry,rz);rear-=80000
    z=cz+min(1400,rz*1.25)*.40
    for label,end,expected in [('chamber clear interior',rear-400,False),('chamber rear wall',rear-1800,True)]:
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(rear-150,cy,z),u.Vector(end,cy,z),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        if bool(hit and hit.to_tuple()[0])!=expected:report['collision_errors'].append(label)
    report['dwelling_treads_checked']=len(living)
    for bridge in json.loads((OUT/'bridges.json').read_text()):
        x,y,z=bridge['x'],bridge['y'],bridge['bottom']-250
        hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(x-500,y,z),u.Vector(x+500,y,z),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
        if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
        if hit and hit.to_tuple()[0]:report['collision_errors'].append('Bridge underside obstructed %d'%bridge['index'])
    report['bridge_undersides_checked']=3
    for i,(px,py,pz) in enumerate(foundations):
        # The landing is outside the short brow; check its surface and clear air.
        for label,start,end,expected in [
            ('foundation landing',(px+1000,py,pz+400),(px+1000,py,pz-300),True),
            ('foundation approach',(px+2500,py,pz+900),(px+700,py,pz+900),False)]:
            hit=u.SystemLibrary.line_trace_single_for_objects(world,u.Vector(*start),u.Vector(*end),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],True,[],u.DrawDebugTrace.NONE,True)
            if isinstance(hit,tuple):hit=next((v for v in hit if isinstance(v,u.HitResult)),None)
            if bool(hit and hit.to_tuple()[0])!=expected:report['collision_errors'].append(label+' '+str(i))
    report['foundation_landings_checked']=len(foundations)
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
