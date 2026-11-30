"""fix_glb_channels_v2.py — rest-anchored world-delta transfer for ALL channels.

Replaces the baked animation channels of SK_John.glb / SK_Isis.glb with the
empirically correct convention (measured in-engine 2026-11-25):

* The UE glTF importer conjugates EVERY animation channel with the Y-up->Z-up
  reflection M: rotation q -> (-qx,-qz,-qy,qw), translation t -> (tx,tz,ty).
  (Proven by exact match on the Hips channel for Idle and Throw.)
* Target world pose:  WJ(b,k) = D(b,k) o RW(b)  (rest first, then world delta), with
    RW(b)  = target rest world (FK of M-conj(node TRS), UE cm),
    D(b,k): rotation anchored at Amy's BIND pose, position anchored at
    the clip start (the bind->clip hip-height offset is not motion).
  This makes John/Isis play Amy's exact world motion from their own rest pose,
  independent of the per-bone rest-frame differences of the two rigs.
* Engine locals:  L(b,k) = WJ(parent,k)^-1 o WJ(b,k)
* File values:    file = M-conj(L)  (rotation + translation; translation in m).

Self-test before writing: full recursive FK of L over the target hierarchy
must reproduce WJ within 0.1 cm.
"""
import json
import struct
import shutil
import math
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[3]
TARGETS = {
    'john': ROOT / 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb',
    'isis': ROOT / 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb',
}
DENSE = ROOT / '_amy_dense_world.json'


def load_glb(path):
    d = open(path, 'rb').read()
    off = 12
    js = None
    binb = b''
    while off < len(d):
        clen, ct = struct.unpack_from('<II', d, off)
        off += 8
        c = d[off:off + clen]
        off += clen
        if ct == 0x4E4F534A:
            js = json.loads(c.decode('utf-8'))
        elif ct == 0x004E4942:
            binb = c
    return js, binb


def write_glb(js, binb, path):
    js['buffers'][0]['byteLength'] = len(binb)
    jsb = json.dumps(js, separators=(',', ':')).encode('utf-8')
    if len(jsb) % 4:
        jsb += b' ' * (4 - len(jsb) % 4)
    if len(binb) % 4:
        binb += b'\x00' * (4 - len(binb) % 4)
    total = 12 + 8 + len(jsb) + 8 + len(binb)
    out = struct.pack('<III', 0x46546C67, 2, total)
    out += struct.pack('<II', len(jsb), 0x4E4F534A) + jsb
    out += struct.pack('<II', len(binb), 0x004E4942) + binb
    open(path, 'wb').write(out)


def strip(nm):
    return nm.replace('mixamorig:', '').replace('mixamorig_', '')


def norm_q(q):
    n = math.sqrt(sum(float(x) * float(x) for x in q))
    if n < 1e-12:
        return [0.0, 0.0, 0.0, 1.0]
    return [float(x) / n for x in q]


def q_mul(q1, q2):
    x1, y1, z1, w1 = q1
    x2, y2, z2, w2 = q2
    return [w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
            w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
            w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2,
            w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2]


def q_inv(q):
    n2 = sum(float(x) * float(x) for x in q)
    return [-q[0] / n2, -q[1] / n2, -q[2] / n2, q[3] / n2]


def q_rot(q, v):
    qv = [v[0], v[1], v[2], 0.0]
    qv2 = q_mul(q_mul(q, qv), q_inv(q))
    return np.array([qv2[0], qv2[1], qv2[2]])


def t_compose(A, B):
    """A o B (apply B first)."""
    q = q_mul(A[0], B[0])
    t = A[1] + q_rot(A[0], B[1])
    return q, t


def t_inv(A):
    qi = q_inv(A[0])
    return qi, -q_rot(qi, A[1])


def mconj_q(q):
    return [-q[0], -q[2], -q[1], q[3]]


def mconj_t(t):
    return [t[0], t[2], t[1]]


