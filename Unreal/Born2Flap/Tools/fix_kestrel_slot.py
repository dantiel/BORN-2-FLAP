"""Bake M_KestrelFuselage into SM_KestrelFuselage slot 0 (reliable save)."""
import json
import unreal as u
from pathlib import Path

ela = u.EditorAssetLibrary
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / ".setup"
OUT.mkdir(exist_ok=True)
report = {}

mesh_path = "/Game/Birds/SM_KestrelFuselage"
mat_path = "/Game/Birds/M_KestrelFuselage"

mesh = u.load_asset(mesh_path)
mat = u.load_asset(mat_path)

report["before"] = str(mesh.get_material(0).get_path_name()) if mesh.get_material(0) else None
report["material_class"] = mat.get_class().get_name() if mat else None

# Mark dirty + set material + propagate to render data + save by object.
mesh.modify()
mesh.set_material(0, mat)
try:
    mesh.post_edit_change()
except Exception as e:
    report["post_edit_change"] = str(e)

saved = ela.save_loaded_asset(mesh)
report["saved"] = saved

# Read back to confirm persistence.
mesh2 = u.load_asset(mesh_path)
report["after_reload"] = str(mesh2.get_material(0).get_path_name()) if mesh2.get_material(0) else None

(OUT / "kestrel-slot-fix.json").write_text(json.dumps(report, indent=2))
u.log("KESTREL_SLOT_FIX " + json.dumps(report))
