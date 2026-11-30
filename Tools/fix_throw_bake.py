"""Re-bake ONLY the Throw clip from Mixamo Throw.fbx into John/Isis's OWN GLBs,
fixing the double-sample bug (16 KeyValueFloat values vs 8 KeyTime entries).

The original bake_mixamo_into_glb.py read len(times)=8 keys but the FBX has 16
values per channel -> it only used the first half -> flat throw (arm Z rotated
3.9 deg instead of 35 deg). This script generates 16 evenly-spaced times over
the clip duration and bakes all 16 values.

Keeps John/Isis's own skeletons untouched (no Amy world-pose transplant).
"""
import sys, struct, json
sys.path.insert(0, 'Unreal/Born2Flap/Tools')
import numpy as np
from bake_mixamo_into_glb import (
    parse as parse_fbx, find_all, node_id, FBX_TIME,
    euler_xyz_to_quat, quat_mul, load_glb, write_glb,
)

def extract_fbx_anim_fixed(fbx_path):
    roots = parse_fbx(fbx_path)
    alln = {'name': b'', 'props': [], 'children': roots}
    models = find_all(alln, b'Model', [])
    curves = find_all(alln, b'AnimationCurve', [])
    crecs = find_all(alln, b'C', [])

    model_name = {}
    for m in models:
        mid = node_id(m)
        nm = None
        for p in m['props']:
            if p[0] == 'string':
                s = p[1].decode('utf-8', 'replace')
                if 'mixamorig' in s:
                    nm = s.split('::')[-1].split('\x00')[0].replace(':', '_')
                    break
        if nm:
            model_name[mid] = nm

    curve_by_id = {}
    for cv in curves:
        cid = node_id(cv)
        kt = None; kv = None
        for c in cv['children']:
            if c['name'] == b'KeyTime':
                for p in c['props']:
                    if p[0].startswith('arr'):
                        kt = list(p[1])
            if c['name'] == b'KeyValueFloat':
                for p in c['props']:
                    if p[0].startswith('arr'):
                        kv = list(p[1])
        curve_by_id[cid] = {'times': kt, 'values': kv}

    op = []
    for cr in crecs:
        vals = []
        for x in cr['props']:
            vals.append(x[1].decode('utf-8', 'replace') if x[0] == 'string' else x[1])
        if vals and vals[0] == 'OP':
            op.append((vals[1], vals[2], vals[3]))

    curnode_to_model = {}
    for (a, b, prop) in op:
        if prop.startswith('Lcl'):
            curnode_to_model[a] = (b, prop)

    curnode_axes = {}
    for (a, b, prop) in op:
        if prop.startswith('d|'):
            curnode_axes.setdefault(b, {})[prop] = a

    anim = {}
    for cnid, (mid, prop) in curnode_to_model.items():
        bname = model_name.get(mid)
        if not bname:
            continue
        axes = curnode_axes.get(cnid)
        if not axes:
            continue
        chans = {}
        times = None
        for axis, curve_id in axes.items():
            c = curve_by_id.get(curve_id)
            if not c or c['times'] is None:
                continue
            t = [x / FBX_TIME for x in c['times']]
            v = list(c['values'])
            chans[axis] = v
            times = t
        if times is None:
            continue
        n = max(len(v) for v in chans.values())
        if n > len(times):
            t0 = times[0]; t1 = times[-1]
            times = [t0 + (t1 - t0) * i / (n - 1) for i in range(n)]
        key = 'rot' if prop == 'Lcl Rotation' else 'trs'
        anim.setdefault(bname, {})[key] = {
            't': times,
            'x': chans.get('d|X', []),
            'y': chans.get('d|Y', []),
            'z': chans.get('d|Z', []),
        }
    return anim


def bake_throw_into(glb_path, fbx_path, anim_name):
    js, binb = load_glb(glb_path)
    buf = bytearray(binb)
    nodes = js['nodes']
    name_to_idx = {}
    for i, nd in enumerate(nodes):
        nm = nd.get('name', '')
        if nm:
            name_to_idx[nm] = i
            name_to_idx[nm.replace(':', '_')] = i

    anim = extract_fbx_anim_fixed(fbx_path)
    bufferViews = js['bufferViews']
    accessors = js['accessors']

    def add_bin(data):
        if len(buf) % 4:
            buf.extend(b'\x00' * (4 - len(buf) % 4))
        off = len(buf)
        buf.extend(data)
        bufferViews.append({'buffer': 0, 'byteOffset': off, 'byteLength': len(data)})
        return len(bufferViews) - 1

    def add_acc(componentType, count, type_, bv_idx, mn=None, mx=None):
        acc = {'bufferView': bv_idx, 'componentType': componentType, 'count': count, 'type': type_}
        if mn is not None:
            acc['min'] = mn; acc['max'] = mx
        accessors.append(acc)
        return len(accessors) - 1

    samplers = []
    channels = []
    baked_bones = 0
    for bname, d in anim.items():
        if 'rot' not in d:
            continue
        r = d['rot']
        n = len(r['t'])
        if n == 0:
            continue
        idx = name_to_idx.get(bname)
        if idx is None:
            continue
        rest = nodes[idx].get('rotation')
        rest = np.array(rest, dtype=np.float64) if rest is not None else np.array([0., 0., 0., 1.])
        qs = []
        for k in range(n):
            q = quat_mul(rest, euler_xyz_to_quat([r['x'][k], r['y'][k], r['z'][k]]))
            q = q / np.linalg.norm(q)
            qs.append(q)
        t_data = struct.pack('<%df' % n, *r['t'])
        t_bv = add_bin(t_data)
        t_acc = add_acc(5126, n, 'SCALAR', t_bv, [min(r['t'])], [max(r['t'])])
        flat = []
        for q in qs:
            flat.extend([float(q[0]), float(q[1]), float(q[2]), float(q[3])])
        v_data = struct.pack('<%df' % len(flat), *flat)
        v_bv = add_bin(v_data)
        v_acc = add_acc(5126, n, 'VEC4', v_bv)
        samplers.append({'input': t_acc, 'output': v_acc, 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': idx, 'path': 'rotation'}})
        baked_bones += 1

    # replace the existing animation with the same name
    replaced = False
    for i, a in enumerate(js['animations']):
        if a.get('name') == anim_name:
            js['animations'][i] = {'name': anim_name, 'samplers': samplers, 'channels': channels}
            replaced = True
            break
    if not replaced:
        js['animations'].append({'name': anim_name, 'samplers': samplers, 'channels': channels})

    write_glb(js, bytes(buf), glb_path)
    print('%s: baked %d bones, %d keys -> %s' % (glb_path, baked_bones, len(samplers), anim_name))
    return baked_bones


if __name__ == '__main__':
    FBX = 'Unreal/Born2Flap/SourceAssets/Mixamo/Throw.fbx'
    john = 'Unreal/Born2Flap/SourceAssets/Avatars/SK_John.glb'
    isis = 'Unreal/Born2Flap/SourceAssets/Mixamo/Characters/SK_Isis.glb'
    print('John:', bake_throw_into(john, FBX, 'Throw'))
    print('Isis:', bake_throw_into(isis, FBX, 'Throw'))
