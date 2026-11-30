"""fix_glb_channels_v3.py — minimal, proven correction on the v1 bake.

Restores the post-v1 state (.prev2.bak = v1's world-pose-transfer channels
with Hips fixed) and applies the ONE missing correction: M-pre-conjugation of
every NON-Hips rotation + translation channel.

Why this is sufficient (all measured in-engine 2026-11-25):
* The glTF importer conjugates EVERY channel with M (q -> (-qx,-qz,-qy,qw),
  t -> (tx,tz,ty)) — proven by exact match on Hips and by the 0.0-cm FK
  reconstruction of the v2 channels (q=m/t=m combo).
* v1's channels are Amy's exact world-pose locals (t0 verified in-engine:
  upright, correct stance, correct heights).
* v1's Hips channels already contain the M pre-conjugation + the bind-flip
  delta (Qx post-multiply); the in-engine measurement showed the hips track
  Amy perfectly at all times. Keep them untouched.
* The v1 non-Hips channels were written unconjugated, so the importer
  mirrored them in-engine (mid-anim direction errors, growth over time).
  Pre-conjugating them makes the round-trip exact.
"""
import json
import struct
import shutil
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


def reflect_q(q):
    return [-q[0], -q[2], -q[1], q[3]]


def reflect_t(t):
    return [t[0], t[2], t[1]]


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
        bak = glb_path.with_name(glb_path.name + '.prev2.bak')
        if not bak.exists():
            raise SystemExit('missing v1 backup: %s' % bak)
        js, binb0 = load_glb(bak)
        binb = bytearray(binb0)
        extras = js.get('extras') or {}
        if extras.get('channelBakeV3') == 'v1+M-preconj-nonhips':
            print('%s: already v3, skipping' % label)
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
                if ch['target'].get('node') == hips_idx:
                    continue  # v1 hips: proven correct, untouched
                sampler = anim['samplers'][ch['sampler']]
                path = ch['target']['path']
                acc = sampler['output']
                if path == 'rotation':
                    patch_accessor(js, binb, acc, reflect_q, 4)
                    n_rot += 1
                elif path == 'translation':
                    patch_accessor(js, binb, acc, reflect_t, 3)
                    n_trans += 1
        print('%s: M-pre-conjugated %d rotation + %d translation non-Hips channels'
              % (label, n_rot, n_trans))
        extras['channelBakeV3'] = 'v1+M-preconj-nonhips'
        js['extras'] = extras
        broken = glb_path.with_name(glb_path.name + '.v2broke.bak')
        if not broken.exists():
            shutil.copy2(glb_path, broken)
        write_glb(js, binb, glb_path)
        print('  wrote %s' % glb_path)


if __name__ == '__main__':
    main()
