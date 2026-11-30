import json, os, subprocess, sys

REPO = "dantiel/BORN-2-FLAP"
TAG = "dlc"
SERVER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..",
                      "build-current", "DLCServer")
WORLDS = ["Murex", "NeonAbyss", "Ravenstonefield", "Yunsha"]


def token():
    inp = "protocol=https\nhost=github.com\nusername=dantiel\n\n"
    out = subprocess.run(["git", "credential", "fill"], input=inp,
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        if line.startswith("password="):
            return line[len("password="):]
    raise SystemExit("no github token")


def main():
    tok = token()
    auth = ["-H", "Authorization: token " + tok,
            "-H", "User-Agent: born2flap-release",
            "-H", "Accept: application/vnd.github+json"]

    # Resolve the release's upload endpoint (reuse existing, or create).
    out = subprocess.run(["curl.exe", "-s"] + auth +
                         ["https://api.github.com/repos/%s/releases/tags/%s" % (REPO, TAG)],
                         capture_output=True, text=True).stdout
    rel = json.loads(out) if out.strip() else None
    if not (rel and "upload_url" in rel):
        body = json.dumps({
            "tag_name": TAG,
            "name": "BORN 2 FLAP \u2014 World DLC",
            "body": "Per-world DLC packages (<World>.b2f-world) for the in-game downloader. "
                    "Each is a classic UE .pak carrying one world's full /Game/<World> dir. "
                    "The catalogue DLCManifest.json ships here too and points at the paks.",
            "prerelease": True,
        })
        out = subprocess.run(["curl.exe", "-s", "-X", "POST"] + auth +
                             ["-H", "Content-Type: application/json", "-d", body,
                              "https://api.github.com/repos/%s/releases" % REPO],
                             capture_output=True, text=True).stdout
        rel = json.loads(out)
        if "upload_url" not in rel:
            raise SystemExit("release create failed: " + out[:2000])
    upload = rel["upload_url"].split("{")[0]
    print("release id %s" % rel["id"], flush=True)

    existing = {a["name"] for a in rel.get("assets", [])}

    # Upload paks (and the manifest if missing) using bare filenames via cwd
    # to dodge the space in "BORN 2 FLAP".
    for name in [w + ".b2f-world" for w in WORLDS] + ["DLCManifest.json"]:
        if name in existing:
            print("already present, skip " + name, flush=True)
            continue
        path = os.path.join(SERVER, name)
        if not os.path.exists(path):
            print("skip missing " + name, flush=True)
            continue
        sz = os.path.getsize(path)
        print("uploading %s (%.1f MB) ..." % (name, sz / 1e6), flush=True)
        r = subprocess.run(["curl.exe", "-s", "-L", "-X", "POST"] + auth +
                           ["-H", "Content-Type: application/octet-stream",
                            "--data-binary", "@" + name, "%s?name=%s" % (upload, name)],
                           cwd=SERVER, capture_output=True, text=True)
        if "browser_download_url" in r.stdout:
            print("  ok " + name, flush=True)
        else:
            print("  FAIL " + name + ": " + r.stdout[:400], flush=True)
            sys.exit(1)

    print("DLC live at https://github.com/%s/releases/tag/%s" % (REPO, TAG), flush=True)


if __name__ == "__main__":
    main()