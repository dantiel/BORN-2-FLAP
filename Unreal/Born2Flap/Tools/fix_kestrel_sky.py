"""Fix Kestrel texture + author mobile sky.

GROUND TRUTH: M_KestrelFuselage/M_KestrelTail already have all usage flags true.
The bug is SM_KestrelFuselage slot 0 == WorldGridMaterial (editor default grid).
"""
import json
from pathlib import Path
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
assets = u.AssetToolsHelpers.get_asset_tools()

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / ".setup"
OUT.mkdir(exist_ok=True)
BIRDS = "/Game/Birds"
report = {}


def node(m, kind, **props):
    n = lib.create_material_expression(m, getattr(u, "MaterialExpression" + kind))
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n


def output(n, prop, pin=""):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, "MP_" + prop)), "output failed " + prop


def fix_mesh_slot(mesh_path, mat_path):
    mesh = u.load_asset(mesh_path)
    entry = {"mesh": mesh_path}
    if mesh is None:
        entry["error"] = "load failed"
        return entry
    before = str(mesh.get_material(0).get_path_name()) if mesh.get_material(0) else None
    mat = u.load_asset(mat_path)
    if mat is None:
        entry["error"] = "material load failed " + mat_path
        return entry
    mesh.set_material(0, mat)
    saved = ela.save_asset(mesh_path)
    entry["slot0_before"] = before
    entry["slot0_after"] = str(mesh.get_material(0).get_path_name())
    entry["saved"] = saved
    u.log("KESTREL_SKY_FIX mesh=%s before=%s after=%s saved=%s" % (mesh_path, before, entry["slot0_after"], saved))
    return entry


report["fuselage_slot"] = fix_mesh_slot(BIRDS + "/SM_KestrelFuselage", BIRDS + "/M_KestrelFuselage")
report["tail_slot"] = fix_mesh_slot(BIRDS + "/SM_KestrelTail", BIRDS + "/M_KestrelTail")


def build_sky():
    path = BIRDS + "/M_MobileSky"
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        "M_MobileSky", BIRDS, u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property("blend_mode", u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("two_sided", True)
    def wire(a, b, pin, output=""):
        assert lib.connect_material_expressions(a, output, b, pin), "connect failed"

    zenith = node(m, "VectorParameter", parameter_name="SkyZenith",
                  default_value=u.LinearColor(0.10, 0.34, 0.82, 1.0))
    horizon = node(m, "VectorParameter", parameter_name="SkyHorizon",
                   default_value=u.LinearColor(0.62, 0.78, 0.94, 1.0))
    camvec = node(m, "CameraVectorWS")                        # world-space view dir
    mask = node(m, "ComponentMask", r=False, g=False, b=True)  # Z == up
    sat = node(m, "Saturate")                                  # -1..1 -> 0..1
    lerp = node(m, "LinearInterpolate")
    wire(camvec, mask, "")
    wire(mask, sat, "")
    wire(horizon, lerp, "A")
    wire(zenith, lerp, "B")
    wire(sat, lerp, "Alpha")
    output(lerp, "EMISSIVE_COLOR")
    errors = lib.recompile_material(m)
    saved = ela.save_asset(path)
    u.log("KESTREL_SKY_FIX sky=%s saved=%s errors=%s" % (path, saved, list(errors or [])))
    return {"path": path, "saved": saved, "shader_errors": list(errors or [])}


try:
    report["sky"] = build_sky()
except Exception as e:
    report["sky"] = {"error": str(e)}

names = [a for a in dir(u) if a.startswith("MaterialExpression")]
report["expr_gradient_candidates"] = [n for n in names if any(k in n for k in (
    "CameraVector", "WorldPosition", "VertexNormal", "LinearInterpolate", "ComponentMask",
    "Saturate", "Transform", "VectorParameter", "Constant3Vector"))]

(OUT / "kestrel-sky-fix.json").write_text(json.dumps(report, indent=2))
u.log("KESTREL_SKY_FIX_REPORT " + json.dumps(report))