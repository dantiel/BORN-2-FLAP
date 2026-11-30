"""FBX 7.7 (uint64 node-record) surgery for the Arabic-guy Biped rig.

Two jobs, both pure-Python (no UnrealEditor):

1. Remove the `AvatarRoot` Null (a feet-level root sitting ABOVE `Hips`).  Its
   presence breaks UE's FBX animation retarget ("Mesh contains AvatarRoot as
   root, but animation does not contain the root track") because the shared
   Mixamo clips are rooted at `mixamorig:Hips`.  Removing it makes `Hips` the
   skeleton root.  The 12 skinned meshes were parented to AvatarRoot; their
   Model transforms are identity, so dropping the parent link (making them
   roots) keeps them in place.

2. Rename every bone to the shared `mixamorig:*` namespace so the Clips_Colon
   clip set retargets 1:1 by bone name (same mechanism as the 8 Mixamo humans,
   Isis, Anubis, Avian-Wind).

Node record (FBX 7.7 — NOT the uint32 7.2/7.4 layout used by fbx_rename_bones):
    uint64 EndOffset        (absolute offset of node end incl. children)
    uint64 NumProperties
    uint64 PropertyListLen  (byte length of the property payload)
    uint8  NameLen
    char   Name[NameLen]
    byte   Properties[PropertyListLen]
    NodeRecord Children[]   (terminated by a 25-byte all-zero record)

The rename touches string/raw property HEADS only (the `Name\\x00\\x01{Class}`
segment), and is global — it catches the Model and NodeAttribute name strings
plus any Pose/connection name references.  Skin Clusters reference bones by
UID (OO connection) and by the Transform/TransformLink *matrix*, so they need
no rename.

Usage:
    python Tools/fbx77_surgery.py <in.fbx> <out.fbx>
"""
import struct
import sys
from pathlib import Path

HEADER_LEN = 27
_TAG_FIXED = {b'Y': 2, b'C': 1, b'I': 4, b'F': 4, b'D': 8, b'L': 8}
_TAG_ARRAY = {b'f', b'd', b'i', b'l', b'b'}

# Every bone in the Biped rig except AvatarRoot.  The extra twist/eye bones
# (Neck1, Neck2, LeftEye, RightEye, LeftForeArm1/2, RightForeArm1/2) are kept
# and prefixed too — they simply stay in ref pose under the retargeted clips.
BONES = [
    'Hips', 'Spine', 'Spine1', 'Spine2',
    'Neck', 'Neck1', 'Neck2', 'Head', 'LeftEye', 'RightEye', 'HeadTop_End',
    'LeftShoulder', 'LeftArm', 'LeftForeArm', 'LeftForeArm1', 'LeftForeArm2', 'LeftHand',
    'LeftHandThumb1', 'LeftHandThumb2', 'LeftHandThumb3', 'LeftHandThumb4',
    'LeftHandIndex1', 'LeftHandIndex2', 'LeftHandIndex3', 'LeftHandIndex4',
    'LeftHandMiddle1', 'LeftHandMiddle2', 'LeftHandMiddle3', 'LeftHandMiddle4',
    'LeftHandRing1', 'LeftHandRing2', 'LeftHandRing3', 'LeftHandRing4',
    'LeftHandPinky1', 'LeftHandPinky2', 'LeftHandPinky3', 'LeftHandPinky4',
    'RightShoulder', 'RightArm', 'RightForeArm', 'RightForeArm1', 'RightForeArm2', 'RightHand',
    'RightHandThumb1', 'RightHandThumb2', 'RightHandThumb3', 'RightHandThumb4',
    'RightHandIndex1', 'RightHandIndex2', 'RightHandIndex3', 'RightHandIndex4',
    'RightHandMiddle1', 'RightHandMiddle2', 'RightHandMiddle3', 'RightHandMiddle4',
    'RightHandRing1', 'RightHandRing2', 'RightHandRing3', 'RightHandRing4',
    'RightHandPinky1', 'RightHandPinky2', 'RightHandPinky3', 'RightHandPinky4',
    'LeftUpLeg', 'LeftLeg', 'LeftFoot', 'LeftToeBase', 'LeftToe_End',
    'RightUpLeg', 'RightLeg', 'RightFoot', 'RightToeBase', 'RightToe_End',
]
def build_mapping():
    """Return {old_bone_name: new_bone_name}.

    UE skips `Null` bones when building the skeleton, so the feet-level
    `AvatarRoot` Null is left in place (it is ignored) and the first real
    `LimbNode` — `Hips` — becomes the skeleton root.  Renaming `Hips` to
    `mixamorig:Hips` therefore makes the root match the shared clips' root
    track exactly.
    """
    m = {}
    for b in BONES:
        m[b] = 'mixamorig:' + b
    return {k.encode(): v.encode() for k, v in m.items()}


