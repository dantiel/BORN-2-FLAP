"""Sanitize SK_Isis.glb (v2 — effective-centroid pivots + render-invariance check).

The queen skeleton's bone translations are the mangled FBX round-trip
(cm values mislabeled as meters: calves at 42 m). This script:

1) Computes per-joint effective centroids from the skin weights
   (bone without own geometry inherits the mean of its children's centroids).
   Joint pivot = midpoint between own effective centroid and the parent's
   effective centroid (root = own centroid; geometry-less end bones keep
   authored/100).
2) Rewrites the node translations to clean pivots (Y-up meters), scales to 1,
   keeps rotations (animations are rotation-only and stay valid).
3) Adjusts the skin's inverseBindMatrices so the rendered mesh is identical:
   IBM_new = (G_new^-1 * G_old) * IBM_old.
4) Verifies render invariance numerically on sampled vertices.
5) Keeps the 8 baked Mixamo clips untouched.
"""
import json
import math
import random
import struct

SRC = "V:/BORN 2 FLAP/Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb"


def load_glb(path):
    data = open(path, "rb").read()
    off = 12
    chunks = {}
    while off < len(data):
        clen, ctype = struct.unpack_from("<II", data, off)
        off += 8
        chunks[ctype] = data[off:off + clen]
        off += clen
    return json.loads(chunks[0x4E4F534A].decode()), bytearray(chunks.get(0x004E4942, b""))


def write_glb(js, binb, path):
    jsb = json.dumps(js, separators=(",", ":")).encode("utf-8")
    if len(jsb) % 4:
        jsb += b" " * (4 - len(jsb) % 4)
    if len(binb) % 4:
        binb += b"\x00" * (4 - len(binb) % 4)
    total = 12 + 8 + len(jsb) + 8 + len(binb)
    out = struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(jsb), 0x4E4F534A) + jsb
    out += struct.pack("<II", len(binb), 0x004E4942) + binb
    open(path, "wb").write(out)


def accessor_data(js, bin_, acc_idx):
    acc = js["accessors"][acc_idx]
    bv = js["bufferViews"][acc["bufferView"]]
    base = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = bv.get("byteStride")
    ct = acc["componentType"]
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[acc["type"]]
    fmt = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}[ct]
    n = acc["count"]
    step = stride if stride else ncomp * struct.calcsize(fmt)
    out = []
    for k in range(n):
        out.append(struct.unpack_from("<%d%s" % (ncomp, fmt), bin_, base + k * step))
    return out


def identity():
    m = [0.0] * 16
    m[0] = m[5] = m[10] = m[15] = 1.0
    return m


def transl(t):
    m = identity()
    m[12], m[13], m[14] = t[0], t[1], t[2]
    return m


def scale_mat(s):
    m = identity()
    m[0], m[5], m[10] = s[0], s[1], s[2]
    return m


def rot(q):
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w)
    if n > 1e-12:
        x, y, z, w = x / n, y / n, z / n, w / n
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    m = identity()
    m[0] = 1 - 2 * (yy + zz)
    m[1] = 2 * (xy + wz)
    m[2] = 2 * (xz - wy)
    m[4] = 2 * (xy - wz)
    m[5] = 1 - 2 * (xx + zz)
    m[6] = 2 * (yz + wx)
    m[8] = 2 * (xz + wy)
    m[9] = 2 * (yz - wx)
    m[10] = 1 - 2 * (xx + yy)
    return m


def mul4(a, b):
    r = [0.0] * 16
    for col in range(4):
        for row in range(4):
            s = 0.0
            for k in range(4):
                s += a[k * 4 + row] * b[col * 4 + k]
            r[col * 4 + row] = s
    return r


