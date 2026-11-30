"""Render the current avatar state side by side (editor viewport, RHI):
John, Amy, Isis, AvianWindM, AvianWindF — C++ LoadPerson normalisation
replicated, each playing its Idle clip. One wide screenshot.

Also spawns a plain reference pillar of 180cm next to each person for scale.
"""
import json
import math
import time
import traceback
from pathlib import Path
import unreal as u

OUT_IMG = Path("V:/BORN 2 FLAP/_roster_now.png")
OUT_DIAG = Path("V:/BORN 2 FLAP/_roster_now.json")

PERSONS = [
    ("John", "/Game/Actor/SK_Founder/SkeletalMeshes/SK_Founder.SK_Founder", 182.0),
    ("Amy", "/Game/Actor/SK_Amy/SkeletalMeshes/SK_Amy.SK_Amy", 158.0),
    ("Isis", "/Game/Actor/SK_Isis/SkeletalMeshes/SK_Isis.SK_Isis", 196.0),
    ("AvianM", "/Game/Actor/SK_AvianWindM/SkeletalMeshes/SK_AvianWindM.SK_AvianWindM", 180.0),
    ("AvianF", "/Game/Actor/SK_AvianWindF/SkeletalMeshes/SK_AvianWindF.SK_AvianWindF", 170.0),
]

u.EditorLoadingAndSavingUtils.load_map("/Game/Shiomori/Maps/SHIOMORI")
actor_sub = u.get_editor_subsystem(u.EditorActorSubsystem)
diag = {}
spawned = []

for i, (name, mesh_path, want_cm) in enumerate(PERSONS):
    mesh = u.load_asset(mesh_path)
    rec = {"name": name, "want_cm": want_cm}
    if mesh is None:
        rec["error"] = "mesh missing"
        diag[name] = rec
        continue
    b = mesh.get_bounds()
    ext = b.box_extent
    height = ext.z * 2.0
    scale = want_cm / height if height > 1.0 else 1.0
    foot_z_asset = b.origin.z - ext.z
    lift = -foot_z_asset * scale
    try:
        cls = u.load_class(None, "/Script/Born2Flap.Born2FlapAvatar")
        actor = actor_sub.spawn_actor_from_class(
            cls, u.Vector((i - (len(PERSONS) - 1) / 2.0) * 220.0, 0, 0), u.Rotator(0, 0, 0))
        comps = actor.get_components_by_class(u.SkeletalMeshComponent)
        comp = comps[0]
        comp.set_skeletal_mesh_asset(mesh)
        comp.set_relative_scale3d(u.Vector(scale, scale, scale))
        comp.set_relative_location(u.Vector(0, 0, lift), False, False)
        actor.set_actor_rotation(u.Rotator(0, 180, 0), False)
        base = mesh_path.rsplit(".", 1)[0]
        obj = mesh_path.rsplit(".", 1)[-1]
        idle = u.load_asset(base + "Idle." + obj + "Idle")
        if idle is not None and isinstance(idle, u.AnimSequence):
            comp.set_animation_mode(u.AnimationMode.ANIMATION_SINGLE_NODE)
            comp.set_animation(idle)
            comp.play(True)
            comp.set_play_rate(1.0)
        rec["idle"] = idle is not None
        rec["height_raw"] = round(height, 1)
        rec["scale"] = round(scale, 3)
        rec["ok"] = True
        spawned.append(actor)
    except Exception as e:
        rec["error"] = str(e).splitlines()[0]
    diag[name] = rec

# scale reference: 180cm pillar per slot (cube 20x20x180)
pillar = u.load_asset("/Engine/BasicShapes/Cube.Cube")
for i in range(len(PERSONS)):
    a = actor_sub.spawn_actor_from_class(
        u.StaticMeshActor, u.Vector((i - (len(PERSONS) - 1) / 2.0) * 220.0 + 260.0, -220.0, 0), u.Rotator(0, 0, 0))
    a.static_mesh_component.set_static_mesh(pillar)
    a.static_mesh_component.set_relative_scale3d(u.Vector(0.2, 0.2, 1.8))
    a.static_mesh_component.set_relative_location(u.Vector(0, 0, 90.0), False, False)
    spawned.append(a)

cam_loc = u.Vector(0.0, -2600.0, 240.0)
target = u.Vector(0.0, 0.0, 100.0)
cam = actor_sub.spawn_actor_from_class(u.CineCameraActor, cam_loc, u.Rotator(0, 0, 0))
dx, dy, dz = target.x - cam_loc.x, target.y - cam_loc.y, target.z - cam_loc.z
yaw = math.degrees(math.atan2(dy, dx))
pitch = math.degrees(math.atan2(dz, math.sqrt(dx * dx + dy * dy)))
cam.set_actor_rotation(u.Rotator(pitch, yaw, 0.0), False)
try:
    cam.get_cine_camera_component().set_editor_property("current_focal_length", 24.0)
except Exception:
    pass

state = dict(task=None, after=time.monotonic() + 6, started=time.monotonic())
u.EditorPythonScripting.set_keep_python_script_alive(True)


def finish(ok=True):
    diag["passed"] = ok
    OUT_DIAG.write_text(json.dumps(diag, indent=2), encoding="utf-8")
    try:
        u.unregister_slate_post_tick_callback(state["handle"])
    except Exception:
        pass
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    u.SystemLibrary.execute_console_command(None, "quit")


def tick(delta):
    try:
        now = time.monotonic()
        if now - state["started"] > 300:
            raise RuntimeError("timeout")
        if now < state["after"]:
            return
        task = state["task"]
        if task is not None:
            if not task.is_task_done():
                return
            diag["screenshot"] = str(OUT_IMG)
            diag["screenshot_size"] = OUT_IMG.stat().st_size if OUT_IMG.is_file() else 0
            finish(OUT_IMG.is_file() and OUT_IMG.stat().st_size > 5000)
            return
        u.EditorLevelLibrary.set_level_viewport_camera_info(cam.get_actor_location(), cam.get_actor_rotation())
        state["task"] = u.AutomationLibrary.take_high_res_screenshot(2800, 900, str(OUT_IMG), camera=cam, delay=1.0)
        if not state["task"].is_valid_task():
            raise RuntimeError("screenshot task invalid")
    except Exception:
        diag["error"] = traceback.format_exc()
        finish(False)


state["handle"] = u.register_slate_post_tick_callback(tick)
u.log("ROSTER_NOW_STARTED")