"""Ingest Megascans/Fab scan exports -> downscaled project-convention PBR texture set.

Why this exists
---------------
Megascans ships 8K source sets (albedo + normal + roughness + displacement +
AO) that are 150-400 MB each and are license-bound: you may USE them in your
shipped game but NOT redistribute the raw source. We therefore keep the 8K
originals OUT of the repo (local Quixel Bridge / Fab cache) and commit only
the DOWNSCALED final set + a manifest.json recording provenance.

The output matches the convention already used by asphalt / concrete /
rocky_meadow (see create_world_textures.py + world_surface.py):

    Saved/WorldTextureSource/<name>/{Diffuse,nor_dx,Rough}.png   (DirectX normal)
    Saved/WorldTextureSource/<name>/manifest.json

Usage
-----
    python prepare_scan_assets.py --src "D:/Megascans/.../AssetName" --name sandstone
    python prepare_scan_assets.py --src ... --name sandstone --size 4096 --opengl-normal

Discovery is keyword-driven and resolution-aware (picks the highest-res
candidate), so it tolerates the various Fab/Quixel Bridge export layouts.
"""
from __future__ import annotations

import argparse
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]  # Unreal/Born2Flap
OUT = ROOT / "Saved" / "WorldTextureSource"

DEFAULT_SIZE = 2048

# Keyword conventions across Fab / Quixel Bridge / Megascans exports.
ALBEDO = ("albedo", "basecolor", "base_color", "diffuse", "diff")
NORMAL = ("normal", "nrm", "bump")
ROUGH = ("roughness", "rough")
# Anything that must never be mistaken for a base/normal/rough map.
EXCLUDE = ("displacement", "disp", "height", "ao", "ambient", "opacity",
           "specular", "gloss", "cavity", "curvature", "mask", "translucency",
           "fuzz", "thickness", "sss", "bent", "id", "idmap")


def _candidates(root: Path, keywords, exclude=EXCLUDE):
    """Every .png/.jpg/.tga under root whose stem matches a keyword and none of exclude."""
    found = []
    for p in sorted(root.rglob("*")):
        if p.suffix.lower() not in (".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff"):
            continue
        s = p.stem.lower()
        if any(k in s for k in keywords) and not any(e in s for e in exclude):
            found.append(p)
    return found


def _highest(paths):
    """Pick the candidate with the largest pixel area (open reads only the header)."""
    best, best_area = None, -1
    for p in paths:
        try:
            w, h = Image.open(p).size
        except Exception as e:  # pragma: no cover - unreadable candidate
            print(f"  skip unreadable {p}: {e}", file=sys.stderr)
            continue
        if w * h > best_area:
            best, best_area = p, w * h
    return best


def _discover(root: Path):
    """Return {Diffuse:path, Normal:path, Roughness:path} (highest-res each)."""
    out = {}
    for kind, keys in (("Diffuse", ALBEDO), ("Normal", NORMAL), ("Rough", ROUGH)):
        cands = _candidates(root, keys)
        if not cands:
            raise SystemExit(f"no {kind} map found under {root} (looked for {keys})")
        out[kind] = _highest(cands)
    return out


def _downscale(src: Path, size: int) -> Image.Image:
    return Image.open(src).convert("RGB").resize((size, size), Image.LANCZOS)


def _flip_normal_green(img: Image.Image) -> Image.Image:
    """OpenGL -> DirectX normal: invert the green channel."""
    import numpy as np
    a = np.asarray(img).copy()
    a[..., 1] = 255 - a[..., 1]
    return Image.fromarray(a)


def prepare(src: str, name: str, size: int, opengl_normal: bool):
    root = Path(src)
    if not root.is_dir():
        raise SystemExit(f"source dir not found: {root}")

    maps = _discover(root)
    dest = OUT / name
    dest.mkdir(parents=True, exist_ok=True)

    manifest = {
        "material": name,
        "license": "Quixel Megascans / Fab Standard License - use in shipped game only, do not redistribute raw source",
        "source_root": str(root.resolve()),
        "target_size": size,
        "prepared": datetime.now(timezone.utc).isoformat(),
        "maps": {},
    }

    for kind, src_p in maps.items():
        im = _downscale(src_p, size)
        if kind == "Rough":
            im = im.convert("L")
        if kind == "Normal" and opengl_normal:
            im = _flip_normal_green(im)
        out_name = "nor_dx.png" if kind == "Normal" else (kind + ".png")
        im.save(dest / out_name)
        w, h = Image.open(src_p).size
        manifest["maps"][kind] = {
            "source": str(src_p.resolve()),
            "orig_size": [w, h],
            "target_size": size,
            "normal_flipped": bool(kind == "Normal" and opengl_normal),
        }
        print(f"  {kind}: {src_p.name} ({w}x{h}) -> {out_name} ({size}x{size})")

    (dest / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"SCAN_PREP_READY {dest}")
    return dest


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--src", required=True, help="Megascans/Fab export folder (recursively searched)")
    ap.add_argument("--name", required=True, help="material name -> Saved/WorldTextureSource/<name>/")
    ap.add_argument("--size", type=int, default=DEFAULT_SIZE, help=f"target texture size (default {DEFAULT_SIZE})")
    ap.add_argument("--opengl-normal", action="store_true",
                    help="source normal is OpenGL (green-up); flip to DirectX")
    a = ap.parse_args()
    prepare(a.src, a.name, a.size, a.opengl_normal)


if __name__ == "__main__":
    main()
