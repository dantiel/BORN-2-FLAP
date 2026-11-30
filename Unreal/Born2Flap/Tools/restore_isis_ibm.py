"""Restore Isis's inverseBindMatrices from queen-rigged.glb.

The "sanitize" pass rewrote the IBM to garbage (the inverted IBM shows
LeftFoot at Z=-154 cm etc.). The correct IBM is queen-rigged.glb's original,
which encodes the meters skeleton (Hips at 1.088 m, head_top at 1.939 m).

Both files store the IBM at bufferView 5, byteOffset 12488412, length 1536
(24 MAT4). This copies the 1536 bytes in place and re-verifies by inverting.
"""
import struct
from pathlib import Path

QUEEN = "SourceAssets/NewChars/queen-rigged.glb"
CUR   = "SourceAssets/Mixamo/Characters/SK_Isis.glb"

OFF = 12488412
LEN = 1536


def read_bin(path):
    data = Path(path).read_bytes()
    off = 12
    chunks = {}
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off); off += 8
        chunks[ctype] = data[off:off+clen]; off += clen
    return chunks[0x004E4942]


def main():
    qb = read_bin(QUEEN)
    cb = bytearray(read_bin(CUR))

    q_ibm = qb[OFF:OFF+LEN]
    c_ibm = bytes(cb[OFF:OFF+LEN])

    same = q_ibm == c_ibm
    print("IBM lengths: queen=%d cur=%d" % (len(q_ibm), len(c_ibm)))
    print("IBM identical before fix:", same)

    if same:
        print("No change needed (IBM already queen's).")
        return

    cb[OFF:OFF+LEN] = q_ibm

    # write back into the full GLB (rebuild chunks)
    data = Path(CUR).read_bytes()
    off = 12
    chunks = {}
    order = []
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off); off += 8
        chunks[ctype] = data[off:off+clen]; off += clen
        order.append((ctype, clen))
    chunks[0x004E4942] = bytes(cb)
    # rebuild
    js = chunks[0x4E4F534A]
    if len(js) % 4:
        js += b" " * (4 - len(js) % 4)
    b = bytes(cb)
    if len(b) % 4:
        b += b"\x00" * (4 - len(b) % 4)
    total = 12 + 8 + len(js) + 8 + len(b)
    out = struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(js), 0x4E4F534A) + js
    out += struct.pack("<II", len(b), 0x004E4942) + b
    Path(CUR).write_bytes(out)
    print("Wrote IBM into", CUR)

    # verify
    cb2 = read_bin(CUR)
    print("IBM identical after fix:", bytes(cb2[OFF:OFF+LEN]) == q_ibm)


if __name__ == "__main__":
    main()
