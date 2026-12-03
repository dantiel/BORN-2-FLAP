"""Reload saved wind materials and render deterministic palm motion samples.

Run with UnrealEditor-Cmd -ExecutePythonScript=... -RenderOffscreen.
Only the generator saves assets; this review changes loaded graphs temporarily.
"""
import json
import sys
import time
import traceback
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import create_tree_wind as wind
OUT = HERE.parents[2] / '.setup' / 'tree-wind-review'
OUT.mkdir(parents=True, exist_ok=True)
report = {'materials': [], 'screenshots': []}
for group in (wind.FOLIAGE, wind.GRASS, wind.WEEDS, wind.BARK, wind.PALM):
    for spec in group:
        mat = u.load_asset(spec[0])
        assert mat, spec[0]
        nodes = wind.lib.get_material_expressions(mat)
        wpos = [n for n in nodes if n.get_editor_property('desc') == wind.MARKER]
        assert len(wpos) == 1, spec[0]
        end, _ = wind.existing_input(mat, 'WORLD_POSITION_OFFSET')
        assert end == wpos[0] or end.get_editor_property('desc') == 'B2F WetBlade v1'
        errors = wind.lib.recompile_material(mat)
        assert not errors, (spec[0], errors)
        report['materials'].append(spec[0])

world = u.EditorLoadingAndSavingUtils.new_blank_map(False)
sub = u.get_editor_subsystem(u.EditorActorSubsystem)
sun = sub.spawn_actor_from_class(u.DirectionalLight, u.Vector(0, 0, 2000), u.Rotator(-35, -40, 0))
sun.light_component.set_editor_property('intensity', 6.0)
fill = sub.spawn_actor_from_class(u.DirectionalLight, u.Vector(0, 0, 2000), u.Rotator(-25, 140, 0))
fill.light_component.set_editor_property('intensity', 2.0)
palm = sub.spawn_actor_from_class(u.StaticMeshActor, u.Vector())
mesh = u.load_asset('/Game/WorldAssets/Yunsha/OasisPalm/OasisPalm_prepared/StaticMeshes/OasisPalm_prepared')
assert mesh
palm.static_mesh_component.set_static_mesh(mesh)
palm.static_mesh_component.set_editor_property('bounds_scale', 2.0)
instances = []
for index, spec in enumerate(wind.PALM):
    mat = u.load_asset(spec[0])
    wpo = next(n for n in wind.lib.get_material_expressions(mat) if n.get_editor_property('desc') == wind.MARKER)
    t = wind.node(mat, 'ScalarParameter', parameter_name='ReviewTime', default_value=0.0)
    w = wind.node(mat, 'VectorParameter', parameter_name='ReviewWind', default_value=u.LinearColor(0, 0, 0, 0))
    wind.connect(t, wpo, 'T')
    wind.connect(w, wpo, 'Wind')
    assert not wind.lib.recompile_material(mat)
    instance = u.MaterialLibrary.create_dynamic_material_instance(world, mat)
    palm.static_mesh_component.set_material(index, instance)
    instances.append(instance)

b = mesh.get_bounds()
target = b.origin + u.Vector(0, 0, b.box_extent.z * 0.53)
loc = target + u.Vector(0, -b.box_extent.z * 2.5, b.box_extent.z * 0.12)
camera = sub.spawn_actor_from_class(u.CameraActor, loc, u.MathLibrary.find_look_at_rotation(loc, target))
camera.camera_component.set_editor_property('field_of_view', 45.0)
u.SystemLibrary.execute_console_command(world, 'r.EyeAdaptationQuality 0')
u.SystemLibrary.execute_console_command(world, 'r.AntiAliasingMethod 0')
samples = [('calm', 0, 0), ('breeze-0', 3, 0), ('breeze-1', 3, 0.15),
           ('breeze-2', 3, 0.30), ('breeze-3', 3, 0.45),
           ('strong', 6, 0.30), ('reverse', -3, 0.30), ('calm-later', 0, 3)]
state = dict(index=0, task=None, after=time.monotonic()+8, started=time.monotonic(), busy=False)
u.EditorPythonScripting.set_keep_python_script_alive(True)


def finish(error=None):
    report['error'] = error
    report['passed'] = error is None and len(report['screenshots']) == len(samples)
    (OUT / 'report.json').write_text(json.dumps(report, indent=2))
    u.log('TREE_WIND_REVIEW ' + json.dumps(report))
    u.unregister_slate_post_tick_callback(state['handle'])
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    u.SystemLibrary.execute_console_command(world, 'quit')


def tick(delta):
    if state['busy']:
        return
    state['busy'] = True
    try:
        now = time.monotonic()
        if now-state['started'] > 420:
            raise RuntimeError('capture timeout')
        if now < state['after']:
            return
        if state['task'] is not None:
            if not state['task'].is_task_done():
                return
            path = OUT / (samples[state['index']][0] + '.png')
            assert path.is_file() and path.stat().st_size > 5000, str(path)
            report['screenshots'].append(str(path))
            state['index'] += 1
            state['task'] = None
            state['after'] = now + 1
            if state['index'] == len(samples):
                finish()
            return
        name, speed, t = samples[state['index']]
        for instance in instances:
            instance.set_scalar_parameter_value('ReviewTime', t)
            instance.set_vector_parameter_value('ReviewWind', u.LinearColor(speed, 0, 0, 0))
        u.EditorLevelLibrary.set_level_viewport_camera_info(loc, camera.get_actor_rotation())
        state['task'] = u.AutomationLibrary.take_high_res_screenshot(1200, 1000, str(OUT / (name+'.png')), camera=camera, delay=2.0)
        assert state['task'].is_valid_task()
    except Exception:
        finish(traceback.format_exc())
    finally:
        state['busy'] = False


state['handle'] = u.register_slate_post_tick_callback(tick)
