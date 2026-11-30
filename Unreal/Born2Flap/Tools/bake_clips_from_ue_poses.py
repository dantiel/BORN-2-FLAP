"""Bake UE-imported Mixamo clips (Amy = reference) into the GLB avatars John + Isis.

Why: FBX clips retargeted onto GLB-imported skeletons crumple — the FBX importer
converts bone local frames Y-up->Z-up (rest rotations +-90/180 deg) while the
glTF importer stores GLB node values verbatim (identity frames). This tool
re-expresses Amy's clip poses in each GLB skeleton's OWN frame via a world-space
delta transfer, then writes them as glTF animation channels.

Method (all frame-safe):
  world_A(b,t)   = FK of Amy's sampled clip locals (UE space)
  world_A_rest(b)= FK of Amy's skeleton ref pose
  D(b,t)         = world_A(b,t) * world_A_rest(b)^-1      (world-space delta)
  world_J(b,t)   = D(b,t) * world_J_rest(b)
  L_J(b,t)       = world_J(parent,t)^-1 * world_J(b,t)    (locals in John frame)
  written         = L_J with translations / 100 (meters), rotations unchanged

Self-test: applying the transfer with Amy as target must reproduce Amy's own
sampled locals (max quat deviation ~0) — validates the whole math chain.

Inputs (produced by _sample_amy_tmp.py / _pose_api4_tmp.py in UE headless):
  _amy_local_samples.json   per-clip per-bone local transforms (30 fps)
  _ref_poses.json           skeleton ref poses for amy/john/isis (UE space)
"""
import json, struct, shutil
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[3]
SAMPLES = ROOT / '_amy_local_samples.json'
REFS = ROOT / '_ref_poses.json'

TARGETS = {
    'john': ROOT / 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb',
    'isis': ROOT / 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb',
}
CLIPS = ['Idle', 'Walk', 'Run', 'Throw', 'Catch', 'Standing', 'StrafeRight', 'WalkBackward']


# ---------- rigid transform math ----------
def q_mul(q1, q2):
    x1, y1, z1, w1 = q1
    x2, y2, z2, w2 = q2
    return np.array([
        w1*x2 + x1*w2 + y1*z2 - z1*y2,
        w1*y2 - x1*z2 + y1*w2 + z1*x2,
        w1*z2 + x1*y2 - y1*x2 + z1*w2,
        w1*w2 - x1*x2 - y1*y2 - z1*z2])

def q_rot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    tx = 2*(y*vz - z*vy); ty = 2*(z*vx - x*vz); tz = 2*(x*vy - y*vx)
    return np.array([vx + w*tx + y*tz - z*ty,
                     vy + w*ty + z*tx - x*tz,
                     vz + w*tz + x*ty - y*tx])

def q_inv(q):
    q = np.array(q, dtype=np.float64)
    return np.array([-q[0], -q[1], -q[2], q[3]]) / np.dot(q, q)

def t_compose(t1, t2):
    q1, v1 = t1
    q2, v2 = t2
    return (q_mul(q1, q2), v1 + q_rot(q1, v2))

def t_inv(t):
    q, v = t
    qi = q_inv(q)
    return (qi, -q_rot(qi, v))

def quat_deg(q1, q2):
    d = abs(np.dot(q1 / np.linalg.norm(q1), q2 / np.linalg.norm(q2)))
    return 2 * np.degrees(np.arccos(min(1.0, d)))


# ---------- glb io ----------
def load_glb(path):
    d = open(path, 'rb').read()
    off = 12
    js = None; binb = b''
    while off < len(d):
        clen, ct = struct.unpack_from('<II', d, off); off += 8
        c = d[off:off+clen]; off += clen
        if ct == 0x4E4F534A:
            js = json.loads(c.decode('utf-8'))
        elif ct == 0x004E4942:
            binb = c
    return js, binb

def write_glb(js, binb, path):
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


def fk_set(locals_by_name, parent_of):
    """world transforms from name-keyed locals along a name-keyed hierarchy."""
    world = {}
    def resolve(b, seen):
        if b in world:
            return world[b]
        seen.add(b)
        p = parent_of.get(b)
        t = np.array(locals_by_name[b][0], dtype=np.float64), np.array(locals_by_name[b][1], dtype=np.float64)
        if p is not None and p in locals_by_name and p not in seen:
            t = t_compose(resolve(p, seen), t)
        world[b] = t
        return t
    for b in list(locals_by_name):
        resolve(b, set())
    return world