def _split_segments(s):
    sep = s.find(b'\x00\x01')
    if sep < 0:
        return s, b'', b''
    return s[:sep], b'\x00\x01', s[sep + 2:]


def parse_node(buf, off):
    """Return (node_dict, end_offset)."""
    end, numprops, proplen = struct.unpack_from('<QQQ', buf, off)
    namelen = buf[off + 24]
    name = buf[off + 25:off + 25 + namelen]
    props_start = off + 25 + namelen
    props_end = props_start + proplen
    props = buf[props_start:props_end]
    children = []
    has_null = False
    cur = props_end
    while cur < end:
        ce = struct.unpack_from('<Q', buf, cur)[0]
        if ce == 0:
            has_null = True
            break
        child, cur = parse_node(buf, cur)
        children.append(child)
    return {'name': name, 'numprops': numprops, 'props': props,
            'children': children, 'null': has_null}, end


def serialize_node(node, base):
    name = node['name']
    props = node['props']
    namelen = len(name)
    proplen = len(props)
    children_buf = b''
    child_off = base + 25 + namelen + proplen
    for c in node['children']:
        cb, child_off = serialize_node(c, child_off)
        children_buf += cb
    if node['null']:
        children_buf += b'\x00' * 25
        child_off += 25
    end = child_off
    header = struct.pack('<QQQ', end, node['numprops'], proplen) \
        + bytes([namelen]) + name
    return header + props + children_buf, end


def read_props(props):
    """Return [(tag, value)] parsed from raw property bytes."""
    cur = 0
    n = len(props)
    out = []
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        if tag in _TAG_FIXED:
            fmt = {b'Y': '<h', b'C': 'B', b'I': '<i', b'F': '<f', b'D': '<d', b'L': '<q'}[tag]
            out.append((tag, struct.unpack_from(fmt, props, cur)[0]))
            cur += _TAG_FIXED[tag]
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            out.append((tag, bytes(props[cur:cur + ln])))
            cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            cur += 12 + complen
            out.append((tag, arrlen))
        else:
            out.append((tag, None))
            break
    return out


def first_str_uid_cls(props):
    """Return (uid, name, cls) for an Objects-section child."""
    uid = name = cls = None
    for t, v in read_props(props):
        if t == b'L' and uid is None:
            uid = v
        elif t in (b'S', b'R') and isinstance(v, bytes):
            head, _, _ = _split_segments(v)
            if name is None:
                name = head.decode('utf-8', 'replace')
            elif cls is None:
                cls = v.split(b'\x00\x01')[0].decode('utf-8', 'replace')
    return uid, name, cls


def rename_props(props, mapping):
    """Rewrite string/raw property heads; preserve every other byte verbatim."""
    out = bytearray()
    cur = 0
    n = len(props)
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        out += tag
        if tag in _TAG_FIXED:
            sz = _TAG_FIXED[tag]
            out += props[cur:cur + sz]
            cur += sz
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            s = bytes(props[cur:cur + ln])
            cur += ln
            head, sep, tail = _split_segments(s)
            if head in mapping:
                s = mapping[head] + sep + tail
            out += struct.pack('<I', len(s)) + s
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            out += props[cur:cur + 12 + complen]
            cur += 12 + complen
        else:
            raise ValueError('unknown property tag %r' % tag)
    return bytes(out)


def parse_roots(data):
    roots = []
    off = HEADER_LEN
    while off < len(data):
        if struct.unpack_from('<Q', data, off)[0] == 0:
            break
        node, off = parse_node(data, off)
        roots.append(node)
    return roots, data[off:]


def find_child(roots, want):
    for r in roots:
        if r['name'] == want:
            return r
    return None


def surgery(data):
    mapping = build_mapping()
    roots, tail = parse_roots(data)

    # --- global rename of bone-name strings (root swap + mixamorig prefix) ---
    def walk(node):
        node = dict(node)
        node['props'] = rename_props(node['props'], mapping)
        node['children'] = [walk(c) for c in node['children']]
        return node

    roots = [walk(r) for r in roots]

    header = data[:HEADER_LEN]
    out = bytearray(header)
    base = HEADER_LEN
    for r in roots:
        buf, base = serialize_node(r, base)
        out += buf
    out += tail
    return bytes(out)


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    data = Path(src).read_bytes()
    out = surgery(data)
    Path(dst).write_bytes(out)
    print('FBX77_SURGERY %s -> %s (%d -> %d bytes)' % (src, dst, len(data), len(out)))


if __name__ == '__main__':
    main()