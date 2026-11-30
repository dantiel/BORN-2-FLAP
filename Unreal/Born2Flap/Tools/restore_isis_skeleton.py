"""Restore Isis: fix the garbled skeleton.

Root cause: the skeleton was mutated by a centroid-based "sanitize" that
rewrote bone node translations to WRONG meter values while leaving the
inverseBindMatrices (IBM) at queen-rigged.glb's original (authored for the
cm skeleton under an Armature scale of 0.01).

The correct transform is EXACTLY: Armature scale 0.01->1.0 AND divide every
bone translation by 100 (cm -> meters). This leaves every joint's global
transform bit-identical (1.0 * m == 0.01 * cm), so the IBM stays valid, while
the mesh node (child of Armature) now renders at its authored 196 cm instead
of 1.96 cm.

This script does ONLY the bone-translation fix (scale is already 1.0 in the
current file; IBM is already unchanged). Node order is identical between
queen-rigged.glb and SK_Isis.glb (same names, renamed), so mapping by index
0..23 is safe.
"""
import json, struct
from pathlib import Path

QUEEN = "SourceAssets/NewChars/queen-rigged.glb"
CUR   = "SourceAssets/Mixamo/Characters/SK_Isis.glb"
BACKUP = "SourceAssets/Mixamo/Characters/SK_Isis.garbled.glb"


def load(path):
    data = Path(path).read_bytes()
    off = 12
    chunks = {}
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off); off += 8
        chunks[ctype] = data[off:off+clen]; off += clen
    return json.loads(chunks[0x4E4F534A].decode()), chunks.get(0x004E4942, b"")


def write(path, js, binb):
    jsb = json.dumps(js, separators=(",", ":")).encode("utf-8")
    if len(jsb) % 4:
        jsb += b" " * (4 - len(jsb) % 4)
    if len(binb) % 4:
        binb += b"\x00" * (4 - len(binb) % 4)
    total = 12 + 8 + len(jsb) + 8 + len(binb)
    out = struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(jsb), 0x4E4F534A) + jsb
    out += struct.pack("<II", len(binb), 0x004E4942) + binb
    Path(path).write_bytes(out)


def main():
    js_q, _ = load(QUEEN)
    js_c, bin_c = load(CUR)

    # Safety backup of the garbled current file.
    Path(BACKUP).write_bytes(Path(CUR).read_bytes())
    print("backup ->", BACKUP)

    fixed = 0
    for i in range(24):  # nodes 0..23 are the 24 joints
        t = js_q["nodes"][i].get("translation")
        if t is None:
            print("  skip node %d %s (no translation)" % (i, js_c["nodes"][i].get("name")))
            continue
        new_t = [x / 100.0 for x in t]
        old_t = js_c["nodes"][i].get("translation")
        js_c["nodes"][i]["translation"] = new_t
        fixed += 1
        if abs((old_t[1] if old_t else 0) - new_t[1]) > 1e-3:
            print("  fix %-24s %s -> %s" % (js_c["nodes"][i].get("name"), [round(x,3) for x in old_t], [round(x,3) for x in new_t]))

    # confirm Armature scale is 1.0 and IBM untouched
    for n in js_c["nodes"]:
        if n.get("name") == "Armature":
            print("  Armature scale =", n.get("scale"))
    sk = js_c["skins"][0]
    print("  skin IBM accessor =", sk.get("inverseBindMatrices"), "(should be 6)")

    write(CUR, js_c, bin_c)
    print("FIXED %d bone translations; wrote %s" % (fixed, CUR))


if __name__ == "__main__":
    main()
