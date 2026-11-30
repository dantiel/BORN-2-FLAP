#!/usr/bin/env python
"""Fix John + Isis locomotion (truncated 4-key/2-key Mixamo -> dense procedural
gait) AND retarget John's clips onto Isis's simplified rig.

Isis's skeleton rest pose differs from the standard Mixamo frame (LeftUpLeg
rests at roll~175deg vs John's yaw 180deg; LeftArm at -79.6deg X vs -2.8deg X;
spine chain REVERSED: Hips->Spine2->Spine1->Spine).  Applying Mixamo's Lcl
Rotation offsets verbatim therefore bends her knees forward and mistimes the
arms.  The correct fix is a WORLD-SPACE ROTATION DELTA transfer:

    delta_b(t) = W_src_b(t) * W_src_b_rest^-1        (world-space motion)
    W_dst_b(t) = delta_b(t) * W_dst_b_rest            (apply same motion)
    L_dst_b(t) = W_dst_parent(t)^-1 * W_dst_b(t)      (decompose to local)

This transfers the *motion* without transplanting skeleton proportions (no
translation is touched).  The reversed spine is handled by a bone-name remap
(John Spine <-> Isis Spine2) so lower/upper torso motion lands on the right bone.
"""
import sys, struct, json, math
import numpy as np

SRC = 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb'
DST = 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb'

SAMPLES = 64
DURATION = 1.0

# John (standard Mixamo) lower->upper torso bone names -> Isis names (reversed chain)
BONE_REMAP = {
    'mixamorig:Spine':  'mixamorig:Spine2',
    'mixamorig:Spine1': 'mixamorig:Spine1',
    'mixamorig:Spine2': 'mixamorig:Spine',
}

# clips to transfer from John -> Isis (subset present in both GLBs)
TRANSFER_CLIPS = ['Idle', 'Standing', 'Walk', 'Run', 'WalkBackward',
                  'StrafeRight', 'Throw', 'Catch']

# ---------------------------------------------------------------------------
# glTF I/O
# ---------------------------------------------------------------------------
def load_glb(path):
    d = open(path, 'rb').read()
    off = 12; js = None; buf = b''
    while off < len(d):
        clen, ct = struct.unpack_from('<II', d, off); off += 8
        c = d[off:off+clen]; off += clen
        if ct == 0x4E4F534A: js = json.loads(c.decode('utf-8'))
        elif ct == 0x004E4942: buf = c
    return js, bytearray(buf)

def write_glb(js, binb, path):
    jsb = json.dumps(js, separators=(',', ':')).encode('utf-8')
    if len(jsb) % 4: jsb += b' ' * (4 - len(jsb) % 4)
    if len(binb) % 4: binb += b'\x00' * (4 - len(binb) % 4)
    total = 12 + 8 + len(jsb) + 8 + len(binb)
    out = struct.pack('<III', 0x46546C67, 2, total)
    out += struct.pack('<II', len(jsb), 0x4E4F534A) + jsb
    out += struct.pack('<II', len(binb), 0x004E4942) + bytes(binb)
    open(path, 'wb').write(out)

# ---------------------------------------------------------------------------
# quaternion helpers
# ---------------------------------------------------------------------------
def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return np.array([
        aw*bx + ax*bw + ay*bz - az*by,
        aw*by - ax*bz + ay*bw + az*bx,
        aw*bz + ax*by - ay*bx + az*bw,
        aw*bw - ax*bx - ay*by - az*bz])

def qinv(q):
    return np.array([-q[0], -q[1], -q[2], q[3]])

def qnorm(q):
    n = np.linalg.norm(q)
    return q / n if n > 1e-12 else np.array([0., 0., 0., 1.])

def euler_xyz_to_quat(rx, ry, rz):
    rx, ry, rz = np.radians([rx, ry, rz])
    cx, sx = math.cos(rx/2), math.sin(rx/2)
    cy, sy = math.cos(ry/2), math.sin(ry/2)
    cz, sz = math.cos(rz/2), math.sin(rz/2)
    return np.array([
        sx*cy*cz - cx*sy*sz,
        cx*sy*cz + sx*cy*sz,
        cx*cy*sz - sx*sy*cz,
        cx*cy*cz + sx*sy*sz])

