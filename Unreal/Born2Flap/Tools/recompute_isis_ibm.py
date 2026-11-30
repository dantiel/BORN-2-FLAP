"""Recompute Isis's inverseBindMatrices from the (meters) node transforms.

Queen's original IBM was authored with an Armature scale of 0.01, so the IBM
matrices carry a scale of 100. UE's glTF importer propagates that scale into
the reference-pose LOCAL transforms of the non-root bones, making them 100x
too big (Spine 961 cm instead of 9.6 cm). Recomputing the IBM as the plain
inverse of the meters bind-pose globals (scale 1.0) removes the stray 100.

Node translations are already meters, rotations are the bind quaternions,
scale is 1.0 everywhere. This is pure Python (no UE).
"""
import json, math, struct
from pathlib import Path

CUR = "SourceAssets/Mixamo/Characters/SK_Isis.glb"


def load_glb(path):
    data = Path(path).read_bytes()
    off = 12
    chunks = {}
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off); off += 8
        chunks[ctype] = data[off:off+clen]; off += clen
    return json.loads(chunks[0x4E4F534A].decode()), bytearray(chunks[0x004E4942])


def q2m(q):
    x, y, z, w = q
    n = math.sqrt(x*x + y*y + z*z + w*w)
    if n > 1e-12:
        x, y, z, w = x/n, y/n, z/n, w/n
    xx, yy, zz = x*x, y*y, z*z
    xy, xz, yz, wx, wy, wz = x*y, x*z, y*z, w*x, w*y, w*z
    # column-major 4x4 (rotation part)
    return [
        [1-2*(yy+zz), 2*(xy+wz), 2*(xz-wy), 0],
        [2*(xy-wz), 1-2*(xx+zz), 2*(yz+wx), 0],
        [2*(xz+wy), 2*(yz-wx), 1-2*(xx+yy), 0],
        [0, 0, 0, 1],
    ]


def t2m(t):
    m = [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]
    m[3][0], m[3][1], m[3][2] = t[0], t[1], t[2]
    return m


def s2m(s):
    return [[s[0],0,0,0],[0,s[1],0,0],[0,0,s[2],0],[0,0,0,1]]


def mul(a, b):
    # column-major: result[c][r] = sum_k a[k][r] * b[c][k]
    r = [[0.0]*4 for _ in range(4)]
    for c in range(4):
        for row in range(4):
            s = 0.0
            for k in range(4):
                s += a[k][row] * b[c][k]
            r[c][row] = s
    return r


def invert(m):
    # m is column-major 4x4; m[c][r]
    M = [[m[c][r] for c in range(4)] for r in range(4)]  # row-major
    n = 4
    A = [M[i][:] + [1.0 if i == j else 0.0 for j in range(n)] for i in range(n)]
    for i in range(n):
        piv = i
        for j in range(i+1, n):
            if abs(A[j][i]) > abs(A[piv][i]):
                piv = j
        A[i], A[piv] = A[piv], A[i]
        pv = A[i][i]
        if abs(pv) < 1e-14:
            raise ValueError("singular matrix")
        for j in range(2*n):
            A[i][j] /= pv
        for j in range(n):
            if j != i:
                f = A[j][i]
                for k in range(2*n):
                    A[j][k] -= f * A[i][k]
    inv = [A[i][n:] for i in range(n)]  # row-major
    return [[inv[r][c] for r in range(4)] for c in range(4)]  # back to column-major


def main():
    js, binb = load_glb(CUR)
    nodes = js["nodes"]

    # parent map
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get("children", []):
            parent[c] = i
    roots = set()
    for s in js.get("scenes", []):
        roots.update(s.get("nodes", []))

    # local matrices
    local_m = {}
    for i, n in enumerate(nodes):
        t = n.get("translation", [0, 0, 0])
        r = n.get("rotation", [0, 0, 0, 1])
        s = n.get("scale", [1, 1, 1])
        m = mul(t2m(t), mul(q2m(r), s2m(s)))
        local_m[i] = m

    # global matrices (top-down)
    global_m = {}
    def compute(i):
        if i in global_m:
            return global_m[i]
        if i in parent:
            p = compute(parent[i])
        else:
            p = [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]
        g = mul(p, local_m[i])
        global_m[i] = g
        return g
    for r in roots:
        compute(r)
    # ensure all nodes computed (some may be orphans)
    for i in range(len(nodes)):
        compute(i)

    # skin joints order
    joints = js["skins"][0]["joints"]
    ibm_acc_idx = js["skins"][0]["inverseBindMatrices"]
    acc = js["accessors"][ibm_acc_idx]
    bv = js["bufferViews"][acc["bufferView"]]
    base = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)

    # build 24 inverse matrices, column-major, 16 floats each
    for k, jidx in enumerate(joints):
        inv = invert(global_m[jidx])
        floats = []
        for c in range(4):
            for r in range(4):
                floats.append(inv[c][r])
        off = base + k * 64
        binb[off:off+64] = struct.pack("<16f", *floats)

    # rebuild GLB
    jsb = json.dumps(js, separators=(",", ":")).encode("utf-8")
    if len(jsb) % 4:
        jsb += b" " * (4 - len(jsb) % 4)
    b = bytes(binb)
    if len(b) % 4:
        b += b"\x00" * (4 - len(b) % 4)
    total = 12 + 8 + len(jsb) + 8 + len(b)
    out = struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(jsb), 0x4E4F534A) + jsb
    out += struct.pack("<II", len(b), 0x004E4942) + b
    Path(CUR).write_bytes(out)
    print("Recomputed IBM for %d joints at offset %d; wrote %s" % (len(joints), base, CUR))


if __name__ == "__main__":
    main()
