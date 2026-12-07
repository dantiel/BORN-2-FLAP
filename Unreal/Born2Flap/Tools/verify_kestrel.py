"""Verify kestrel material/mesh/texture state on disk (ground truth)."""
import json
import unreal as u
from pathlib import Path

ela = u.EditorAssetLibrary
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / ".setup"
OUT.mkdir(exist_ok=True)
report = {}

mesh = u.load_asset("/Game/Birds/SM_KestrelFuselage")
if mesh:
    slots = []
    for i in range(4):
        try:
            m = mesh.get_material(i)
            slots.append(str(m.get_path_name()) if m else None)
        except Exception as e:
            slots.append("ERR:" + str(e))
    report["mesh"] = {"slots": slots}

for mat_path in ("/Game/Birds/M_KestrelFuselage", "/Game/Birds/M_KestrelTail"):
    m = u.load_asset(mat_path)
    if m:
        name = mat_path.rsplit("/", 1)[-1]
        d = {"class": m.get_class().get_name()}
        for prop in ("used_with_static_mesh", "used_with_skeletal_mesh", "used_with_nanite",
                     "used_with_instanced_static_meshes", "used_with_spline_meshes"):
            try:
                d[prop] = m.get_editor_property(prop)
            except Exception as e:
                d[prop] = "ERR:" + str(e)
        try:
            d["blend_mode"] = str(m.get_editor_property("blend_mode"))
        except Exception:
            pass
        try:
            d["shading_model"] = str(m.get_editor_property("shading_model"))
        except Exception:
            pass
        report[name] = d

for tex_path in ("/Game/Birds/T_KestrelFuselage_BaseColor",
                 "/Game/Birds/T_KestrelFuselage_Normal",
                 "/Game/Birds/T_KestrelFuselage_Roughness",
                 "/Game/Birds/T_KestrelTail"):
    t = u.load_asset(tex_path)
    if t:
        name = tex_path.rsplit("/", 1)[-1]
        d = {}
        for prop in ("compression_settings", "srgb", "max_texture_size", "never_stream"):
            try:
                d[prop] = str(t.get_editor_property(prop))
            except Exception as e:
                d[prop] = "ERR:" + str(e)
        report[name] = d

(OUT / "kestrel-verify.json").write_text(json.dumps(report, indent=2))
u.log("KESTREL_VERIFY " + json.dumps(report))
