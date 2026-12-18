"""Definitive fix for John/Isis textureless characters (PC + Android).

Root cause (verified):
  The Dec-1 GLB re-import (reimport_john_isis.py / unify_john_isis.py) replaced
  John's Material_001/002/003 and Isis's Material_0 with
  MaterialInstanceConstant objects whose parent is the engine read-only
  Substrate master /InterchangeAssets/gltf/Substrate/M_GLTF.  That master has
  used_with_skeletal_mesh == false, so the cooked build (and editor after a
  fresh load) drops the skeletal shader permutation -> grey/textureless.

Fix:
  1. Duplicate the engine M_GLTF master into the project as a plain UMaterial
     (/Game/Actor/Materials/M_GLTF_Skeletal).
  2. Enable used_with_skeletal_mesh on the duplicate.
  3. Re-point every John/Isis MaterialInstanceConstant's parent to the
     duplicate (texture parameter overrides are preserved: the duplicate keeps
     the same parameter names as M_GLTF).
  4. Save + recompile.

Run (editor closed):
  UnrealEditor-Cmd Born2Flap.uproject -run=pythonscript
      -script=".../fix_john_isis_materials.py" -unattended -nop4 -nosplash -stdout -NoVerifyGC
"""
import json
from pathlib import Path
import unreal as u

OUT = Path(r'V:/BORN 2 FLAP/.setup/character-repair/john-isis-fix.json')
OUT.parent.mkdir(parents=True, exist_ok=True)

MATERIALS = [
    ('SK_John', 'Material_001'),
    ('SK_John', 'Material_002'),
    ('SK_John', 'Material_003'),
    ('SK_Isis', 'Material_0'),
]

ENGINE_MASTER = '/InterchangeAssets/gltf/Substrate/M_GLTF'
PROJECT_MASTER = '/Game/Actor/Materials/M_GLTF_Skeletal'

report = {}


def flush():
    OUT.write_text(json.dumps(report, indent=2, default=str))


def dup_master():
    if u.EditorAssetLibrary.does_asset_exist(PROJECT_MASTER):
        m = u.load_asset(PROJECT_MASTER)
        if isinstance(m, u.Material):
            return m
        # exists but wrong type -> drop
        u.EditorAssetLibrary.delete_asset(PROJECT_MASTER)

    tools = u.AssetToolsHelpers.get_asset_tools()
    # C++ signature: DuplicateAsset(AssetName:str, PackagePath:str, OriginalObject:UObject)
    src = u.load_asset(ENGINE_MASTER)
    if src is None:
        report['dup'] = 'FAILED (could not load engine master %s)' % ENGINE_MASTER
        return None
    dup = tools.duplicate_asset('M_GLTF_Skeletal', '/Game/Actor/Materials', src)
    if dup is None:
        report['dup'] = 'FAILED (duplicate returned None)'
        return None
    u.EditorAssetLibrary.save_loaded_asset(dup, only_if_is_dirty=False)
    return dup


def main():
    master = dup_master()
    if master is None:
        flush()
        return

    report['master'] = {
        'path': master.get_path_name(),
        'type': master.get_class().get_name(),
    }
    master.set_editor_property('used_with_skeletal_mesh', True)
    report['master']['used_with_skeletal_mesh'] = True
    errs = u.MaterialEditingLibrary.recompile_material(master)
    report['master']['shader_errors'] = list(errs or [])
    u.EditorAssetLibrary.save_loaded_asset(master, only_if_is_dirty=False)
    flush()

    for base, name in MATERIALS:
        key = '%s/%s' % (base, name)
        path = '/Game/Actor/%s/Materials/%s' % (base, name)
        rec = {'path': path}
        mat = u.load_asset(path)
        if mat is None:
            rec['error'] = 'load failed'
            report[key] = rec
            flush()
            continue
        if not isinstance(mat, u.MaterialInstanceConstant):
            rec['error'] = 'not MaterialInstanceConstant: %s' % mat.get_class().get_name()
            report[key] = rec
            flush()
            continue

        old_parent = None
        try:
            old_parent = mat.get_editor_property('parent')
        except Exception:
            try:
                old_parent = mat.parent
            except Exception:
                old_parent = None
        rec['old_parent'] = old_parent.get_path_name() if old_parent else None

        mat.set_editor_property('parent', master)
        u.EditorAssetLibrary.save_loaded_asset(mat, only_if_is_dirty=False)
        rec['new_parent'] = master.get_path_name()
        rec['saved'] = True
        report[key] = rec
        flush()

    report['status'] = 'DONE'
    flush()


if __name__ == '__main__':
    try:
        main()
    except Exception as e:
        report['status'] = 'ERR: %s' % str(e)[:400]
        flush()
        raise
    finally:
        u.SystemLibrary.execute_console_command(None, 'quit')