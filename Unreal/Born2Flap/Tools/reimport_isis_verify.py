"""Re-import the fixed SK_Isis.glb and verify the skeleton is no longer garbled.

Run (editor closed, headless):
    "V:/UE_5.8/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "V:/BORN 2 FLAP/Unreal/Born2Flap/Born2Flap.uproject" -ExecutePythonScript="V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/reimport_isis_verify.py" -unattended -nop4 -nosplash -stdout -NoVerifyGC
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_PROJECT = Path(__file__).resolve().parent.parent
GLB = _PROJECT / 'SourceAssets/Mixamo/Characters/SK_Isis.glb'
OUT = _PROJECT / 'Tools/_isis_verify2.txt'
LINES = []


def log(s):
    LINES.append(str(s))
    print(s)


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


def _transform_str(t):
    # try several APIs for translation/scale
    out = []
    for attr in ('translation', 'get_translation', 'scale3d', 'get_scale3d'):
        try:
            v = getattr(t, attr)
            if callable(v):
                v = v()
            out.append("%s=%s" % (attr, [round(float(x), 3) for x in v]))
        except Exception:
            pass
    return " ".join(out)


def main():
    if not GLB.exists():
        log('ISIS_MISSING_GLB %s' % GLB)
        return
    log('=== ISIS: delete + re-import fixed GLB ===')
    _delete_folder('/Game/Actor/SK_Isis')

    task = u.AssetImportTask()
    task.filename = str(GLB)
    task.destination_path = '/Game/Actor'
    task.destination_name = 'SK_Isis'
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])
    imported = list(task.imported_object_paths)
    log('ISIS_IMPORTED %d assets' % len(imported))

    for p in imported:
        a = u.load_asset(p)
        if a is None:
            continue
        if isinstance(a, u.SkeletalMesh):
            b = a.get_bounds()
            log('ISIS_MESH height_cm=%.1f origin=(%.2f,%.2f,%.2f)' % (
                b.box_extent.z * 2.0, b.origin.x, b.origin.y, b.origin.z))
        elif isinstance(a, u.Skeleton):
            log('ISIS_SKELETON_ASSET %s' % a.get_name())
        elif isinstance(a, u.AnimSequence):
            log('ISIS_ANIM %s %.2fs' % (a.get_name(), a.get_editor_property('sequence_length')))

    # Skeleton reference pose sanity check.
    sk = u.load_asset('/Game/Actor/SK_Isis/SkeletalMeshes/SK_Isis_Skeleton.SK_Isis_Skeleton')
    if sk is None:
        sk = u.load_asset('/Game/Actor/SK_Isis/SkeletalMeshes/SK_Isis_Skeleton')
    if sk is not None:
        try:
            pose = sk.get_reference_pose()
            names = pose.get_bone_names()
            log('ISIS_BONE_COUNT %d' % len(names))
            for nm in ('mixamorig_Hips', 'mixamorig_LeftFoot', 'mixamorig_LeftLeg', 'mixamorig_Head'):
                if nm in names:
                    try:
                        t = pose.get_ref_bone_pose(nm)
                        log('ISIS_BONE %s %s' % (nm, _transform_str(t)))
                    except Exception as e:
                        log('ISIS_BONE %s ERR %s' % (nm, e))
        except Exception as e:
            log('ISIS_REF_POSE_ERR %s' % e)
    else:
        log('ISIS_SKELETON_NOT_FOUND')

    log('REIMPORT_ISIS_VERIFY_DONE')


if __name__ == '__main__':
    try:
        main()
    except Exception as e:
        log('ISIS_FATAL %s' % e)
    finally:
        try:
            OUT.write_text('\n'.join(LINES) + '\n')
        except Exception:
            pass
        u.SystemLibrary.execute_console_command(None, 'quit')