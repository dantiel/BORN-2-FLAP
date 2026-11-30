"""Import the Arabic-guy (Biped -> mixamorig) pilot as a SkeletalMesh and
retarget the shared Mixamo locomotion clips onto his skeleton.

Source: C:\\Users\\d\\Downloads\\Arabic guy\\Arabic guy.fbx (FBX 7.7, uint64
node-record).  The FBX is pre-processed by Tools/fbx77_surgery.py, which (1)
removes the feet-level `AvatarRoot` null so `mixamorig:Hips` becomes the
skeleton root, and (2) renames every Biped bone to the shared `mixamorig:*`
namespace.  After that the Clips_Colon clip set retargets 1:1 by bone name —
the same mechanism used for the 8 Mixamo humans, Isis, Anubis and Avian-Wind.

Layout mirrors ABorn2FlapAvatar::LoadPerson:
    /Game/Actor/SK_ArabicGuy/SkeletalMeshes/SK_ArabicGuy.SK_ArabicGuy  <- mesh
    /Game/Actor/SK_ArabicGuy/SkeletalMeshes/SK_ArabicGuy{Idle,...}.    <- clips

Run (editor closed, headless commandlet):
    UnrealEditor-Cmd Born2Flap.uproject -ExecutePythonScript="V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/import_avatar_arabicguy.py" -unattended -nop4 -nosplash -stdout
"""
from pathlib import Path
import sys
import unreal as u

TOOLS = u.AssetToolsHelpers.get_asset_tools()
LIB = u.EditorAssetLibrary
MEL = u.MaterialEditingLibrary

_HERE = Path(__file__).resolve()
_PROJECT = _HERE.parents[1]
sys.path.insert(0, str(_HERE.parent))

BASE = 'SK_ArabicGuy'
SRC = _PROJECT / 'SourceAssets/NewChars/SK_ArabicGuy.fbx'
_CLIP_DIR = _PROJECT / 'SourceAssets/Mixamo/Clips_Colon'
_TEXTURES_DIR = _PROJECT / 'SourceAssets/NewChars/Textures'

CLIPS = [
    ('Idle.fbx',         'Idle'),
    ('Walk.fbx',         'Walk'),
    ('Run.fbx',          'Run'),
    ('Throw.fbx',        'Throw'),
    ('Catch.fbx',        'Catch'),
    ('Standing.fbx',     'Standing'),
    ('StrafeRight.fbx',  'StrafeRight'),
    ('WalkBackward.fbx', 'WalkBackward'),
]

# FBX material slot name -> colour texture file (relative to _TEXTURES_DIR).
# Slots without an entry (AvatarEyelashes) get a flat dark material.
SLOT_TEXTURE = {
    'AvatarBody':        'AvatarBodyMale_Color_1K.jpg',
    'AvatarHead':        'AvatarHeadMale_Color_1K.jpg',
    'AvatarLeftEyeball':  'AvatarEyes_Color_512.jpg',
    'AvatarRightEyeball': 'AvatarEyes_Color_512.jpg',
    'AvatarLeftCornea':   'AvatarLeftCornea_Color_512.jpg',
    'AvatarRightCornea':  'AvatarRightCornea_Color_512.jpg',
    'AvatarTeethLower':   'AvatarTeeth_Color_1K.jpg',
    'AvatarTeethUpper':   'AvatarTeeth_Color_1K.jpg',
    'glasses':            'glasses_01_Color_128.png',
    'hat':                'Ghutra_Color_1K.jpg',
    'outfit':             'Kandura_Artanish_Color_1K.jpg',
}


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


def _import_mesh(base, mesh_name, src):
    dest_dir = '/Game/Actor/%s/SkeletalMeshes' % base
    LIB.make_directory(dest_dir)

    options = u.FbxImportUI()
    options.automated_import_should_detect_type = False
    options.import_mesh = True
    options.import_as_skeletal = True
    options.mesh_type_to_import = u.FBXImportType.FBXIT_SKELETAL_MESH
    options.original_import_type = u.FBXImportType.FBXIT_SKELETAL_MESH
    options.import_animations = False
    # The FBX is authored in metres (UnitScaleFactor=100); UE imports it at
    # native scale unless told otherwise, so a 1.8-unit human would arrive as
    # 1.8 UE-units (cm).  Scale the whole import (geometry + skeleton) to the
    # ~180-unit cm frame the other avatars use.
    try:
        options.set_editor_property('import_uniform_scale', 100.0)
    except Exception as e:
        print('WARN set import_uniform_scale failed: %s' % e)

    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = dest_dir
    task.destination_name = mesh_name
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    task.factory = u.FbxFactory()

    TOOLS.import_asset_tasks([task])

    mesh_path = None
    skeleton = None
    for p in task.imported_object_paths:
        a = u.load_asset(p)
        if a is None:
            continue
        if isinstance(a, u.SkeletalMesh):
            mesh_path = p
            LIB.save_asset(p)
            try:
                skel = a.get_editor_property('skeleton')
                if skel is not None:
                    skeleton = skel
            except Exception:
                pass
        elif isinstance(a, u.Skeleton):
            skeleton = a
    if skeleton is not None:
        LIB.save_asset(skeleton.get_path_name())

    print('MESH_%s=%s' % (mesh_name, mesh_path))
    print('SKELETON_%s=%s' % (mesh_name, skeleton.get_path_name() if skeleton else None))
    return skeleton