def inv4(m):
    """Inverse of a rigid (rotation/scale + translation) 4x4, column-major."""
    # 3x3 linear part L (column-major indexing: L[col][row])
    L = [[m[col * 4 + row] for row in range(3)] for col in range(3)]
    t = [m[12], m[13], m[14]]
    det = (L[0][0] * (L[1][1] * L[2][2] - L[1][2] * L[2][1])
           - L[0][1] * (L[1][0] * L[2][2] - L[1][2] * L[2][0])
           + L[0][2] * (L[1][0] * L[2][1] - L[1][1] * L[2][0]))
    if abs(det) < 1e-15:
        raise RuntimeError("singular matrix")
    inv_det = 1.0 / det
    # adjugate (transpose of cofactor matrix)
    Linv = [[0.0] * 3 for _ in range(3)]
    Linv[0][0] = (L[1][1] * L[2][2] - L[1][2] * L[2][1]) * inv_det
    Linv[0][1] = (L[0][2] * L[2][1] - L[0][1] * L[2][2]) * inv_det
    Linv[0][2] = (L[0][1] * L[1][2] - L[0][2] * L[1][1]) * inv_det
    Linv[1][0] = (L[1][2] * L[2][0] - L[1][0] * L[2][2]) * inv_det
    Linv[1][1] = (L[0][0] * L[2][2] - L[0][2] * L[2][0]) * inv_det
    Linv[1][2] = (L[0][2] * L[1][0] - L[0][0] * L[1][2]) * inv_det
    Linv[2][0] = (L[1][0] * L[2][1] - L[1][1] * L[2][0]) * inv_det
    Linv[2][1] = (L[0][1] * L[2][0] - L[0][0] * L[2][1]) * inv_det
    Linv[2][2] = (L[0][0] * L[1][1] - L[0][1] * L[1][0]) * inv_det
    # -Linv * t
    nt = [-(Linv[0][0] * t[0] + Linv[0][1] * t[1] + Linv[0][2] * t[2]),
          -(Linv[1][0] * t[0] + Linv[1][1] * t[1] + Linv[1][2] * t[2]),
          -(Linv[2][0] * t[0] + Linv[2][1] * t[1] + Linv[2][2] * t[2])]
    out = [0.0] * 16
    for col in range(3):
        for row in range(3):
            out[col * 4 + row] = Linv[col][row]
    out[12], out[13], out[14] = nt
    out[15] = 1.0
    return out


def transform_point(m, p):
    x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]
    y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]
    z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]
    return (x, y, z)


