"""Fix the Isis GLB scale: the scene root 'Armature' node carries scale 0.01
(a cm-authored skeleton inside a 1/100 root), which makes UE import the mesh
at ~1.96 cm tall. Setting the root scale to 1.0 restores ~196 cm at import.

Pure-python GLB surgery (JSON chunk rewrite, BIN chunk copied verbatim).
Writes SK_Isis_fixed.glb next to the source.
"""
import json
import struct
import shutil
from pathlib import Path

SRC = Path(r"V:/BORN 2 FLAP/Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb")
DST = Path(r"V:/BORN 2 FLAP/Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis_fixed.glb")

GLB_JSON = 0x4E4F534A
GLB_BIN = 0x004E4942


def parse(b):
    magic, ver, length = struct.unpack_from("<III", b, 0)
    assert magic == 0x46546C67, "not a GLB"
    off = 12
    chunks = []
    while off < length:
        clen, ctype = struct.unpack_from("<II", b, off)
        data = b[off + 8:off + 8 + clen]
        chunks.append((ctype, data))
        off += 8 + clen
    return chunks


def build(chunks):
    total = 12
    body = b""
    for ctype, data in chunks:
        pad = (-len(data)) % 4
        body += struct.pack("<II", len(data) + pad, ctype) + data + (b" " * pad)
        total += 8 + len(data) + pad
    return struct.pack("<III", 0x46546C67, 2, total) + body


def main():
    raw = SRC.read_bytes()
    chunks = parse(raw)
    out_chunks = []
    for ctype, data in chunks:
        if ctype == GLB_JSON:
            j = json.loads(data.decode("utf-8").rstrip())
            # find the scene root(s) and any node with a ~0.01 scale
            fixed = 0
            for node in j.get("nodes", []):
                sc = node.get("scale")
                if sc and all(abs(x - 0.01) < 1e-3 for x in sc):
                    node["scale"] = [1.0, 1.0, 1.0]
                    fixed += 1
                    print("fixed node scale:", node.get("name"), "-> [1,1,1]")
            print("nodes fixed:", fixed)
            new_data = json.dumps(j, separators=(",", ":")).encode("utf-8")
            out_chunks.append((GLB_JSON, new_data))
        else:
            out_chunks.append((ctype, data))
    DST.write_bytes(build(out_chunks))
    print("wrote", DST, DST.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
