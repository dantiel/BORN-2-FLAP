"""Re-import Isis from the now-fixed SK_Isis.glb (root scale 1.0). Cleans both
the empty SK_Isis folder and the stray SK_Isis_fixed folder from the prior run."""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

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


def main():
    _delete_folder("/Game/Actor/SK_Isis")
    _delete_folder("/Game/Actor/SK_Isis_fixed")
    src = _PROJECT / "SourceAssets/Mixamo/Characters/SK_Isis.glb"
    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = "/Game/Actor"
    task.destination_name = "SK_Isis"
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])
    print("ISIS_REIMPORT imported=%d" % len(task.imported_object_paths))
    for p in LIB.list_assets("/Game/Actor/SK_Isis/SkeletalMeshes",
                             recursive=False, include_folder=False):
        a = u.load_asset(p)
        if a is not None and isinstance(a, u.SkeletalMesh):
            b = a.get_bounds()
            print("ISIS_BOUNDS extent=(%.2f,%.2f,%.2f) height=%.2f" %
                  (b.box_extent.x, b.box_extent.y, b.box_extent.z, b.box_extent.z * 2))
    throw = u.load_asset("/Game/Actor/SK_Isis/SkeletalMeshes/SK_IsisThrow.SK_IsisThrow")
    print("ISIS_THROW", "OK len=%.3f" % throw.get_play_length() if throw and isinstance(throw, u.AnimSequence) else "MISSING")
    print("ISIS_REIMPORT_DONE")


if __name__ == "__main__":
    try:
        main()
    finally:
        u.SystemLibrary.execute_console_command(None, "quit")
