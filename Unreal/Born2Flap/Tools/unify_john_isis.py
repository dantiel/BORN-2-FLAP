"""Unified-pipeline repair for John/Isis/Founder (one headless commandlet run).

  1. SK_John (NEW): import the Founder GLB (full 65-bone mixamorig skeleton,
     cm scale, 1.96m geometry) as /Game/Actor/SK_John; delete the 13
     degenerate GLB-baked clips; import the 8 full-quality Clips_Underscore
     FBX clips onto SK_John_Skeleton.
  2. SK_Founder (statue reserve): replace its 13 degenerate baked clips with
     the same 8 Clips_Underscore retargets; keep mesh/skeleton/physics/mats.
  3. SK_Isis: replace her 8 degenerate baked clips with the 8 Clips_Underscore
     retargets onto her existing skeleton (the FBX tracks whose bones her
     24-bone skeleton lacks are dropped; arms/legs/spine animate fully).

Why Clips_Underscore: John/Isis skeletons come from glTF imports whose
`mixamorig:` bones are sanitised to `mixamorig_` — Clips_Underscore carries
exactly those names (root `mixamorig_Hips`), so the retarget is 1:1 by name,
the same mechanism import_avatar_fbx.py uses for the FBX roster.

Run (editor closed):
    UnrealEditor-Cmd Born2Flap.uproject -run=pythonscript
        -script=".../unify_john_isis.py" -unattended -nop4 -nosplash -stdout -NoVerifyGC
"""
import json
from pathlib import Path
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary

_HERE = Path(__file__).resolve()
_PROJECT = _HERE.parents[1]
_GLB_JOHN = _PROJECT / 'SourceAssets/Avatars/SK_John.glb'
_CLIP_DIR = _PROJECT / 'SourceAssets/Mixamo/Clips_Underscore'
OUT = r'V:/BORN 2 FLAP/_unify_report.json'
report = {}

CLIPS = [
    ('Idle.fbx', 'Idle'),
    ('Walk.fbx', 'Walk'),
    ('Run.fbx', 'Run'),
    ('Throw.fbx', 'Throw'),
    ('Catch.fbx', 'Catch'),
    ('Standing.fbx', 'Standing'),
    ('StrafeRight.fbx', 'StrafeRight'),
    ('WalkBackward.fbx', 'WalkBackward'),
]


def flush():
    with open(OUT, 'w', encoding='utf-8') as f:
        json.dump(report, f, indent=1, default=str)


def load_skel(base, skel_name):
    skel = u.load_asset('/Game/Actor/%s/SkeletalMeshes/%s.%s' % (base, skel_name, skel_name))
    return skel if isinstance(skel, u.Skeleton) else None


def delete_anims(folder, only_prefix=None):
    removed = []
    for a in LIB.list_assets(folder, recursive=False, include_folder=False):
        pkg = a.rsplit('.', 1)[0]
        name = pkg.rsplit('/', 1)[-1]
        if only_prefix and not name.startswith(only_prefix):
            continue
        obj = None
        try:
            obj = u.load_asset(a)
        except Exception:
            pass
        if obj is None or not isinstance(obj, u.AnimSequence):
            continue
        try:
            LIB.delete_asset(pkg)
            removed.append(name)
        except Exception:
            pass
    return removed


def delete_prefixed(folder, only_prefix):
    removed = []
    for a in LIB.list_assets(folder, recursive=False, include_folder=False):
        pkg = a.rsplit('.', 1)[0]
        name = pkg.rsplit('/', 1)[-1]
        if not name.startswith(only_prefix):
            continue
        try:
            LIB.delete_asset(pkg)
            removed.append(name)
        except Exception as e:
            removed.append('%s:ERR' % name)
    return removed


