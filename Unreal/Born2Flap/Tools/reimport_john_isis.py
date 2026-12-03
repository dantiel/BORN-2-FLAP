"""Re-import John and Isis the SAME way as the 8 working Mixamo pilots:
GLB mesh + skeleton (no baked animation), then retarget the shared FBX clips.

This replaces the broken baked-animation GLBs (fix_glb_ue_space.py output)
that produce the twisted poses, with the proven FBX-retarget pipeline.
"""
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_PROJECT = Path(__file__).resolve().parents[1]
_CLIP_DIR = _PROJECT / 'SourceAssets/Mixamo/Clips_Colon'

# (asset base, source GLB, clip name prefix)
CHARACTERS = [
    ('SK_John', 'V:/BORN 2 FLAP/Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb'),
    ('SK_Isis', 'V:/BORN 2 FLAP/Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb'),
]

CLIPS = [
    ('Idle.fbx',          'Idle'),
    ('Walk.fbx',          'Walk'),
    ('Run.fbx',           'Run'),
    ('Throw.fbx',         'Throw'),
    ('Catch.fbx',         'Catch'),
    ('Standing.fbx',      'Standing'),
    ('StrafeRight.fbx',   'StrafeRight'),
    ('WalkBackward.fbx',  'WalkBackward'),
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
    dest = '/Game/Actor/%s' % base
    _delete_folder(dest)
    u.SystemLibrary.collect_garbage()
    if LIB.does_directory_exist(dest):
        raise RuntimeError('folder %s still exists after delete' % dest)

    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = '/Game/Actor'
    task.destination_name = base
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])

    mesh_path = None
    skeleton_path = None
    if LIB.does_directory_exist(dest):
        for p in LIB.list_assets(dest, recursive=True, include_folder=False):
            a = u.load_asset(p)
            if a is None:
                continue
            if isinstance(a, u.SkeletalMesh) and mesh_path is None:
                mesh_path = p
                LIB.save_asset(p)
                try:
                    skel = a.get_editor_property('skeleton')
                    if skel is not None:
                        skeleton_path = skel.get_path_name()
                except Exception:
                    pass
            elif isinstance(a, u.Skeleton) and skeleton_path is None:
                skeleton_path = p

    if mesh_path is None:
        raise RuntimeError('no SkeletalMesh imported for %s' % base)

    print('MESH_%s=%s' % (base, mesh_path))
    print('SKELETON_%s=%s' % (base, skeleton_path))
    skeleton = u.load_asset(skeleton_path) if skeleton_path else None
    return skeleton, dest


def _import_clips(base, clip_prefix, skeleton, dest):
    dest_dir = dest + '/SkeletalMeshes'
    imported = []
    for fbx_name, suffix in CLIPS:
        src = _CLIP_DIR / fbx_name
        if not src.exists():
            u.log_warning('missing clip %s' % src)
            continue
        asset_name = clip_prefix + suffix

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
        task.destination_path = dest_dir
        task.destination_name = asset_name
        task.automated = True
        task.replace_existing = True
        task.save = True
        task.options = options
        task.factory = u.FbxFactory()

        TOOLS.import_asset_tasks([task])

        expected = dest_dir + '/' + asset_name
        seq_pkg = None
        for p in task.imported_object_paths:
            a = u.load_asset(p)
            if a is not None and isinstance(a, u.AnimSequence):
                seq_pkg = p.rsplit('.', 1)[0]
                break
        if seq_pkg is None:
            u.log_warning('%s produced no AnimSequence (%s)' % (asset_name, task.imported_object_paths))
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
                except Exception as e:
                    u.log_warning('rename %s -> %s failed: %s' % (seq_pkg, expected, e))
        seq = u.load_asset(seq_pkg)
        if seq is not None and isinstance(seq, u.AnimSequence):
            LIB.save_asset(seq_pkg)
            imported.append(asset_name)
    return imported


def main():
    for base, glb in CHARACTERS:
        try:
            skeleton, dest = _import_mesh(base, glb)
        except Exception as e:
            u.log_error('mesh import failed %s: %s' % (base, e))
            continue
        if skeleton is None:
            u.log_error('no skeleton for %s' % base)
            continue
        clips = _import_clips(base, base, skeleton, dest)
        print('CHARACTER_%s clips=%d' % (base, len(clips)))
    print('REIMPORT_JOHN_ISIS_DONE')


if __name__ == '__main__':
    main()