def qrot_vec(q, v):
    # rotate vector v by quaternion q
    qv = np.array([q[0], q[1], q[2]])
    w = q[3]
    return v + 2.0 * np.cross(qv, np.cross(qv, v) + w * v)

# ---------------------------------------------------------------------------
# skeleton structure
# ---------------------------------------------------------------------------
def build_skeleton(js):
    nodes = js['nodes']
    name2idx = {nd.get('name', ''): i for i, nd in enumerate(nodes) if nd.get('name')}
    parent = {}
    for i, nd in enumerate(nodes):
        for c in nd.get('children', []):
            parent[c] = i
    rest_local = {}
    for i, nd in enumerate(nodes):
        r = nd.get('rotation')
        rest_local[i] = qnorm(np.array(r, dtype=np.float64)) if r else np.array([0., 0., 0., 1.])
    world_rest = {}
    def wr(i):
        if i in world_rest: return world_rest[i]
        r = rest_local[i].copy()
        if i in parent:
            r = qmul(wr(parent[i]), r)
        world_rest[i] = qnorm(r)
        return world_rest[i]
    for i in range(len(nodes)):
        wr(i)
    return name2idx, parent, rest_local, world_rest

# ---------------------------------------------------------------------------
# read rotation channels of an animation -> {node_idx: (times, [quats])}
# ---------------------------------------------------------------------------
def read_anim_rot(js, buf, anim):
    samplers = anim['samplers']; channels = anim['channels']
    acc = js['accessors']; bv = js['bufferViews']
    def read_acc(ai):
        a = acc[ai]; b = bv[a['bufferView']]
        off = b.get('byteOffset', 0); n = a['count']
        if a['type'] == 'VEC4':
            vals = struct.unpack('<%df' % (n*4), buf[off:off+n*4*4])
            return [np.array(vals[i:i+4]) for i in range(0, n*4, 4)]
        elif a['type'] == 'SCALAR':
            return struct.unpack('<%df' % n, buf[off:off+n*4])
        return None
    out = {}
    for c in channels:
        nid = c['target'].get('node'); path = c['target'].get('path')
        s = samplers[c['sampler']]
        times = read_acc(s['input']); vals = read_acc(s['output'])
        out[(nid, path)] = (times, vals)
    rot = {}
    for (nid, path), (times, vals) in out.items():
        if path == 'rotation':
            rot[nid] = (times, vals)
    return rot

# ---------------------------------------------------------------------------
# world-space rotation delta transfer
# ---------------------------------------------------------------------------
def transfer_rot(src_js, src_buf, anim, src_skel, dst_js, dst_skel, remap):
    src_name2idx, src_parent, src_rest, src_wrest = src_skel
    dst_name2idx, dst_parent, dst_rest, dst_wrest = dst_skel
    src_nodes = src_js['nodes']

    rot = read_anim_rot(src_js, src_buf, anim)
    if not rot:
        return None, None
    any_times = next(iter(rot.values()))[0]
    nframes = len(any_times)

    # source per-frame world rotation (rotation-only FK, translations ignored).
    # Process in topological order (parents before children) so animated parents
    # are always already computed.
    nodes = src_js['nodes']
    depth = {}
    def get_depth(i):
        if i in depth: return depth[i]
        depth[i] = (get_depth(src_parent[i]) + 1) if i in src_parent else 0
        return depth[i]
    for i in range(len(nodes)): get_depth(i)
    src_world = {}
    for nid in sorted(rot.keys(), key=lambda i: depth.get(i, 0)):
        times, quats = rot[nid]
        src_world[nid] = []
        for f in range(nframes):
            l = qnorm(quats[f])
            if nid in src_parent:
                p = src_parent[nid]
                pw = src_world[p][f] if p in src_world else src_wrest[p]
                w = qmul(pw, l)
            else:
                w = l
            src_world[nid].append(qnorm(w))

    # map to destination bones (by name + remap)
    dst_world = {}
    for src_nid, name in ((i, nd.get('name', '')) for i, nd in enumerate(src_nodes)):
        if src_nid not in src_world:
            continue
        dst_name = remap.get(name, name)
        dst_nid = dst_name2idx.get(dst_name)
        if dst_nid is None:
            continue
        dw_rest = src_wrest[src_nid]
        dst_rest = dst_wrest[dst_nid]
        dst_world[dst_nid] = []
        for f in range(nframes):
            delta = qnorm(qmul(src_world[src_nid][f], qinv(dw_rest)))
            dst_world[dst_nid].append(qnorm(qmul(delta, dst_rest)))

    # decompose to destination local rotations
    dst_local = {}
    for dst_nid, frames in dst_world.items():
        if dst_nid in dst_parent:
            p = dst_parent[dst_nid]
            if p in dst_world:
                dst_local[dst_nid] = [qnorm(qmul(qinv(dst_world[p][f]), frames[f])) for f in range(nframes)]
            else:
                dst_local[dst_nid] = [qnorm(qmul(qinv(dst_wrest[p]), frames[f])) for f in range(nframes)]
        else:
            dst_local[dst_nid] = frames
    return any_times, dst_local

