"""Repair pass 2: fix Isis scale (re-import from scale-fixed GLB), John throw
(re-import from GLB whose Throw clip is baked), and the 'all avatars gray'
texture bug (set the SkeletalMesh usage flag on every material, which the
editor auto-heals but the game refuses without).

Run headless (editor closed):
    UnrealEditor-Cmd Born2Flap.uproject -ExecutePythonScript=".../Tools/repair_avatars_v2.py" -unattended -nop4 -nosplash -stdout
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary
MEL = u.MaterialEditingLibrary

_PROJECT = Path(__file__).resolve().parent.parent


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


def _import_glb(src, dest_name, dest_path="/Game/Actor"):
    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = dest_path
    task.destination_name = dest_name
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])
    return list(task.imported_object_paths)


def _log_mesh_bounds(base):
    for p in LIB.list_assets("/Game/Actor/%s/SkeletalMeshes" % base,
                             recursive=False, include_folder=False):
        a = u.load_asset(p)
        if a is not None and isinstance(a, u.SkeletalMesh):
            b = a.get_bounds()
            print("BOUNDS_%s extent=(%.2f,%.2f,%.2f) height=%.2f" %
                  (base, b.box_extent.x, b.box_extent.y, b.box_extent.z, b.box_extent.z * 2))
            return


def fix_isis():
    print("=== ISIS: re-import scale-fixed GLB ===")
    src = _PROJECT / "SourceAssets/Mixamo/Characters/SK_Isis_fixed.glb"
    if not src.exists():
        print("ISIS_FIXED_GLB_MISSING", src)
        return
    _delete_folder("/Game/Actor/SK_Isis")
    imported = _import_glb(src, "SK_Isis")
    print("ISIS_IMPORTED %d assets" % len(imported))
    _log_mesh_bounds("SK_Isis")


def fix_john():
    print("=== JOHN: re-import GLB (Throw baked) ===")
    src = _PROJECT / "SourceAssets/Avatars/SK_Founder.glb"
    if not src.exists():
        print("JOHN_GLB_MISSING", src)
        return
    _delete_folder("/Game/Actor/SK_Founder")
    imported = _import_glb(src, "SK_Founder")
    print("JOHN_IMPORTED %d assets" % len(imported))
    # Confirm the Throw clip is regenerated.
    throw = u.load_asset("/Game/Actor/SK_Founder/SkeletalMeshes/SK_FounderThrow.SK_FounderThrow")
    print("JOHN_THROW", "OK len=%.3f" % throw.get_play_length() if throw and isinstance(throw, u.AnimSequence) else "MISSING")
    _log_mesh_bounds("SK_Founder")


def fix_usage_flags():
    print("=== MATERIALS: SkeletalMesh usage flag ===")
    checked = fixed = 0
    bases = LIB.list_assets("/Game/Actor", recursive=False, include_folder=True)
    for b in bases:
        mdir = b + "/Materials"
        if not LIB.does_directory_exist(mdir):
            continue
        for p in LIB.list_assets(mdir, recursive=False, include_folder=False):
            a = u.load_asset(p)
            checked += 1
            if a is None:
                continue
            try:
                a.set_editor_property("b_used_with_skeletal_mesh", True)
                # Some materials also need the morph-target flag (avian blendshapes).
                try:
                    a.set_editor_property("b_used_with_morph_targets", True)
                except Exception:
                    pass
                LIB.save_asset(p)
                fixed += 1
            except Exception as e:
                print("USAGE_ERR %s %s" % (p, str(e).splitlines()[0]))
    print("USAGE_FLAGS checked=%d fixed=%d" % (checked, fixed))


def main():
    fix_isis()
    fix_john()
    fix_usage_flags()
    print("REPAIR_AVATARS_V2_DONE")


if __name__ == "__main__":
    try:
        main()
    finally:
        u.SystemLibrary.execute_console_command(None, "quit")
