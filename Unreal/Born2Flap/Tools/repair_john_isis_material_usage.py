"""Repair the saved skeletal shader permutation for John/Isis materials.

The Dec-1 GLB re-import (reimport_john_isis.py) recreated John's
Material_001/002/003 and Isis's Material_0 as MaterialInstanceConstant objects
without a skeletal-mesh usage flag. The editor preview auto-enables this usage
in memory (hiding the defect), but the cooked Android/Windows build drops the
skeletal shader permutation and the characters render grey/textureless.

The `used_with_skeletal_mesh` flag lives on UMaterial. John/Isis materials are
MaterialInstanceConstant, so the flag is set on each instance's parent UMaterial.
"""
import json
from pathlib import Path
import unreal as u

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / '.setup/character-repair'

MATERIALS = [
    ('SK_John', 'Material_001'),
    ('SK_John', 'Material_002'),
    ('SK_John', 'Material_003'),
    ('SK_Isis', 'Material_0'),
]

report = {}
for base, name in MATERIALS:
    key = '%s/%s' % (base, name)
    path = '/Game/Actor/%s/Materials/%s' % (base, name)
    mat = u.load_asset(path)
    if mat is None:
        report[key] = {'error': 'load failed'}
        continue

    # The usage flag lives on UMaterial. MaterialInstanceConstant inherits it
    # from its parent; set it there.
    target = mat
    parent_path = None
    if isinstance(mat, u.MaterialInstanceConstant):
        try:
            target = mat.get_editor_property('parent')
        except Exception:
            try:
                target = mat.parent
            except Exception:
                target = None
        if target is not None:
            parent_path = target.get_path_name()
    if target is None:
        report[key] = {'error': 'no parent material'}
        continue

    before = target.get_editor_property('used_with_skeletal_mesh')
    target.set_editor_property('used_with_skeletal_mesh', True)
    errors = u.MaterialEditingLibrary.recompile_material(target)
    if errors:
        report[key] = {'error': 'shader errors', 'details': list(errors)}
        continue
    assert u.EditorAssetLibrary.save_loaded_asset(target, only_if_is_dirty=False)
    report[key] = {
        'instance_path': path,
        'parent': parent_path,
        'previous_skeletal_usage': before,
        'skeletal_usage': True,
        'shader_errors': list(errors or []),
    }

(OUT / 'john-isis-materials.json').write_text(json.dumps(report, indent=2))
u.log('JOHN_ISIS_MATERIALS_REPAIRED ' + json.dumps(report))
