"""Headless render of the Arabic-guy mesh to verify it is a recognizable human."""
import math
import time
import traceback
from pathlib import Path
import unreal as u

OUT_IMG = Path('V:/BORN 2 FLAP/_arabicguy_check.png')

world = u.EditorLoadingAndSavingUtils.load_map('/Game/Shiomori/Maps/SHIOMORI')
sub = u.get_editor_subsystem(u.EditorActorSubsystem)

mesh = u.load_asset('/Game/Actor/SK_ArabicGuy/SkeletalMeshes/SK_ArabicGuy.SK_ArabicGuy')
print('MESH:', mesh)

# spawn a bare SkeletalMeshActor and scale it to ~180cm (native import is metres)
actor = sub.spawn_actor_from_class(u.SkeletalMeshActor, u.Vector(0, 0, 0), u.Rotator(0, 0, 0))
if actor and mesh:
    actor.skeletal_mesh_component.set_skeletal_mesh_asset(mesh)
    actor.set_actor_scale3d(u.Vector(100.0, 100.0, 100.0))
    bb = mesh.get_bounds()
    print('BOUNDS extent=%s origin=%s' % (bb.box_extent, bb.origin))

cam_loc = u.Vector(300.0, -200.0, 120.0)
target = u.Vector(0.0, 0.0, 100.0)
cam = sub.spawn_actor_from_class(u.CineCameraActor, cam_loc, u.Rotator(0, 0, 0))
dx = target.x - cam_loc.x; dy = target.y - cam_loc.y; dz = target.z - cam_loc.z
yaw = math.degrees(math.atan2(dy, dx))
pitch = math.degrees(math.atan2(dz, math.sqrt(dx*dx + dy*dy)))
cam.set_actor_rotation(u.Rotator(pitch, yaw, 0.0), False)
try:
    cam.get_cine_camera_component().set_editor_property('current_focal_length', 50.0)
except Exception:
    pass

state = dict(task=None, after=time.monotonic() + 4, started=time.monotonic())
u.EditorPythonScripting.set_keep_python_script_alive(True)

def finish(ok=True):
    print('FINISH ok=%s file=%s' % (ok, OUT_IMG))
    try:
        u.unregister_slate_post_tick_callback(state['handle'])
    except Exception:
        pass
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    u.SystemLibrary.execute_console_command(world, 'quit')

def tick(delta):
    try:
        now = time.monotonic()
        if now - state['started'] > 300:
            raise RuntimeError('timeout')
        if now < state['after']:
            return
        task = state['task']
        if task is not None:
            if not task.is_task_done():
                return
            print('SCREENSHOT size=%d' % (OUT_IMG.stat().st_size if OUT_IMG.is_file() else 0))
            finish(OUT_IMG.is_file() and OUT_IMG.stat().st_size > 5000)
            return
        u.EditorLevelLibrary.set_level_viewport_camera_info(cam.get_actor_location(), cam.get_actor_rotation())
        state['task'] = u.AutomationLibrary.take_high_res_screenshot(1400, 1200, str(OUT_IMG), camera=cam, delay=2.0)
        if not state['task'].is_valid_task():
            raise RuntimeError('screenshot task invalid')
    except Exception:
        print('ERR', traceback.format_exc())
        finish(False)

state['handle'] = u.register_slate_post_tick_callback(tick)
print('ARABICGUY_RENDER_STARTED')