# ---------------------------------------------------------------------------
# write rotation animation (appends new accessors/bufferViews)
# ---------------------------------------------------------------------------
def write_rot_anim(dst_js, dst_buf, name, times, dst_local):
    bufferViews = dst_js['bufferViews']; accessors = dst_js['accessors']
    def add_bin(data):
        if len(dst_buf) % 4: dst_buf.extend(b'\x00' * (4 - len(dst_buf) % 4))
        off = len(dst_buf); dst_buf.extend(data)
        bufferViews.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
        return len(bufferViews) - 1
    def add_acc(ct, count, type_, bv_idx, mn=None, mx=None):
        a = {'bufferView': bv_idx, 'componentType': ct, 'count': count, 'type': type_}
        if mn is not None: a['min'] = mn; a['max'] = mx
        accessors.append(a); return len(accessors) - 1
    samplers = []; channels = []
    nf = len(times)
    for dst_nid in sorted(dst_local.keys()):
        quats = [qnorm(q) for q in dst_local[dst_nid]]
        t_data = struct.pack('<%df' % nf, *times)
        t_bv = add_bin(t_data)
        t_acc = add_acc(5126, nf, 'SCALAR', t_bv, [min(times)], [max(times)])
        flat = [float(x) for q in quats for x in q]
        v_data = struct.pack('<%df' % len(flat), *flat)
        v_bv = add_bin(v_data)
        v_acc = add_acc(5126, nf, 'VEC4', v_bv)
        samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers)-1, 'target': {'node': dst_nid, 'path': 'rotation'}})
    return {'name': name, 'samplers': samplers, 'channels': channels}

# ---------------------------------------------------------------------------
# procedural gait models (copied from generate_procedural_gait.py)
# ---------------------------------------------------------------------------
def _walk(theta, amp, knee_base, knee_swing, arm_amp, elbow, lean):
    s = math.sin(theta); c = math.cos(theta)
    swing = max(0.0, s); rswing = max(0.0, -s)
    return {
        'mixamorig:Hips':        (-2*c*s, 2*s, 0.5*s),
        'mixamorig:Spine':       (lean + 1.5*s, 1.5*s, 0),
        'mixamorig:Spine1':      (1.0*s, 0.5*s, 0),
        'mixamorig:Spine2':      (0.5*s, 0, 0),
        'mixamorig:Neck':        (-lean*0.3, -0.5*s, 0),
        'mixamorig:Head':        (-lean*0.3, -0.5*s, 0),
        'mixamorig:LeftShoulder':  (-4*s, 0, 0),
        'mixamorig:RightShoulder': (4*s, 0, 0),
        'mixamorig:LeftArm':     (arm_amp*s, 0, 0),
        'mixamorig:RightArm':    (-arm_amp*s, 0, 0),
        'mixamorig:LeftForeArm': (-elbow - 6*s, 0, 0),
        'mixamorig:RightForeArm':(-elbow + 6*s, 0, 0),
        'mixamorig:LeftUpLeg':   (amp*s, 3*c, 1.5*c),
        'mixamorig:RightUpLeg':  (-amp*s, -3*c, -1.5*c),
        'mixamorig:LeftLeg':     (-knee_base - knee_swing*swing, 0, 0),
        'mixamorig:RightLeg':    (-knee_base - knee_swing*rswing, 0, 0),
        'mixamorig:LeftFoot':    (-8*s + 3, 0, 0),
        'mixamorig:RightFoot':   (8*s + 3, 0, 0),
    }