def import_clip(base, clip_prefix, skeleton, fbx_name, suffix):
    src = _CLIP_DIR / fbx_name
    if not src.exists():
        return 'MISSING_SRC'
    dest_dir = '/Game/Actor/%s/SkeletalMeshes' % base
    asset_name = clip_prefix + suffix
    expected = dest_dir + '/' + asset_name
    if LIB.does_asset_exist(expected):
        LIB.delete_asset(expected)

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

    seq_pkg = None
    for p in task.imported_object_paths:
        a = u.load_asset(p)
        if a is not None and isinstance(a, u.AnimSequence):
            seq_pkg = p.rsplit('.', 1)[0]
            break
    if seq_pkg is None:
        return 'NO_SEQ'
    if seq_pkg != expected:
        if LIB.does_asset_exist(expected):
            LIB.delete_asset(seq_pkg)
            seq_pkg = expected
        else:
            LIB.rename_asset(seq_pkg, expected)
    return 'OK'


def import_skjohn():
    report['skjohn'] = {'stage': 'glb-import'}
    flush()
    task = u.AssetImportTask()
    task.filename = str(_GLB_JOHN)
    task.destination_path = '/Game/Actor'
    task.destination_name = 'SK_John'
    task.automated = True
    task.replace_existing = True
    task.save = True
    TOOLS.import_asset_tasks([task])
    report['skjohn']['imported'] = len(task.imported_object_paths)
    flush()

    removed = delete_anims('/Game/Actor/SK_John/SkeletalMeshes')
    report['skjohn']['deleted_baked'] = removed
    flush()

    skel = load_skel('SK_John', 'SK_John_Skeleton')
    if skel is None:
        report['skjohn']['stage'] = 'NO_SKELETON'
        flush()
        return
    report['skjohn']['skeleton'] = skel.get_path_name()
    flush()
    results = {}
    for fbx_name, suffix in CLIPS:
        results[suffix] = import_clip('SK_John', 'SK_John', skel, fbx_name, suffix)
        report['skjohn']['clips'] = results
        flush()
    report['skjohn']['stage'] = 'done'


def refresh_founder():
    entry = {}
    report['founder'] = entry
    # Strays from the first GLB-import attempt (landed in SK_Founder's folder
    # because UE treats a known source file as a re-import into its original
    # location) — drop them before refreshing.
    entry['deleted_stray_skjohn'] = delete_anims(
        '/Game/Actor/SK_Founder/SkeletalMeshes', only_prefix='SK_John')
    # Also the stray mesh/skeleton/physics from that attempt (non-anim assets).
    entry['deleted_stray_skjohn_assets'] = delete_prefixed(
        '/Game/Actor/SK_Founder/SkeletalMeshes', 'SK_John')
    entry['deleted_baked'] = delete_anims('/Game/Actor/SK_Founder/SkeletalMeshes')
    flush()
    skel = load_skel('SK_Founder', 'SK_Founder_Skeleton')
    if skel is None:
        entry['stage'] = 'NO_SKELETON'
        flush()
        return
    entry['skeleton'] = skel.get_path_name()
    results = {}
    for fbx_name, suffix in CLIPS:
        results[suffix] = import_clip('SK_Founder', 'SK_Founder', skel, fbx_name, suffix)
        entry['clips'] = results
        flush()
    entry['stage'] = 'done'


def refresh_isis():
    entry = {}
    report['isis'] = entry
    entry['deleted_baked'] = delete_anims('/Game/Actor/SK_Isis/SkeletalMeshes')
    flush()
    skel = load_skel('SK_Isis', 'SK_Isis_Skeleton')
    if skel is None:
        entry['stage'] = 'NO_SKELETON'
        flush()
        return
    entry['skeleton'] = skel.get_path_name()
    results = {}
    for fbx_name, suffix in CLIPS:
        results[suffix] = import_clip('SK_Isis', 'SK_Isis', skel, fbx_name, suffix)
        entry['clips'] = results
        flush()
    entry['stage'] = 'done'


if __name__ == '__main__':
    try:
        import_skjohn()
        refresh_founder()
        refresh_isis()
        report['status'] = 'DONE'
        flush()
    except Exception as e:
        report['status'] = 'ERR: %s' % str(e)[:300]
        flush()
        raise
    finally:
        u.SystemLibrary.execute_console_command(None, 'quit')