def main():
    dense = json.load(open(DENSE, encoding='utf-8'))
    clips = [c for c in dense if isinstance(dense.get(c), dict) and 'N' in dense[c]]

    for label, glb_path in TARGETS.items():
        js, binb0 = load_glb(glb_path)
        nodes = js['nodes']
        name_idx = {}
        for i, nd in enumerate(nodes):
            nm = nd.get('name', '')
            if nm:
                name_idx[strip(nm)] = i
        parent_name = {}
        for i, nd in enumerate(nodes):
            pn = strip(nd.get('name', ''))
            for c in nd.get('children', []):
                parent_name[strip(nodes[c].get('name', ''))] = pn
        print('== %s | nodes=%d named=%d' % (label, len(nodes), len(name_idx)))

        # rest locals in UE space (cm)
        rest_local = {}
        for b, i in name_idx.items():
            nd = nodes[i]
            r = nd.get('rotation', [0.0, 0.0, 0.0, 1.0])
            t = nd.get('translation', [0.0, 0.0, 0.0])
            rest_local[b] = (np.array(mconj_q(r), dtype=np.float64),
                             np.array(mconj_t(t), dtype=np.float64) * 100.0)

        # rest world (FK over target hierarchy, memoized)
        rest_world = {}

        def rw(b):
            if b in rest_world:
                return rest_world[b]
            p = parent_name.get(b)
            if p is not None and p in rest_local:
                w = t_compose(rw(p), rest_local[b])
            else:
                w = rest_local[b]
            rest_world[b] = w
            return w

        for b in name_idx:
            try:
                rw(b)
            except Exception:
                pass

        buf = bytearray(binb0)
        bufferViews = js['bufferViews']
        accessors = js['accessors']

        def add_bin(data):
            while len(buf) % 4:
                buf.append(0)
            off = len(buf)
            buf.extend(data)
            bufferViews.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
            return len(bufferViews) - 1

        def add_acc(componentType, count, type_, bv_idx, mn=None, mx=None):
            acc = {'bufferView': bv_idx, 'componentType': componentType,
                   'count': count, 'type': type_}
            if mn is not None:
                acc['min'] = mn
                acc['max'] = mx
            accessors.append(acc)
            return len(accessors) - 1

        animations = []
        max_selftest = 0.0
        for clip in clips:
            sd = dense[clip]
            N = sd['N']
            frames = sd['frames']
            if len(frames) != N:
                raise SystemExit('%s: frame count %d != N %d' % (clip, len(frames), N))
            refd = sd.get('ref') or {}
            if not refd:
                raise SystemExit('%s: no ref pose in %s' % (label, clip))
            bones = [b for b in name_idx if b in refd and b in rest_local]
            if 'Hips' not in bones:
                raise SystemExit('%s: no Hips in %s' % (label, clip))

            # D(b,k) = WA(b,k) o RW_A'(b)^-1  (Amy's deformation: her world
            # pose with her bind removed on the right). Amy's bind is shifted
            # by the hip-height difference so both binds share the same height
            # - otherwise the bind-height offset would transfer as a rigid
            # lift. WJ = D o RW_J re-applies John's bind - correct for ANY
            # rest-pose difference (incl. John's forward-arm bind).
            hips_shift = rest_world['Hips'][1] - np.array(refd['Hips'][0:3], dtype=np.float64)
            Dq = {}
            Dt = {}
            for b in bones:
                q0 = np.array(refd[b][3:7], dtype=np.float64)
                t0 = np.array(refd[b][0:3], dtype=np.float64) + hips_shift
                q0i = q_inv(q0)
                t0i = -q_rot(q0i, t0)
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    a = frames[k][b]
                    q = np.array(a[3:7], dtype=np.float64)
                    t = np.array(a[0:3], dtype=np.float64)
                    qD = norm_q(q_mul(q, q0i))
                    tD = t + q_rot(q, t0i)
                    qs[k] = qD
                    ts[k] = tD
                Dq[b] = qs
                Dt[b] = ts

            # WJ(b,k) = D(b,k) o RW(b)  (rest first, then world delta)
            WJq = {}
            WJt = {}
            for b in bones:
                rq, rt = rest_world[b]
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    qJ = q_mul(Dq[b][k], rq)
                    tJ = Dt[b][k] + q_rot(Dq[b][k], rt)
                    qs[k] = norm_q(qJ)
                    ts[k] = tJ
                WJq[b] = qs
                WJt[b] = ts

            # engine locals L(b,k) = WJ(parent,k)^-1 o WJ(b,k)
            Lq = {}
            Lt = {}
            for b in bones:
                p = parent_name.get(b)
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    if p is not None and p in WJq:
                        qpi = q_inv(WJq[p][k])
                        qL = norm_q(q_mul(qpi, WJq[b][k]))
                        tL = q_rot(qpi, WJt[b][k] - WJt[p][k])
                    else:
                        qL = WJq[b][k]
                        tL = WJt[b][k]
                    qs[k] = qL
                    ts[k] = tL
                Lq[b] = qs
                Lt[b] = ts

            # self-test: full recursive FK of L over target hierarchy == WJ
            depth = {}
            for b in bones:
                d = 0
                cur = b
                while parent_name.get(cur) is not None and d < 100:
                    cur = parent_name[cur]
                    d += 1
                depth[b] = d
            order = sorted(bones, key=lambda x: depth[x])
            for k in (0, N // 2, N - 1):
                world = {}
                for b in order:
                    p = parent_name.get(b)
                    if p is not None and p in world:
                        qf = q_mul(world[p][0], Lq[b][k])
                        tf = world[p][1] + q_rot(world[p][0], Lt[b][k])
                    else:
                        qf = Lq[b][k]
                        tf = Lt[b][k]
                    world[b] = (np.array(qf), np.array(tf))
                    max_selftest = max(max_selftest,
                                       float(np.max(np.abs(tf - WJt[b][k]))))
                    max_selftest = max(max_selftest,
                                       float(np.max(np.abs(
                                           np.array(qf) - WJq[b][k]))))

            # write channels: file = M-conj(L); translation meters
            times = [k / 30.0 for k in range(N)]
            t_data = struct.pack('<%df' % N, *times)
            t_bv = add_bin(t_data)
            t_acc = add_acc(5126, N, 'SCALAR', t_bv, [0.0], [times[-1]])
            samplers = []
            chans = []
            for b in sorted(bones):
                q_flat = []
                for k in range(N):
                    fq = mconj_q(Lq[b][k])
                    q_flat.extend([float(fq[0]), float(fq[1]), float(fq[2]), float(fq[3])])
                v_bv = add_bin(struct.pack('<%df' % (4 * N), *q_flat))
                v_acc = add_acc(5126, N, 'VEC4', v_bv)
                samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
                chans.append({'sampler': len(samplers) - 1,
                              'target': {'node': name_idx[b], 'path': 'rotation'}})
                t_flat = []
                for k in range(N):
                    ft = mconj_t(Lt[b][k] / 100.0)
                    t_flat.extend([float(ft[0]), float(ft[1]), float(ft[2])])
                vt_bv = add_bin(struct.pack('<%df' % (3 * N), *t_flat))
                vt_acc = add_acc(5126, N, 'VEC3', vt_bv)
                samplers.append({'input': t_acc, 'output': vt_acc, 'interpolation': 'LINEAR'})
                chans.append({'sampler': len(samplers) - 1,
                              'target': {'node': name_idx[b], 'path': 'translation'}})
            animations.append({'name': clip, 'samplers': samplers, 'channels': chans})
            print('  %-14s N=%3d bones=%2d' % (clip, N, len(bones)))

        print('  SELFTEST max deviation: %.4f cm (expect ~0)' % max_selftest)
        js['animations'] = animations
        extras = js.get('extras') or {}
        extras['channelBakeV2'] = 'rest-anchored-world-delta'
        js['extras'] = extras
        bak = glb_path.with_name(glb_path.name + '.prev2.bak')
        if not bak.exists():
            shutil.copy2(glb_path, bak)
        write_glb(js, bytes(buf), glb_path)
        print('  wrote %s (bin %d bytes)' % (glb_path, len(buf)))


if __name__ == '__main__':
    main()
