"""Render one view of the Lunya garden to confirm the Horus statuettes + litter."""
import time
import traceback
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
OUTPUT = HERE.parents[2] / '.setup' / 'horus-garden'
OUTPUT.mkdir(parents=True, exist_ok=True)

assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()

# Spawn a cine camera above the bonsai-collection garden looking at the falcon.
cam = u.EditorLevelLibrary.spawn_actor_from_class(u.CineCameraActor, u.Vector(5200, -54100, 700), u.Rotator(pitch=-12, yaw=200))
cam.set_actor_label('HorusGardenView')

state = dict(started=time.monotonic(), shot=False, task=None, after=time.monotonic() + 12)
u.EditorPythonScripting.set_keep_python_script_alive(True)


def _finish():
    u.unregister_slate_post_tick_callback(state['handle'])
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    u.SystemLibrary.execute_console_command(world, 'quit')


def tick(delta):
    try:
        now = time.monotonic()
        if now - state['started'] > 600:
            raise RuntimeError('timeout')
        if now < state['after']:
            return
        if not state['shot']:
            state['shot'] = True
            u.EditorLevelLibrary.set_level_viewport_camera_info(cam.get_actor_location(), cam.get_actor_rotation())
            state['task'] = u.AutomationLibrary.take_high_res_screenshot(
                1600, 1000, str(OUTPUT / 'garden.png'), camera=cam, delay=1.0)
            u.log('HORUS_SHOT_SCHEDULED ' + str(state['task'].is_valid_task()))
            state['after'] = now + 30
            return
        if state['task'] is not None:
            if not state['task'].is_task_done():
                return
            path = OUTPUT / 'garden.png'
            u.log('HORUS_SHOT_DONE ' + str(path.is_file()) + ' ' + str(path.stat().st_size if path.exists() else -1))
            state['task'] = None
        _finish()
    except Exception:
        u.log_error('HORUS_SHOT_FAILED ' + traceback.format_exc())
        u.unregister_slate_post_tick_callback(state['handle'])
        u.EditorPythonScripting.set_keep_python_script_alive(False)
        u.SystemLibrary.execute_console_command(world, 'quit')


state['handle'] = u.register_slate_post_tick_callback(tick)
u.log('HORUS_SHOT_STARTED')