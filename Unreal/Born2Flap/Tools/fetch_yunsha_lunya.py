"""Fetch the Lunya flora set (3 lotus + 2 reed Sketchfab models) into Saved/YunshaSource.

One-time network step; map generation uses retained imports. Reads the Sketchfab
token from .setup/sketchfab.token (gitignored). Downloads the single-file GLB for
each model and records author + license into a sidecar manifest.

Run:  python Tools/fetch_yunsha_lunya.py
"""
import json
import os
import urllib.request
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
REPO = PROJECT.parents[1]  # git root (holds .setup/)
TOKEN_FILE = REPO / ".setup" / "sketchfab.token"
DEST = PROJECT / "Saved" / "YunshaSource"

# slug -> Sketchfab model uid (user-curated Lunya lotus + reed replacements)
MODELS = [
    ("lotus_white_cluster", "5031bf4d95fc4080bf3a43eef6e6a61d"),   # ga-free-851-ancient-white-lotus-flower-clustertt
    ("lotus_flower",        "c6120596cbd14787a0db8f4e24f05c4e"),   # lotus-3d-model-free-download
    ("lotus_leaf_cluster",  "79024211401e4cf1a26f2ef8c71fe1be"),   # ga-free-351-small-lotus-leaf-cluster--tt
    ("reeds_low_poly",      "a8923e7b4fd44c2c9ba7f006fb952626"),   # reeds-low-poly
    ("reeds_wip_2",         "6bd00a49a643438f8d1c3ae98b81d66b"),   # reeds-wip-2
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
        st, dd = get_json(f"https://api.sketchfab.com/v3/models/{uid}/download", hdrs)
        assert st == 200, (slug, uid, st, dd)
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
        # S3 presigned URLs reject a conflicting Authorization header; fetch anonymously.
        st, body = get(url, {})
        assert st == 200, (slug, "download", st)
        out.write_bytes(body)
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
    (DEST / "lunya_manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print("YUNSHA_LUNYA_SOURCES_READY", len(manifest), "assets")


if __name__ == "__main__":
    main()
