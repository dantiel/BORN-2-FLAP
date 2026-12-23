"""Import the new strafe-left + jog side-step + jog diagonal FBX clips onto each
avatar character's OWN skeleton (mixamorig 65-bone, retargets 1:1 by bone name).

Produces /Game/Actor/{SK_X}/SkeletalMeshes/{SK_X}{StrafeLeft,JogStrafeLeft,
JogStrafeRight,JogDiag} so Avatar.cpp's LoadAnim() finds them alongside the
existing clips.

Run (editor closed, headless commandlet):
    UnrealEditor-Cmd Born2Flap.uproject -ExecutePythonScript="V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/import_avatar_strafe_jog.py" -unattended -nop4 -nosplash -stdout
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_HERE = Path(__file__).resolve()
_PROJECT = _HERE.parents[1]

# Every on-foot pilot in AvatarPersons(), in load order. The FBX clips retarget
# onto each character's own mixamorig skeleton by bone name.
CHARACTERS = [
    'SK_John', 'SK_Erika', 'SK_Amy', 'SK_Michelle', 'SK_Sophie', 'SK_Kate',
    'SK_James', 'SK_Adam', 'SK_Brian', 'SK_Alex', 'SK_Isis',
    'SK_AvianWindM', 'SK_AvianWindF', 'SK_Anubis', 'SK_Canary', 'SK_ArabicGuy',
]

# FBX filename (inside the clip source dirs) -> asset-name suffix appended to
# the character prefix, matching the C++ LoadAnim(TEXT("<suffix>")) names.
CLIPS = [
    ('StrafeLeft.fbx',        'StrafeLeft'),
    ('JogStrafeLeft.fbx',     'JogStrafeLeft'),
    ('JogStrafeRight.fbx',    'JogStrafeRight'),
    ('JogForwardDiagonal.fbx','JogDiag'),
]

_SOURCE_DIRS = [
    _PROJECT / 'SourceAssets/Mixamo/Clips_Colon',
    _PROJECT / 'SourceAssets/Mixamo',
]


def _find_fbx(name):
    for d in _SOURCE_DIRS:
        if not d.exists():
            continue
        for f in d.rglob('*'):
            if f.is_file() and f.name.lower() == name.lower() and f.suffix.lower() == '.fbx':
                return f
    return None


def _skeleton_of(char):
    mesh_path = '/Game/Actor/%s/SkeletalMeshes/%s.%s' % (char, char, char)
    mesh = u.load_asset(mesh_path)
    if mesh and isinstance(mesh, u.SkeletalMesh):
        try:
            return mesh.get_editor_property('skeleton')
        except Exception:
            pass
    return None


def import_clips():
    total = 0
    for char in CHARACTERS:
        skeleton = _skeleton_of(char)
        if not skeleton or not isinstance(skeleton, u.Skeleton):
            u.log_warning('import_avatar_strafe_jog: no skeleton for %s' % char)
            continue

        dest = '/Game/Actor/%s/SkeletalMeshes' % char
        for fbx_name, suffix in CLIPS:
            src = _find_fbx(fbx_name)
            if not src:
                u.log_warning('import_avatar_strafe_jog: missing FBX %s' % fbx_name)
                continue

            asset_name = char + suffix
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
            task.destination_name = asset_name
            task.automated = True
            task.replace_existing = True
            task.save = True
            task.options = options
            task.factory = u.FbxFactory()

            TOOLS.import_asset_tasks([task])

            expected = dest + '/' + asset_name
            seq_pkg = None
            for p in task.imported_object_paths:
                a = u.load_asset(p)
                if a is not None and isinstance(a, u.AnimSequence):
                    seq_pkg = p.rsplit('.', 1)[0]
                    break
            if seq_pkg is None:
                u.log_warning('import_avatar_strafe_jog: %s/%s FAILED' % (char, suffix))
                continue
            if seq_pkg != expected:
                if LIB.does_asset_exist(expected):
                    try:
                        LIB.delete_asset(seq_pkg)
                    except Exception:
                        pass
                    seq_pkg = expected
                else:
                    try:
                        LIB.rename_asset(seq_pkg, expected)
                        seq_pkg = expected
                    except Exception:
                        pass
            seq = u.load_asset(seq_pkg)
            if seq is not None and isinstance(seq, u.AnimSequence):
                LIB.save_asset(seq_pkg)
                total += 1

        u.log('import_avatar_strafe_jog: %s done' % char)

    print('STRAFE_JOG_DONE clips=%d' % total)


if __name__ == '__main__':
    import_clips()
