"""Re-import the Avian Wind (CC4) pilots with convert_scene=False.

CC4/iClone FBX files carry GlobalSettings UpAxis=Y but the actual geometry and
skeleton are authored Z-up; the importer's default Y-up->Z-up conversion then
pitches the character forward ~90 deg. Disabling the scene conversion keeps the
native Z-up orientation. Also sets force_front_x_axis so forward lands on +X.

Run headless (editor closed).
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_PROJECT = Path(__file__).resolve().parent.parent
_CHAR_DIR = _PROJECT / "SourceAssets/NewAvatars/AvianWind"
_CLIP_DIR = _PROJECT / "SourceAssets/Mixamo/Clips_Colon"

CHARACTERS = [
    ("SK_AvianWindM", "AvianWind-male.fbx"),
    ("SK_AvianWindF", "AvianWind-female.fbx"),
]

CLIPS = [
    ("Idle.fbx", "Idle"), ("Walk.fbx", "Walk"), ("Run.fbx", "Run"),
    ("Throw.fbx", "Throw"), ("Catch.fbx", "Catch"), ("Standing.fbx", "Standing"),
    ("StrafeRight.fbx", "StrafeRight"), ("WalkBackward.fbx", "WalkBackward"),
]


def _delete_folder(path):
    if LIB.does_directory_exist(path):
        for a in LIB.list_assets(path, recursive=True, include_folder=False):
            try:
                LIB.delete_asset(a)
            except Exception:
                pass
        try:
            LIB.delete_directory(path)
        except Exception:
            pass


def _import_mesh(base, src):
    dest = "/Game/Actor/%s/SkeletalMeshes" % base
    LIB.make_directory(dest)
    options = u.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.import_mesh = True
    options.import_as_skeletal = True
    options.mesh_type_to_import = u.FBXImportType.FBXIT_SKELETAL_MESH
    options.original_import_type = u.FBXImportType.FBXIT_SKELETAL_MESH
    options.import_animations = False
    try:
        options.set_editor_property("convert_scene", False)
    except Exception as e:
        print("CONVERT_SCENE_FAIL", e)
    try:
        options.set_editor_property("force_front_x_axis", True)
    except Exception as e:
        print("FORCE_FRONT_FAIL", e)

    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = dest
    task.destination_name = base
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    task.factory = u.FbxFactory()
    TOOLS.import_asset_tasks([task])

    skeleton = None
    for p in task.imported_object_paths:
        a = u.load_asset(p)
        if a is None:
            continue
        if isinstance(a, u.SkeletalMesh):
            LIB.save_asset(p)
            try:
                skeleton = a.get_editor_property("skeleton")
            except Exception:
                pass
        elif isinstance(a, u.Skeleton):
            skeleton = a
    if skeleton is not None:
        LIB.save_asset(skeleton.get_path_name())
    mesh = u.load_asset(dest + "/%s.%s" % (base, base))
    if mesh is not None:
        b = mesh.get_bounds()
        print("BOUNDS_%s extent=(%.2f,%.2f,%.2f) height=%.2f" %
              (base, b.box_extent.x, b.box_extent.y, b.box_extent.z, b.box_extent.z * 2))
    return skeleton


def _import_clips(base, skeleton):
    dest = "/Game/Actor/%s/SkeletalMeshes" % base
    for fbx, sfx in CLIPS:
        src = _CLIP_DIR / fbx
        if not src.exists():
            continue
        name = base + sfx
        options = u.FbxImportUI()
        options.automated_import_should_detect_type = False
        options.import_mesh = False
        options.import_as_skeletal = True
        options.mesh_type_to_import = u.FBXImportType.FBXIT_ANIMATION
        options.original_import_type = u.FBXImportType.FBXIT_ANIMATION
        options.import_animations = True
        options.skeleton = skeleton
        task = u.AssetImportTask()
        task.filename = str(src)
        task.destination_path = dest
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.save = True
        task.options = options
        task.factory = u.FbxFactory()
        TOOLS.import_asset_tasks([task])
        for p in task.imported_object_paths:
            a = u.load_asset(p)
            if a is not None and isinstance(a, u.AnimSequence):
                LIB.save_asset(p)
    print("CLIPS_%s done" % base)


def main():
    for base, fbx in CHARACTERS:
        _delete_folder("/Game/Actor/" + base)
        src = _CHAR_DIR / fbx
        if not src.exists():
            print("MISSING_FBX", src)
            continue
        skeleton = _import_mesh(base, src)
        if skeleton is None:
            print("NO_SKELETON", base)
            continue
        _import_clips(base, skeleton)
    print("AVIAN_REIMPORT_DONE")


if __name__ == "__main__":
    try:
        main()
    finally:
        u.SystemLibrary.execute_console_command(None, "quit")