def main():
    js, bin_ = load_glb(SRC)
    nodes = js["nodes"]
    skin = js["skins"][0]
    joints = skin["joints"]
    ibms_old = accessor_data(js, bin_, skin["inverseBindMatrices"])

    parent = {}
    children = {}
    for p, n in enumerate(nodes):
        for c in n.get("children", []):
            parent[c] = p
            children.setdefault(p, []).append(c)

    def node_global(nidx):
        chain = []
        cur = nidx
        while cur is not None:
            chain.append(cur)
            cur = parent.get(cur)
        chain.reverse()
        M = identity()
        for nid in chain:
            n = nodes[nid]
            T = n.get("translation", [0, 0, 0])
            R = n.get("rotation", [0, 0, 0, 1])
            S = n.get("scale", [1, 1, 1])
            M = mul4(M, transl(T))
            M = mul4(M, rot(R))
            M = mul4(M, scale_mat(S))
        return M

    # 1) centroids from mesh skin weights (dominant weight)
    centroids = {}
    counts = {}
    for mesh in js.get("meshes", []):
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs or "JOINTS_0" not in attrs:
                continue
            pos = accessor_data(js, bin_, attrs["POSITION"])
            jnt = accessor_data(js, bin_, attrs["JOINTS_0"])
            wgt = accessor_data(js, bin_, attrs["WEIGHTS_0"])
            for v in range(len(pos)):
                best_j, best_w = -1, -1.0
                for k in range(4):
                    if wgt[v][k] > best_w:
                        best_w = wgt[v][k]
                        best_j = jnt[v][k]
                if best_j < 0 or best_j >= len(joints) or best_w <= 0:
                    continue
                bone = joints[best_j]
                c = centroids.setdefault(bone, [0.0, 0.0, 0.0])
                c[0] += pos[v][0] * best_w
                c[1] += pos[v][1] * best_w
                c[2] += pos[v][2] * best_w
                counts[bone] = counts.get(bone, 0.0) + best_w
    for b, c in centroids.items():
        w = counts[b]
        if w > 1e-9:
            c[0] /= w
            c[1] /= w
            c[2] /= w

    # 2) effective centroids: inherit from children when own geometry missing
    eff = {b: list(centroids[b]) for b in centroids}
    for b in joints:
        if b in eff:
            continue
        kids = [k for k in children.get(b, []) if k in eff]
        if kids:
            e = [0.0, 0.0, 0.0]
            for k in kids:
                e[0] += eff[k][0]
                e[1] += eff[k][1]
                e[2] += eff[k][2]
            n = len(kids)
            eff[b] = [e[0] / n, e[1] / n, e[2] / n]

    # 3) pivots: midpoint between own effective centroid and parent's
    pivots = {}
    for b in joints:
        if b in eff and parent.get(b) in eff:
            pc = eff[parent[b]]
            pivots[b] = [(eff[b][0] + pc[0]) / 2,
                         (eff[b][1] + pc[1]) / 2,
                         (eff[b][2] + pc[2]) / 2]
        elif b in eff:
            pivots[b] = list(eff[b])
        else:
            pivots[b] = None

    old_globals = {b: node_global(b) for b in joints}

    # 4) new local translations
    for b in joints:
        if pivots[b] is not None:
            pv = pivots[b]
            if parent.get(b) in pivots and pivots[parent[b]] is not None:
                pp = pivots[parent[b]]
                nodes[b]["translation"] = [round(pv[0] - pp[0], 6),
                                           round(pv[1] - pp[1], 6),
                                           round(pv[2] - pp[2], 6)]
            else:
                nodes[b]["translation"] = [round(pv[0], 6), round(pv[1], 6), round(pv[2], 6)]
        else:
            t = nodes[b].get("translation", [0, 0, 0])
            nodes[b]["translation"] = [round(t[0] * 0.01, 6),
                                       round(t[1] * 0.01, 6),
                                       round(t[2] * 0.01, 6)]
        nodes[b].pop("scale", None)

    armature_idx = next(i for i, n in enumerate(nodes) if n.get("name") == "Armature")
    nodes[armature_idx]["scale"] = [1.0, 1.0, 1.0]

    # 5) adjust IBMs in place
    new_globals = {b: node_global(b) for b in joints}
    ibm_acc = js["accessors"][skin["inverseBindMatrices"]]
    ibm_bv = js["bufferViews"][ibm_acc["bufferView"]]
    ibm_base = ibm_bv.get("byteOffset", 0) + ibm_acc.get("byteOffset", 0)
    ibm_new_list = []
    for k, b in enumerate(joints):
        M = mul4(inv4(new_globals[b]), old_globals[b])
        ibm_new = [0.0] * 16
        for col in range(4):
            for row in range(4):
                s = 0.0
                for kk in range(4):
                    s += M[kk * 4 + row] * ibms_old[k][col * 4 + kk]
                ibm_new[col * 4 + row] = s
        ibm_new_list.append(ibm_new)
        struct.pack_into("<16f", bin_, ibm_base + k * 64, *ibm_new)

    # 6) verify render invariance on sampled vertices
    random.seed(7)
    max_delta = 0.0
    checked = 0
    for mesh in js.get("meshes", []):
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs or "JOINTS_0" not in attrs:
                continue
            pos = accessor_data(js, bin_, attrs["POSITION"])
            jnt = accessor_data(js, bin_, attrs["JOINTS_0"])
            wgt = accessor_data(js, bin_, attrs["WEIGHTS_0"])
            for v in random.sample(range(len(pos)), min(2000, len(pos))):
                new_p = [0.0, 0.0, 0.0]
                old_p = [0.0, 0.0, 0.0]
                for k in range(4):
                    w = wgt[v][k]
                    if w <= 0:
                        continue
                    j = jnt[v][k]
                    if j >= len(joints):
                        continue
                    b = joints[j]
                    gm_new = mul4(new_globals[b], ibm_new_list[joints.index(b)])
                    gm_old = mul4(old_globals[b], ibms_old[joints.index(b)])
                    pn = transform_point(gm_new, pos[v])
                    po = transform_point(gm_old, pos[v])
                    for ax in range(3):
                        new_p[ax] += pn[ax] * w
                        old_p[ax] += po[ax] * w
                d = math.sqrt(sum((new_p[ax] - old_p[ax]) ** 2 for ax in range(3)))
                max_delta = max(max_delta, d)
                checked += 1
    print("render invariance: %d verts, max delta = %.6f m" % (checked, max_delta))

    write_glb(js, bin_, SRC)
    print("sanitized %s" % SRC)
    for b in joints:
        print("  %-24s T=%s" % (nodes[b].get("name"),
                                [round(x, 4) for x in nodes[b].get("translation", [])]))


if __name__ == "__main__":
    main()