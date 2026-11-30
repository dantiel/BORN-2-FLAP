"""Fetch the Atlantean modular set (Greek/Egyptian/organic) into Saved/YunshaSource.

One-time network step; ordinary map generation uses retained imports. Reads the
Sketchfab OAuth token from .setup/sketchfab.token (gitignored). Downloads the
single-file GLB (fallback: gltf zip, then source archive) for each of the 13
chosen models and records author + license into a sidecar manifest for
attribution compliance.

Run:  python Tools/fetch_yunsha_atlantean.py
"""
import json
import os
import urllib.request
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
# The shared .setup scaffolding lives one level above the Unreal project dir
# (i.e. at V:/BORN 2 FLAP/.setup).
TOKEN_FILE = PROJECT.parents[1] / ".setup" / "sketchfab.token"
DEST = PROJECT / "Saved" / "YunshaSource"

# slug -> Sketchfab model uid (matching the user's curated Atlantean list)
MODELS = [
    ("greek_wall",        "dfca0499f3ea421d8fa513cf7e691001"),
    ("spiral_column",     "78388af8b6d64214abfed81ccdce3260"),
    ("columns_library",   "c0393908ae8243bfac1ae331e6156cb1"),
    ("forum_mosaic",      "655127f543214ce49a1308cec5a6cc62"),
    ("arch_temple",       "38b5572e58fb40fca8c0d38f8e1192c5"),
    ("cornice",           "d86bd4dcdcbf427e888cc6a0c1d75db5"),
    ("icarus",            "1631f23da8ba4762a941c177cd81eeca"),
    ("hermes",            "a334f79862e34fb98ae5f7b4e2910f76"),
    ("carved_door",       "396d615c7e734b19843f384b638c13ea"),
    ("arch_lowpoly",      "743422dda7db46a081dcd48ae503da6c"),
    ("stone_arch",        "b808c07996554359bb512effc0decf44"),
    ("ornate_roof",       "d8c705ab83ad49b087b50e030b3d1c24"),
    ("greek_altar",       "a95da6a647c246e7a6f3b51ec11904b4"),
]


def token():
    if os.environ.get("SKETCHFAB_TOKEN"):
        return os.environ["SKETCHFAB_TOKEN"]
    if TOKEN_FILE.exists():
        return TOKEN_FILE.read_text(encoding="utf-8").strip()
    raise SystemExit("Missing Sketchfab token: set SKETCHFAB_TOKEN or .setup/sketchfab.token")


def get(url, hdrs):
    req = urllib.request.Request(url, headers=hdrs)
    with urllib.request.urlopen(req, timeout=90) as r:
        return r.status, r.read()


def get_json(url, hdrs):
    st, body = get(url, hdrs)
    return st, json.loads(body.decode("utf-8", "replace"))


def main():
    DEST.mkdir(parents=True, exist_ok=True)
    hdrs = {"Authorization": "Token " + token()}
    manifest = {}
    for slug, uid in MODELS:
        # fresh download URL each time (they expire in ~5 min)
        st, dd = get_json(f"https://api.sketchfab.com/v3/models/{uid}/download", hdrs)
        assert st == 200, (slug, uid, st, dd)
        # prefer glb (single file) -> gltf (zip) -> source archive
        chosen = None
        for kind in ("glb", "gltf", "source"):
            v = dd.get(kind)
            if isinstance(v, dict) and v.get("url"):
                chosen = (kind, v["url"], v.get("size"))
                break
        assert chosen, (slug, "no downloadable format")
        kind, url, size = chosen
        ext = "glb" if kind == "glb" else ("zip" if kind in ("gltf", "source") else "bin")
        out = DEST / f"{slug}.{ext}"
        print(f"[{slug}] {kind} {size//1024}KB -> {out.name}", flush=True)
        # S3 presigned URLs reject a conflicting Authorization header; fetch the
        # file body anonymously.
        st, body = get(url, {})
        assert st == 200, (slug, "download", st)
        out.write_bytes(body)
        # record attribution
        _, meta = get_json(f"https://api.sketchfab.com/v3/models/{uid}", hdrs)
        lic = (meta.get("license") or {}).get("label", "?")
        author = (meta.get("user") or {}).get("displayName") or (meta.get("user") or {}).get("username") or "?"
        manifest[slug] = {
            "uid": uid,
            "source": f"https://sketchfab.com/3d-models/{slug}-{uid}",
            "author": author,
            "license": lic,
            "format": kind,
            "file": out.name,
            "bytes": len(body),
        }
    (DEST / "atlantean_manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print("YUNSHA_ATLANTEAN_SOURCES_READY", len(manifest), "assets")


if __name__ == "__main__":
    main()