def _strafe(theta):
    s = math.sin(theta); c = math.cos(theta)
    swing = max(0.0, s); rswing = max(0.0, -s)
    return {
        'mixamorig:Hips':        (0, 3*s, 0),
        'mixamorig:Spine':       (4 + 1*s, 0, 0),
        'mixamorig:LeftArm':     (15 + 8*s, 0, 0),
        'mixamorig:RightArm':    (15 - 8*s, 0, 0),
        'mixamorig:LeftForeArm': (-25 - 4*s, 0, 0),
        'mixamorig:RightForeArm':(-25 + 4*s, 0, 0),
        'mixamorig:LeftUpLeg':   (8 + 8*c, 14*s, 0),
        'mixamorig:RightUpLeg':  (8 - 8*c, -14*s, 0),
        'mixamorig:LeftLeg':     (-20 - 25*swing, 0, 0),
        'mixamorig:RightLeg':    (-20 - 25*rswing, 0, 0),
        'mixamorig:LeftFoot':    (2, 0, 0),
        'mixamorig:RightFoot':   (2, 0, 0),
    }

GAIT_CLIPS = [
    ('Walk',           lambda t: _walk(t, amp=24, knee_base=10, knee_swing=50, arm_amp=26, elbow=18, lean=6)),
    ('Run',            lambda t: _walk(t, amp=40, knee_base=60, knee_swing=40, arm_amp=55, elbow=95, lean=12)),
    ('WalkBackward',   lambda t: _walk(-t, amp=22, knee_base=10, knee_swing=48, arm_amp=22, elbow=18, lean=-2)),
    ('StrafeRight',    lambda t: _strafe(t)),
]

def build_gait_anim(js, buf, name, model_fn):
    nodes = js['nodes']
    name_to_idx = {nd.get('name',''): i for i, nd in enumerate(nodes) if nd.get('name')}
    bufferViews = js['bufferViews']; accessors = js['accessors']
    def add_bin(data):
        if len(buf) % 4: buf.extend(b'\x00' * (4 - len(buf) % 4))
        off = len(buf); buf.extend(data)
        bufferViews.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
        return len(bufferViews) - 1
    def add_acc(ct, count, type_, bv_idx, mn=None, mx=None):
        a = {'bufferView': bv_idx, 'componentType': ct, 'count': count, 'type': type_}
        if mn is not None: a['min'] = mn; a['max'] = mx
        accessors.append(a); return len(accessors) - 1
    times = [DURATION * k / (SAMPLES - 1) for k in range(SAMPLES)]
    samplers = []; channels = []
    for bname in model_fn(0.0).keys():
        idx = name_to_idx.get(bname)
        if idx is None: continue
        rest = nodes[idx].get('rotation')
        rest = np.array(rest, dtype=np.float64) if rest is not None else np.array([0.,0.,0.,1.])
        qs = []
        for k in range(SAMPLES):
            theta = 2.0 * math.pi * k / (SAMPLES - 1)
            rx, ry, rz = model_fn(theta)[bname]
            q = qmul(rest, euler_xyz_to_quat(rx, ry, rz))
            qs.append(qnorm(q))
        t_data = struct.pack('<%df' % SAMPLES, *times)
        t_bv = add_bin(t_data); t_acc = add_acc(5126, SAMPLES, 'SCALAR', t_bv, [times[0]], [times[-1]])
        flat = [float(x) for q in qs for x in q]
        v_data = struct.pack('<%df' % len(flat), *flat)
        v_bv = add_bin(v_data); v_acc = add_acc(5126, SAMPLES, 'VEC4', v_bv)
        samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers)-1, 'target': {'node': idx, 'path': 'rotation'}})
    return {'name': name, 'samplers': samplers, 'channels': channels}

