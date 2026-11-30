"""Restructure SK_Isis.glb to match SK_Founder's layout: mesh node and
skeleton root become SEPARATE scene roots (no shared "Armature" wrapper).

The shared wrapper is what makes UE's glTF importer read the child bones
100x too big (reference pose LOCAL = authored cm * 100). Founder has
AvatarMesh and mixamorig:Hips as independent roots with bones in meters and
imports correctly. This mirrors that layout:
  - scenes[0].nodes = [24 (char1/mesh), 23 (Hips/skeleton)]
  - Armature (25) children cleared (node kept so indices/joints stay valid)
Node translations are already meters; IBM already encodes the meters bind
pose, so no other change is needed.
"""
import struct
from pathlib import Path

CUR = "SourceAssets/Mixamo/Characters/SK_Isis.glb"


def main():
    data = Path(CUR).read_bytes()
    off = 12
    chunks = {}
    order = []
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off); off += 8
        chunks[ctype] = data[off:off+clen]; off += clen
        order.append((ctype, clen))

    import json
    js = json.loads(chunks[0x4E4F534A].decode())

    # detach Armature's children
    for n in js["nodes"]:
        if n.get("name") == "Armature":
            print("Armature children before:", n.get("children"))
            n["children"] = []
    # scene roots -> char1 (mesh) + Hips (skeleton)
    js["scenes"][0]["nodes"] = [24, 23]
    print("scene roots ->", js["scenes"][0]["nodes"])

    jsb = json.dumps(js, separators=(",", ":")).encode("utf-8")
    if len(jsb) % 4:
        jsb += b" " * (4 - len(jsb) % 4)
    chunks[0x4E4F534A] = jsb

    b = chunks[0x004E4942]
    if len(b) % 4:
        b += b"\x00" * (4 - len(b) % 4)

    total = 12 + 8 + len(jsb) + 8 + len(b)
    out = struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(jsb), 0x4E4F534A) + jsb
    out += struct.pack("<II", len(b), 0x004E4942) + b
    Path(CUR).write_bytes(out)
    print("Wrote", CUR)


if __name__ == "__main__":
    main()