def _import_clips(base, clip_prefix, skeleton):
    dest_dir = '/Game/Actor/%s/SkeletalMeshes' % base
    imported = []
    for fbx_name, suffix in CLIPS:
        src = _CLIP_DIR / fbx_name
        if not src.exists():
            print('SKIP (missing) %s' % src)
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
            print('WARN %s produced no AnimSequence (%s)' % (asset_name, task.imported_object_paths))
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
                    print('WARN rename %s -> %s failed: %s' % (seq_pkg, expected, e))
        seq = u.load_asset(seq_pkg)
        if seq is not None and isinstance(seq, u.AnimSequence):
            LIB.save_asset(seq_pkg)
            imported.append(asset_name)
    return imported


def _import_texture(src_file, tex_dir, is_srgb=True):
    if not src_file.exists():
        return None
    name = src_file.stem
    expected = tex_dir + '/' + name
    if LIB.does_asset_exist(expected):
        return u.load_asset(expected)
    factory = u.TextureFactory()
    try:
        factory.set_editor_property('no_alpha', True)
    except Exception:
        pass
    try:
        factory.set_editor_property('srgb', is_srgb)
    except Exception:
        pass
    task = u.AssetImportTask()
    task.filename = str(src_file)
    task.destination_path = tex_dir
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.factory = factory
    TOOLS.import_asset_tasks([task])
    return u.load_asset(expected)


def _make_color_material(mat_name, mat_dir, texture, is_dark=False):
    mat_path = mat_dir + '/' + mat_name
    mat = u.load_asset(mat_path) if LIB.does_asset_exist(mat_path) else None
    if mat is None:
        factory = u.MaterialFactoryNew()
        mat = TOOLS.create_asset(mat_name, mat_dir, u.Material, factory)
    if mat is None:
        return None
    if texture is not None:
        e = MEL.create_material_expression(mat, u.MaterialExpressionTextureSample, -400, 0)
        e.set_editor_property('texture', texture)
        MEL.connect_material_property(e, 'RGB', u.MaterialProperty.MP_BASE_COLOR)
    if is_dark:
        c = MEL.create_material_expression(mat, u.MaterialExpressionConstant3Vector, -400, -200)
        c.set_editor_property('constant', u.LinearColor(0.02, 0.02, 0.02, 1.0))
        MEL.connect_material_property(c, '', u.MaterialProperty.MP_BASE_COLOR)
    LIB.save_asset(mat_path)
    return mat


def _build_materials():
    tex_dir = '/Game/Actor/%s/Textures' % BASE
    mat_dir = '/Game/Actor/%s/Materials' % BASE
    LIB.make_directory(tex_dir)
    LIB.make_directory(mat_dir)

    # Import textures once (dedup by filename).
    tex_cache = {}
    for fn in set(SLOT_TEXTURE.values()):
        t = _import_texture(_TEXTURES_DIR / fn, tex_dir, is_srgb=True)
        tex_cache[fn] = t

    # Build one material per slot.
    mat_cache = {}
    for slot, fn in SLOT_TEXTURE.items():
        mat = _make_color_material(slot, mat_dir, tex_cache.get(fn))
        mat_cache[slot] = mat

    # Flat dark material for eyelashes.
    mat_cache['AvatarEyelashes'] = _make_color_material('AvatarEyelashes', mat_dir, None, is_dark=True)

    mesh = u.load_asset('/Game/Actor/%s/SkeletalMeshes/%s' % (BASE, BASE))
    if mesh is None or not isinstance(mesh, u.SkeletalMesh):
        print('WARN %s: mesh not found for material wiring' % BASE)
        return

    mats = mesh.get_editor_property('materials')
    wired = 0
    for i, sm in enumerate(mats):
        slot_name = str(sm.get_editor_property('material_slot_name'))
        target = mat_cache.get(slot_name)
        if target is None:
            print('MATS_%s slot[%d]=%s -> (no mapping)' % (BASE, i, slot_name))
            continue
        sm.set_editor_property('material_interface', target)
        mats[i] = sm
        wired += 1
        print('MATS_%s slot[%d]=%s -> wired' % (BASE, i, slot_name))
    mesh.set_editor_property('materials', mats)
    LIB.save_loaded_asset(mesh, only_if_is_dirty=False)
    print('MATS_%s wired=%d/%d' % (BASE, wired, len(mats)))


def main():
    _delete_folder('/Game/Actor/' + BASE)
    if not SRC.exists():
        print('ERROR missing source %s' % SRC)
        return
    skeleton = _import_mesh(BASE, BASE, SRC)
    if skeleton is None:
        print('ERROR %s has no skeleton' % BASE)
        return
    mesh = u.load_asset('/Game/Actor/%s/SkeletalMeshes/%s' % (BASE, BASE))
    if mesh is not None and isinstance(mesh, u.SkeletalMesh):
        b = mesh.get_bounds()
        ext = b.box_extent
        print('BOUNDS_%s extent=(%.1f, %.1f, %.1f) height=%.1f'
              % (BASE, ext.x, ext.y, ext.z, ext.z * 2.0))
    _build_materials()
    clips = _import_clips(BASE, BASE, skeleton)
    print('CHARACTER_%s clips=%d' % (BASE, len(clips)))
    print('IMPORT_ARABICGUY_DONE')


if __name__ == '__main__':
    main()