"""Remove the CC4 container `root` bone from the avian FBX (FBX 7.2/7.4
uint32 node-record layout) so the skeleton root becomes `mixamorig:Hips`.

Why: the CC4 export wraps the Mixamo rig in a `root` bone carrying a +90deg-X
container rotation (Z-up -> Y-up conversion) in its BindPose matrix. Renaming
it to mixamorig:Hips (the earlier rootfix) made UE treat that container as the
pelvis -> every retargeted clip rotates the character +90deg about X -> the
"lying on the belly" symptom. Removing the bone entirely (reparent Hips to the
scene root) keeps all remaining bind-pose globals unchanged, so the mesh still
imports standing and the skeleton root matches the Mixamo clip root 1:1.

Surgery performed (all length-preserving, full re-serialisation):
  1. Objects: drop the `root` Model and `root` NodeAttribute nodes.
  2. Connections: drop every link whose child or parent is one of the removed
     ids; rewrite (mixamorig:Hips -> root) to (mixamorig:Hips -> 0/scene).
  3. BindPose: drop root's PoseNode, decrement NbPoseNodes.

Usage:
    python Tools/fbx_remove_root.py <in.fbx> <out.fbx>
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fbx_rename_bones import parse_node, serialize_node  # noqa: E402

HEADER_LEN = 27
_TAG_FIXED = {b'Y': 2, b'C': 1, b'I': 4, b'F': 4, b'D': 8, b'L': 8}
_TAG_ARRAY = {b'f', b'd', b'i', b'l', b'b'}


def iter_tags(props):
    cur = 0
    n = len(props)
    out = []
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        if tag in _TAG_FIXED:
            sz = _TAG_FIXED[tag]
            out.append((tag, props[cur:cur + sz]))
            cur += sz
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            out.append((tag, props[cur:cur + ln]))
            cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            out.append((tag, props[cur:cur + 12 + complen]))
            cur += 12 + complen
        else:
            raise ValueError('unknown property tag %r at %d' % (tag, cur - 1))
    return out


def obj_id_and_class(node):
    tags = iter_tags(node['props'])
    if len(tags) < 2 or tags[0][0] != b'L':
        return None, None
    nc = tags[1][1]
    seg = nc.find(b'\x00\x01')
    head = nc[:seg] if seg >= 0 else nc
    tail = nc[seg + 2:] if seg >= 0 else b''
    return struct.unpack('<q', tags[0][1])[0], (head, tail)


def rewrite_l_props(props, new_parent_id, link_kind):
    """Rewrite the second L (parent) value of a connection node's props."""
    out = bytearray()
    cur = 0
    n = len(props)
    n_l = 0
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        out += tag
        if tag in _TAG_FIXED:
            sz = _TAG_FIXED[tag]
            raw = props[cur:cur + sz]
            if tag == b'L':
                n_l += 1
                if n_l == 2:
                    raw = struct.pack('<q', new_parent_id)
            out += raw
            cur += sz
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            out += props[cur - 4:cur + ln]
            cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            out += props[cur:cur + 12 + complen]
            cur += 12 + complen
        else:
            raise ValueError('unknown property tag %r at %d' % (tag, cur - 1))
    return bytes(out)


def patch_i_props(props, new_value):
    """Rewrite the first I (int32) value."""
    out = bytearray()
    cur = 0
    n = len(props)
    first = True
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        out += tag
        if tag in _TAG_FIXED:
            sz = _TAG_FIXED[tag]
            raw = props[cur:cur + sz]
            if tag == b'I' and first:
                raw = struct.pack('<i', new_value)
                first = False
            out += raw
            cur += sz
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            out += props[cur - 4:cur + ln]
            cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            out += props[cur:cur + 12 + complen]
            cur += 12 + complen
        else:
            raise ValueError('unknown property tag %r at %d' % (tag, cur - 1))
    return bytes(out)


def remove_root_fbx(data):
    header = data[:HEADER_LEN]
    roots = []
    off = HEADER_LEN
    while off < len(data):
        if struct.unpack_from('<I', data, off)[0] == 0:
            break
        node, off = parse_node(data, off)
        roots.append(node)
    tail = data[off:]

    objs = next(n for n in roots if n['name'].startswith(b'Objects'))
    cons = next(n for n in roots if n['name'].startswith(b'Connections'))

    # Identify ids to remove: objects named `root` (Model + NodeAttribute).
    remove_ids = set()
    for c in objs['children']:
        oid, (head, tailcls) = obj_id_and_class(c)
        if oid is None:
            continue
        if head == b'root' and tailcls in (b'Model', b'NodeAttribute', b'Null'):
            remove_ids.add(oid)

    # Identify hips Model id (to reparent to scene) and root Model id.
    hips_id = None
    root_model_id = None
    for c in objs['children']:
        oid, (head, tailcls) = obj_id_and_class(c)
        if oid is None:
            continue
        if head == b'mixamorig:Hips' and tailcls == b'Model':
            hips_id = oid
        if head == b'root' and tailcls == b'Model':
            root_model_id = oid

    # 1. Objects: drop removed nodes.
    kept_objs = []
    for c in objs['children']:
        oid, _ = obj_id_and_class(c)
        if oid in remove_ids:
            continue
        kept_objs.append(c)
    objs['children'] = kept_objs

    # 2. Connections: drop links touching removed ids; reparent hips -> 0.
    kept_cons = []
    for c in cons['children']:
        tags = iter_tags(c['props'])
        vals = [struct.unpack('<q', v)[0] for tg, v in tags if tg == b'L']
        if len(vals) < 2:
            kept_cons.append(c)
            continue
        child, parent = vals[0], vals[1]
        if child in remove_ids or parent in remove_ids:
            if child == hips_id and parent == root_model_id:
                c['props'] = rewrite_l_props(c['props'], 0, None)
                kept_cons.append(c)
            continue
        kept_cons.append(c)
    cons['children'] = kept_cons

    # 3. BindPose: drop root's PoseNode, decrement NbPoseNodes.
    for c in objs['children']:
        tags = iter_tags(c['props'])
        if len(tags) < 2 or not tags[1][1].endswith(b'Pose'):
            continue
        kept_pose = []
        nb_nodes = None
        for ch in c['children']:
            if ch['name'] == b'NbPoseNodes':
                nb_nodes = ch
                continue
            if ch['name'] == b'PoseNode':
                node_id = None
                for sub in ch['children']:
                    if sub['name'] != b'Node':
                        continue
                    for tg, v in iter_tags(sub['props']):
                        if tg == b'L':
                            node_id = struct.unpack('<q', v)[0]
                if node_id == root_model_id:
                    continue
            kept_pose.append(ch)
        if nb_nodes is not None:
            nb_nodes['props'] = patch_i_props(nb_nodes['props'], len(kept_pose) - 2)
            # NbPoseNodes sits after Type/Version: re-insert at index 2.
            kept_pose.insert(2, nb_nodes)
        c['children'] = kept_pose

    out = bytearray(header)
    base = HEADER_LEN
    for r in roots:
        buf, base = serialize_node(r, base)
        out += buf
    out += tail
    return bytes(out), sorted(remove_ids), hips_id, root_model_id


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    data = Path(src).read_bytes()
    out, removed, hips_id, root_id = remove_root_fbx(data)
    Path(dst).write_bytes(out)
    print('removed ids %s; reparented hips %s (was under root %s); %d -> %d bytes'
          % (removed, hips_id, root_id, len(data), len(out)))


if __name__ == '__main__':
    main()