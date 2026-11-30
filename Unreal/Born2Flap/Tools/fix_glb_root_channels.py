"""fix_glb_root_channels.py — post-pass on SK_John.glb / SK_Isis.glb:

Two corrections to the Hips ANIMATION channels of the world-pose-transfer bake:

(1) IMPORTER CONVENTION M. The glTF importer conjugates channels with the
    Y-up->Z-up conversion: node translation (0, 0.989, -0.044) arrives as
    (-0.002, -0.044, 0.989)  =>  M(x,y,z) = (x, z, y) (reflection, Y<->Z);
    rotation (0.0065,0,0,0.99998) arrives as (-0.006,0,0,1) => M-conjugation
    q -> (-qx, -qz, -qy, qw). Pre-applying M makes the round-trip identity.

(2) DELTA TRANSFER at the root. The bake wrote Amy's WORLD hips rotation
    (RestA * anim, with Amy's FBX rest flip RestA = RotX(+90)) as John's hips
    local. John's GLB rest is identity and his mesh does not compensate the
    flip -> the body hangs rotated +90 about X off the hips. The docstring
    delta form D = world_A * world_A_rest^-1 applied to world_J_rest gives
    q_new = RestA * anim * RestA^-1 = q_old * RotX(-90)  (post-multiply).

Both corrections apply to the Hips channels only (children follow the root
rigidly; their measured relative configuration is intact).

Idempotency guard: js['extras']['rootChannelConversion'] = 'M-reflected+delta'.
"""
import json, struct, shutil
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[3]
TARGETS = {
    'john': ROOT / 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb',
    'isis': ROOT / 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb',
}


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


def reflect_q(q):
    return [-q[0], -q[2], -q[1], q[3]]


def reflect_t(t):
    return [t[0], t[2], t[1]]


QX = [-0.7071067811865476, 0.0, 0.0, 0.7071067811865476]  # RotX(-90)


def q_mul(q1, q2):
    x1, y1, z1, w1 = q1
    x2, y2, z2, w2 = q2
    return [w1*x2 + x1*w2 + y1*z2 - z1*y2,
            w1*y2 - x1*z2 + y1*w2 + z1*x2,
            w1*z2 + x1*y2 - y1*x2 + z1*w2,
            w1*w2 - x1*x2 - y1*y2 - z1*z2]


def fix_hips_rot(q):
    """file value v (as written by the bake, UE space) -> UE value u = v ->
    delta u2 = u * QX -> file value M_q(u2)."""
    u = np.array(q, dtype=np.float64)
    u2 = q_mul(u, QX)
    return [-u2[0], -u2[2], -u2[1], u2[3]]


def patch_accessor(js, binb, acc_idx, fn, comps):
    acc = js['accessors'][acc_idx]
    bv = js['bufferViews'][acc['bufferView']]
    off = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
    n = acc['count']
    arr = np.frombuffer(bytes(binb), dtype='<f4', count=n * comps, offset=off).reshape(n, comps)
    new = np.array([fn(r) for r in arr], dtype='<f4')
    binb[off:off + n * comps * 4] = new.tobytes()


def main():
    for label, glb_path in TARGETS.items():
        js, binb = load_glb(glb_path)
        binb = bytearray(binb)
        extras = js.get('extras') or {}
        if extras.get('rootChannelConversion') == 'M-reflected+delta':
            print('%s: already fixed, skipping' % label)
            continue
        nodes = js['nodes']
        hips_idx = None
        for i, nd in enumerate(nodes):
            if strip(nd.get('name', '')) == 'Hips':
                hips_idx = i
                break
        if hips_idx is None:
            raise SystemExit('no Hips node in %s' % glb_path)
        n_rot = n_trans = 0
        for anim in js.get('animations', []):
            for ch in anim['channels']:
                if ch['target'].get('node') != hips_idx:
                    continue
                sampler = anim['samplers'][ch['sampler']]
                path = ch['target']['path']
                acc = sampler['output']
                if path == 'rotation':
                    patch_accessor(js, binb, acc, fix_hips_rot, 4)
                    n_rot += 1
                elif path == 'translation':
                    patch_accessor(js, binb, acc, reflect_t, 3)
                    n_trans += 1
        print('%s: fixed %d rotation + %d translation channels on %s'
              % (label, n_rot, n_trans, nodes[hips_idx].get('name')))
        js['extras'] = extras
        js['extras']['rootChannelConversion'] = 'M-reflected+delta'
        bak = glb_path.with_name(glb_path.name + '.preconv.bak')
        if not bak.exists():
            shutil.copy2(glb_path, bak)
        write_glb(js, binb, glb_path)
        print('  wrote %s' % glb_path)


if __name__ == '__main__':
    main()
