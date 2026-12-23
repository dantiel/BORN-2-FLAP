"""Re-import the underscore-normalized strafe/jog clips for the two characters
whose skeletons use the 'FBX for Unity' underscore convention (John, 65 bones)
instead of the 'FBX with skin' colon convention. Isis (24-bone custom rig)
cannot take Mixamo clips at all, so it is skipped here.

Source: SourceAssets/Mixamo/Clips_Underscore/*.fbx  (mixamorig: -> mixamorig_)
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_HERE = Path(__file__).resolve()
_PROJECT = _HERE.parents[1]

CHARACTERS = ['SK_John', 'SK_Isis']

CLIPS = [
    ('StrafeLeft.fbx',        'StrafeLeft'),
    ('JogStrafeLeft.fbx',     'JogStrafeLeft'),
    ('JogStrafeRight.fbx',    'JogStrafeRight'),
    ('JogForwardDiagonal.fbx','JogDiag'),
]

_SOURCE_DIRS = [
    _PROJECT / 'SourceAssets/Mixamo/Clips_Underscore',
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
            u.log_warning('import_avatar_underscore: no skeleton for %s' % char)
            continue

        dest = '/Game/Actor/%s/SkeletalMeshes' % char
        for fbx_name, suffix in CLIPS:
            src = _find_fbx(fbx_name)
            if not src:
                u.log_warning('import_avatar_underscore: missing FBX %s' % fbx_name)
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

            seq_pkg = None
            for p in task.imported_object_paths:
                a = u.load_asset(p)
                if a is not None and isinstance(a, u.AnimSequence):
                    seq_pkg = p.rsplit('.', 1)[0]
                    break
            if seq_pkg is None:
                u.log_warning('import_avatar_underscore: %s/%s FAILED' % (char, suffix))
                continue
            if seq_pkg != dest + '/' + asset_name:
                if LIB.does_asset_exist(dest + '/' + asset_name):
                    try:
                        LIB.delete_asset(seq_pkg)
                    except Exception:
                        pass
                    seq_pkg = dest + '/' + asset_name
                else:
                    try:
                        LIB.rename_asset(seq_pkg, dest + '/' + asset_name)
                        seq_pkg = dest + '/' + asset_name
                    except Exception:
                        pass
            seq = u.load_asset(seq_pkg)
            if seq is not None and isinstance(seq, u.AnimSequence):
                LIB.save_asset(seq_pkg)
                total += 1

        u.log('import_avatar_underscore: %s done' % char)

    print('UNDERSCORE_DONE clips=%d' % total)


if __name__ == '__main__':
    import_clips()