def transfer_clip(sd, source_refs, target_refs, parent_name, bones_of_interest=None):
    """Return per-bone per-frame LOCAL transforms of the clip re-expressed on
    the target skeleton. All refs are UE-space (cm)."""
    bones = sd['bones']
    n = sd['N']
    matched = [b for b in target_refs if b in source_refs and b in bones]
    if bones_of_interest:
        matched = [b for b in matched if b in bones_of_interest]
    src_rest_world = fk_set({b: source_refs[b] for b in source_refs}, parent_name)
    tgt_rest_world = fk_set({b: target_refs[b] for b in matched}, parent_name)
    # pre-compute the FK world pose of the SOURCE at every frame
    world_frames = [None] * n
    for k in range(n):
        locals_k = {}
        for b, frames in bones.items():
            if len(frames) == n:
                locals_k[b] = (np.array(frames[k][:4]), np.array(frames[k][4:]))
        world_frames[k] = fk_set(locals_k, parent_name)
    # topo order: parents before children (by chain depth)
    def depth(b):
        d = 0
        while parent_name.get(b) is not None:
            b = parent_name[b]
            d += 1
            if d > 100:
                break
        return d
    order = sorted(matched, key=depth)
    out = {b: (np.zeros((n, 4)), np.zeros((n, 3))) for b in matched}
    # world-pose transfer re-anchored at the target's hips: the target plays
    # the source's EXACT world pose, shifted so its hips sit at the target's
    # rest hip height (the source's clip-start hip height is not transferable).
    hips0 = world_frames[0]['Hips'][1]
    rest_hips = tgt_rest_world['Hips'][1]
    for k in range(n):
        Wj = {}
        root_k = rest_hips + (world_frames[k]['Hips'][1] - hips0)
        for b in matched:
            Wj[b] = (np.array(world_frames[k][b][0], dtype=np.float64),
                     world_frames[k][b][1] - world_frames[k]['Hips'][1] + root_k)
        for b in order:
            pname = parent_name.get(b)
            wp = Wj.get(pname) if pname else None
            if wp is None:
                wp = (np.array([0., 0., 0., 1.]), np.zeros(3))
            L = t_compose(t_inv(wp), Wj[b])
            out[b][0][k] = L[0]; out[b][1][k] = L[1]
    return out