# ---------------------------------------------------------------------------
# FK world positions (for verification) using node translations + rotations
# ---------------------------------------------------------------------------
def fk_world(js, name2idx, parent, rest_local, anim_local, bone_name):
    """Return world position of a bone origin over frames, given per-frame
    LOCAL rotations (anim_local: node_idx -> [quats]). Uses node translations."""
    nodes = js['nodes']
    nid = name2idx[bone_name]
    # gather the chain from root to nid
    chain = []
    cur = nid
    while cur is not None:
        chain.append(cur)
        cur = parent.get(cur)
    chain.reverse()
    nframes = len(next(iter(anim_local.values())))
    def trans(i):
        t = nodes[i].get('translation')
        return np.array(t, dtype=np.float64) if t else np.zeros(3)
    out = []
    for f in range(nframes):
        pos = np.zeros(3); rot = np.array([0.,0.,0.,1.])
        for ci in chain:
            pos = pos + qrot_vec(rot, trans(ci))
            # local rotation at this frame (or rest if not animated)
            l = anim_local[ci][f] if ci in anim_local else rest_local[ci]
            rot = qnorm(qmul(rot, l))
        out.append(pos)
    return out

# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------
def main():
    print('== load ==')
    src_js, src_buf = load_glb(SRC)
    dst_js, dst_buf = load_glb(DST)
    src_skel = build_skeleton(src_js)
    dst_skel = build_skeleton(dst_js)

    # --- SELF-TEST: transfer John Idle -> John (identity remap) must reproduce ---
    print('== self-test (John Idle -> John identity) ==')
    idle_anim = next(a for a in src_js['animations'] if a.get('name') == 'Idle')
    st_times, st_local = transfer_rot(src_js, src_buf, idle_anim, src_skel, src_js, src_skel, {})
    orig_rot = read_anim_rot(src_js, src_buf, idle_anim)
    maxerr = 0.0
    for nid, (times, quats) in orig_rot.items():
        for f in range(len(quats)):
            if nid in st_local:
                err = np.linalg.norm(qnorm(st_local[nid][f]) - qnorm(quats[f]))
                maxerr = max(maxerr, err)
    print('  self-test max local quat err = %.2e (must be ~0)' % maxerr)
    assert maxerr < 1e-3, 'self-test failed'

    # --- Step 1: regenerate John's gait ---
    print('== regenerate John gait ==')
    gaitset = {c[0] for c in GAIT_CLIPS}
    src_js['animations'] = [a for a in src_js['animations'] if a.get('name') not in gaitset]
    for name, fn in GAIT_CLIPS:
        src_js['animations'].append(build_gait_anim(src_js, src_buf, name, fn))
    write_glb(src_js, src_buf, SRC)
    print('  wrote %s (%d animations)' % (SRC, len(src_js['animations'])))

    # --- Step 2: transfer John's clips to Isis ---
    print('== transfer John -> Isis ==')
    dst_js['animations'] = [a for a in dst_js['animations'] if a.get('name') not in TRANSFER_CLIPS]
    for name in TRANSFER_CLIPS:
        anim = next(a for a in src_js['animations'] if a.get('name') == name)
        times, dst_local = transfer_rot(src_js, src_buf, anim, src_skel, dst_js, dst_skel, BONE_REMAP)
        if dst_local is None:
            print('  SKIP %s (no channels)' % name); continue
        dst_js['animations'].append(write_rot_anim(dst_js, dst_buf, name, times, dst_local))
        print('  transferred %s: %d bones, %d frames' % (name, len(dst_local), len(times)))
    write_glb(dst_js, dst_buf, DST)
    print('  wrote %s (%d animations)' % (DST, len(dst_js['animations'])))

    # --- Step 3: verify Isis gait foot travel (FK) ---
    print('== verify Isis Walk foot travel ==')
    # reload written Isis
    vjs, vbuf = load_glb(DST)
    vskel = build_skeleton(vjs)
    walk = next(a for a in vjs['animations'] if a.get('name') == 'Walk')
    wrot = read_anim_rot(vjs, vbuf, walk)
    # build anim_local dict
    anim_local = {nid: [qnorm(q) for q in quats] for nid, (t, quats) in wrot.items()}
    n2i, par, rest, wrest = vskel
    for bone in ['mixamorig:LeftFoot', 'mixamorig:RightFoot']:
        pos = fk_world(vjs, n2i, par, rest, anim_local, bone)
        xs = [p[0] for p in pos]; ys = [p[1] for p in pos]; zs = [p[2] for p in pos]
        print('  %s: X[%.3f..%.3f] Y[%.3f..%.3f] Z[%.3f..%.3f]' %
              (bone, min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))

if __name__ == '__main__':
    main()