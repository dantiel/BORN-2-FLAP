"""fix_glb_ue_space.py — UE-space world-delta transfer (definitive fix).

Fixes the v2 "elongated fingers/neck + crossed arms" bugs:
* v2 mixed UE-sampled Amy data (Z-up cm) with GLB FK rest (Y-up meters),
  producing wrong translation channels (elongation).
* Isis's spine is named REVERSED (Hips->Spine2->Spine1->Spine) vs Amy's
  (Hips->Spine->Spine1->Spine2), mis-routing shoulder rotations (crossed arms).

This version samples John/Isis reference poses in UE WORLD space (consistent
with Amy), does the whole transfer in UE Z-up cm, remaps Isis's spine, and
writes file = M-conj(L) with translations /100.
"""
import json
import struct
import shutil
import math
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[3]
DENSE = ROOT / '_amy_dense_world.json'
BINDS = {
    'john': ROOT / '_binds_ue.json',
    'isis': ROOT / '_isis_bind_ue.json',
}
TARGETS = {
    'john': ROOT / 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb',
    'isis': ROOT / 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb',
}
REMAP = {
    'john': {},
    'isis': {'Spine': 'Spine2', 'Spine2': 'Spine'},
}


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


def mconj_q(q):
    return [-q[0], -q[2], -q[1], q[3]]


def mconj_t(t):
    return [t[0], t[2], t[1]]


def main():
    dense = json.load(open(DENSE, encoding='utf-8'))
    clips = [c for c in dense if isinstance(dense.get(c), dict) and 'N' in dense[c]]

    for label, glb_path in TARGETS.items():
        binds_raw = json.load(open(BINDS[label], encoding='utf-8'))
        if label in binds_raw and isinstance(binds_raw[label], dict) and any(isinstance(v, list) for v in binds_raw[label].values()):
            binds_raw = binds_raw[label]
        rwj = {strip(nm): np.array(v[0:3], dtype=np.float64) for nm, v in binds_raw.items() if isinstance(v, list)}
        rwjq = {strip(nm): np.array(v[3:7], dtype=np.float64) for nm, v in binds_raw.items() if isinstance(v, list)}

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
            for j, nd2 in enumerate(nodes):
                if i in nd2.get('children', []):
                    parent_name[pn] = strip(nodes[j].get('name', ''))
                    break

        remap = REMAP[label]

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
            transfer = []
            for amy in refd.keys():
                tgt = remap.get(amy, amy)
                if tgt in rwj and tgt in name_idx:
                    transfer.append((amy, tgt))
            if not any(a == 'Hips' for a, t in transfer):
                raise SystemExit('%s: no Hips in %s' % (label, clip))

            hips_shift = rwj['Hips'] - np.array(refd['Hips'][0:3], dtype=np.float64)

            Dq = {}
            Dt = {}
            for amy, tgt in transfer:
                q0 = np.array(refd[amy][3:7], dtype=np.float64)
                t0 = np.array(refd[amy][0:3], dtype=np.float64) + hips_shift
                q0i = q_inv(q0)
                t0i = -q_rot(q0i, t0)
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    a = frames[k][amy]
                    q = np.array(a[3:7], dtype=np.float64)
                    t = np.array(a[0:3], dtype=np.float64)
                    qs[k] = norm_q(q_mul(q, q0i))
                    ts[k] = t + q_rot(q, t0i)
                Dq[tgt] = qs
                Dt[tgt] = ts

            WJq = {}
            WJt = {}
            for amy, tgt in transfer:
                rq = rwjq[tgt]
                rt = rwj[tgt]
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    qs[k] = norm_q(q_mul(Dq[tgt][k], rq))
                    ts[k] = Dt[tgt][k] + q_rot(Dq[tgt][k], rt)
                WJq[tgt] = qs
                WJt[tgt] = ts

            Lq = {}
            Lt = {}
            for amy, tgt in transfer:
                p = parent_name.get(tgt)
                qs = np.zeros((N, 4))
                ts = np.zeros((N, 3))
                for k in range(N):
                    if p is not None and p in WJq:
                        qpi = q_inv(WJq[p][k])
                        qs[k] = norm_q(q_mul(qpi, WJq[tgt][k]))
                        ts[k] = q_rot(qpi, WJt[tgt][k] - WJt[p][k])
                    else:
                        qs[k] = WJq[tgt][k]
                        ts[k] = WJt[tgt][k]
                Lq[tgt] = qs
                Lt[tgt] = ts

            depth = {}
            for amy, tgt in transfer:
                d = 0
                cur = tgt
                while parent_name.get(cur) is not None and d < 100:
                    cur = parent_name[cur]
                    d += 1
                depth[tgt] = d
            order = sorted([t for _, t in transfer], key=lambda x: depth[x])
            for k in (0, N // 2, N - 1):
                world = {}
                for t in order:
                    p = parent_name.get(t)
                    if p is not None and p in world:
                        qf = q_mul(world[p][0], Lq[t][k])
                        tf = world[p][1] + q_rot(world[p][0], Lt[t][k])
                    else:
                        qf = Lq[t][k]
                        tf = Lt[t][k]
                    world[t] = (np.array(qf), np.array(tf))
                    max_selftest = max(max_selftest, float(np.max(np.abs(tf - WJt[t][k]))))

            times = [k / 30.0 for k in range(N)]
            t_data = struct.pack('<%df' % N, *times)
            t_bv = add_bin(t_data)
            t_acc = add_acc(5126, N, 'SCALAR', t_bv, [0.0], [times[-1]])
            samplers = []
            chans = []
            for _, tgt in sorted(transfer, key=lambda x: x[1]):
                q_flat = []
                for k in range(N):
                    fq = mconj_q(Lq[tgt][k])
                    q_flat.extend([float(fq[0]), float(fq[1]), float(fq[2]), float(fq[3])])
                v_bv = add_bin(struct.pack('<%df' % (4 * N), *q_flat))
                v_acc = add_acc(5126, N, 'VEC4', v_bv)
                samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
                chans.append({'sampler': len(samplers) - 1,
                              'target': {'node': name_idx[tgt], 'path': 'rotation'}})
                t_flat = []
                for k in range(N):
                    ft = mconj_t(Lt[tgt][k] / 100.0)
                    t_flat.extend([float(ft[0]), float(ft[1]), float(ft[2])])
                vt_bv = add_bin(struct.pack('<%df' % (3 * N), *t_flat))
                vt_acc = add_acc(5126, N, 'VEC3', vt_bv)
                samplers.append({'input': t_acc, 'output': vt_acc, 'interpolation': 'LINEAR'})
                chans.append({'sampler': len(samplers) - 1,
                              'target': {'node': name_idx[tgt], 'path': 'translation'}})
            animations.append({'name': clip, 'samplers': samplers, 'channels': chans})
            print('  %-14s N=%3d bones=%2d' % (clip, N, len(transfer)))

        print('  SELFTEST max deviation: %.4f cm (expect ~0)' % max_selftest)
        js['animations'] = animations
        extras = js.get('extras') or {}
        extras['channelBakeUESpace'] = 'ue-space-world-delta'
        js['extras'] = extras
        bak = glb_path.with_name(glb_path.name + '.uespace.bak')
        if not bak.exists():
            shutil.copy2(glb_path, bak)
        write_glb(js, bytes(buf), glb_path)
        print('  wrote %s (bin %d bytes)' % (glb_path, len(buf)))


if __name__ == '__main__':
    main()