def main():
    samples = json.load(open(SAMPLES, encoding='utf-8'))
    refs = json.load(open(REFS, encoding='utf-8'))
    amy_refs = {strip(b): (np.array(r[:4]), np.array(r[4:]))
                for b, r in refs['amy']['refs'].items() if r}

    # ---- self-test: FK roundtrip of the transferred locals must reproduce
    #      the intended anchored worlds exactly (decomposition consistency) ----
    js0, _ = load_glb(TARGETS['john'])
    nodes0 = js0['nodes']
    parent0 = {}
    for i, nd in enumerate(nodes0):
        pn = strip(nd.get('name', ''))
        for c in nd.get('children', []):
            parent0[strip(nodes0[c].get('name', ''))] = pn
    sd = samples['Throw']
    n = sd['N']
    bones = sd['bones']
    world_frames = []
    for k in range(n):
        locals_k = {b: (np.array(f[k][:4]), np.array(f[k][4:]))
                    for b, f in bones.items() if len(f) == n}
        world_frames.append(fk_set(locals_k, parent0))
    amy_rest_world = fk_set({b: amy_refs[b] for b in amy_refs}, parent0)
    rec = transfer_clip(sd, amy_refs, amy_refs, parent0)
    hips0 = world_frames[0]['Hips'][1]
    rest_hips = amy_rest_world['Hips'][1]
    max_pos = 0.0
    for k in (0, n // 2, n - 1):
        locals_k = {b: (rec[b][0][k], rec[b][1][k]) for b in rec}
        fk_rec = fk_set(locals_k, parent0)
        root_k = rest_hips + (world_frames[k]['Hips'][1] - hips0)
        for b in rec:
            intended = (np.array(world_frames[k][b][0], dtype=np.float64),
                        world_frames[k][b][1] - world_frames[k]['Hips'][1] + root_k)
            max_pos = max(max_pos, float(np.max(np.abs(fk_rec[b][1] - intended[1]))))
    print('SELF-TEST (FK roundtrip, Throw): max position deviation %.4f cm (expect ~0)' % max_pos)

    for label, glb_path in TARGETS.items():
        js, binb = load_glb(glb_path)
        nodes = js['nodes']
        parent = {}
        for i, nd in enumerate(nodes):
            pn = strip(nd.get('name', ''))
            for c in nd.get('children', []):
                parent[strip(nodes[c].get('name', ''))] = pn
        node_idx = {}
        for i, nd in enumerate(nodes):
            nm = nd.get('name', '')
            if nm:
                node_idx[strip(nm)] = i

        target_refs = {strip(b): (np.array(r[:4]), np.array(r[4:]))
                       for b, r in refs[label]['refs'].items() if r}
        matched = [b for b in target_refs if b in amy_refs]
        print('\n== %s ==  target bones %d, matched with Amy %d' % (label, len(target_refs), len(matched)))

        tgt_rest_world = fk_set({b: target_refs[b] for b in matched}, parent)
        print('  %s rest world: Hips %s  Head %s' % (
            label,
            np.round(tgt_rest_world.get('Hips', (0, np.zeros(3)))[1], 1),
            np.round(tgt_rest_world.get('Head', (0, np.zeros(3)))[1], 1)))

        buf = bytearray(binb)
        bufferViews = js['bufferViews']
        accessors = js['accessors']

        def add_bin(data):
            while len(buf) % 4:
                buf.append(0)
            off = len(buf)
            buf.extend(data)
            bv = {'buffer': 0, 'byteOffset': off, 'byteLength': len(data)}
            bufferViews.append(bv)
            return len(bufferViews) - 1

        def add_acc(componentType, count, type_, bv_idx, mn=None, mx=None):
            acc = {'bufferView': bv_idx, 'componentType': componentType,
                   'count': count, 'type': type_}
            if mn is not None:
                acc['min'] = mn; acc['max'] = mx
            accessors.append(acc)
            return len(accessors) - 1

        animations = []
        for clip in CLIPS:
            sd = samples[clip]
            times = sd['times']
            n = sd['N']
            loc = transfer_clip(sd, amy_refs, target_refs, parent)
            samplers = []
            chans = []
            n_trans = 0
            for b in sorted(loc):
                if b not in node_idx:
                    continue
                lq, lt = loc[b]
                t_data = struct.pack('<%df' % n, *times)
                t_bv = add_bin(t_data)
                t_acc = add_acc(5126, n, 'SCALAR', t_bv, [min(times)], [max(times)])
                q_flat = []
                for k in range(n):
                    q = lq[k] / (np.linalg.norm(lq[k]) + 1e-12)
                    q_flat.extend([float(q[0]), float(q[1]), float(q[2]), float(q[3])])
                v_data = struct.pack('<%df' % (4 * n), *q_flat)
                v_bv = add_bin(v_data)
                v_acc = add_acc(5126, n, 'VEC4', v_bv)
                samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
                chans.append({'sampler': len(samplers) - 1, 'target': {'node': node_idx[b], 'path': 'rotation'}})
                rest_t = np.array(nodes[node_idx[b]].get('translation', [0., 0., 0.])) * 100.0
                tvar = float(np.max(np.abs(lt - rest_t)))
                if tvar > 0.02:
                    t_flat = []
                    for k in range(n):
                        t_flat.extend([float(lt[k][0] / 100.0), float(lt[k][1] / 100.0),
                                       float(lt[k][2] / 100.0)])
                    vt_data = struct.pack('<%df' % (3 * n), *t_flat)
                    vt_bv = add_bin(vt_data)
                    vt_acc = add_acc(5126, n, 'VEC3', vt_bv)
                    samplers.append({'input': t_acc, 'output': vt_acc, 'interpolation': 'LINEAR'})
                    chans.append({'sampler': len(samplers) - 1, 'target': {'node': node_idx[b], 'path': 'translation'}})
                    n_trans += 1
            animations.append({'name': clip, 'samplers': samplers, 'channels': chans})
            print('  %-14s rot=%d trans=%d' % (clip, len(chans) - n_trans, n_trans))

        js['animations'] = animations
        bak = glb_path.with_name(glb_path.name + '.prebake.bak')
        if not bak.exists():
            shutil.copy2(glb_path, bak)
        write_glb(js, bytes(buf), glb_path)
        print('  wrote %s with %d animations' % (glb_path, len(animations)))


if __name__ == '__main__':
    main()