"""Strip meshes from an FBX 7.x binary (uint32 node-record) file.

Anubis (and any AutoRig Pro production FBX) ships the whole scene: the skinned
body split into many Model/Geometry pairs PLUS weapons, wings, and every
AutoRig Pro control-shape mesh (Circles/Planes/Verts/bone-display meshes).
Importing that whole file as a skeletal mesh yields the "gigantic mess".

This tool removes every `Model` whose class is `Mesh` and whose name is NOT in
the keep-list, removes the `Geometry` objects bound to those models, removes
their skin `Deformer` (Skin + Clusters) transitively, drops every `OO`
connection that references a removed object, and re-counts the `Definitions`
ObjectType totals so the FBX stays valid.

Usage:
    python Tools/fbx_filter_meshes.py <in.fbx> <out.fbx> name1,name2,...

Pure Python — no UnrealEditor needed. Testable before the import step.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fbx_rename_bones import parse_node, serialize_node, HEADER_LEN, _split_segments

_TAG_FIXED = {b'Y': 2, b'C': 1, b'I': 4, b'F': 4, b'D': 8, b'L': 8}
_TAG_ARRAY = {b'f', b'd', b'i', b'l', b'b'}


def read_props(node):
    """Return [(tag, value)] parsed from a node's property bytes."""
    props = node['props']
    cur = 0
    n = len(props)
    out = []
    while cur < n:
        tag = props[cur:cur + 1]
        cur += 1
        if tag in _TAG_FIXED:
            fmt = {b'Y': '<h', b'C': 'B', b'I': '<i', b'F': '<f', b'D': '<d', b'L': '<q'}[tag]
            out.append((tag.decode(), struct.unpack_from(fmt, props, cur)[0]))
            cur += _TAG_FIXED[tag]
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]
            cur += 4
            out.append((tag.decode(), bytes(props[cur:cur + ln])))
            cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, complen = struct.unpack_from('<III', props, cur)
            cur += 12 + complen
            out.append((tag.decode(), arrlen))
        else:
            out.append(('?', tag))
            cur = n
    return out


def first_str(node):
    """Return (head, tail) of the first string property, or (None, None)."""
    for t, v in read_props(node):
        if t in ('S', 'R') and isinstance(v, bytes):
            head, sep, tail = _split_segments(v)
            return head.decode('utf-8', 'replace'), tail.decode('utf-8', 'replace')
    return None, None


def object_meta(node):
    """Return (uid, kind, name, cls) for an Objects-section child."""
    kind = node['name'].decode('utf-8', 'replace')
    uid = None
    name = None
    cls = None
    for t, v in read_props(node):
        if t == 'L' and uid is None:
            uid = v
        elif t in ('S', 'R') and isinstance(v, bytes):
            head, _, _ = _split_segments(v)
            if name is None:
                name = head.decode('utf-8', 'replace')
            elif cls is None:
                cls = v.decode('utf-8', 'replace')
    return uid, kind, name, cls


def find_child_by_name(roots, want):
    for r in roots:
        if r['name'] == want:
            return r
    return None


def parse_roots(data):
    roots = []
    off = HEADER_LEN
    while off < len(data):
        if struct.unpack_from('<I', data, off)[0] == 0:
            break
        node, off = parse_node(data, off)
        roots.append(node)
    return roots, data[off:]


def filter_fbx(data, keep_models, drop_names=None):
    """Return re-serialised FBX bytes with non-body meshes removed.

    keep_models: set of Model names (cls='Mesh') to retain.
    drop_names:  optional set of object names to remove regardless of kind
                 (used for weapon bones like Khopesh_Bone/Spear_Bone).
    """
    drop_names = set(drop_names or ())
    roots, tail = parse_roots(data)
    objects = find_child_by_name(roots, b'Objects')
    connections = find_child_by_name(roots, b'Connections')
    definitions = find_child_by_name(roots, b'Definitions')

    # --- index objects ---
    uid_meta = {}    # uid -> (kind, name, cls)
    uid_node = {}    # uid -> node
    for c in objects['children']:
        uid, kind, name, cls = object_meta(c)
        if uid is not None:
            uid_meta[uid] = (kind, name, cls)
            uid_node[uid] = c

    # --- index OO connections ---
    oo_links = []    # (child_uid, parent_uid)
    for c in connections['children']:
        props = read_props(c)
        if len(props) >= 3 and props[0][0] in ('S', 'R') and props[0][1] == b'OO':
            oo_links.append((props[1][1], props[2][1]))

    parent_of = {ch: pa for ch, pa in oo_links}
    children_of = {}
    for ch, pa in oo_links:
        children_of.setdefault(pa, []).append(ch)

    # --- decide what to drop ---
    drop = set()

    # 1. Mesh models not in the keep list (weapons / wings / control shapes).
    for uid, (kind, name, cls) in uid_meta.items():
        if kind == 'Model' and cls == 'Mesh' and name not in keep_models:
            drop.add(uid)

    # 1b. Explicitly dropped names (weapon bones) — any kind.
    for uid, (kind, name, cls) in uid_meta.items():
        if name in drop_names:
            drop.add(uid)

    # 2. Geometry bound to a dropped model.
    for uid, (kind, name, cls) in uid_meta.items():
        if kind == 'Geometry':
            pa = parent_of.get(uid)
            if pa is not None and pa in drop:
                drop.add(uid)

    # 3. Skin Deformers (Skin -> Clusters) attached to dropped geometry.
    changed = True
    while changed:
        changed = False
        for uid, (kind, name, cls) in uid_meta.items():
            if uid in drop:
                continue
            if kind == 'Deformer':
                pa = parent_of.get(uid)
                if pa is not None and pa in drop:
                    drop.add(uid)
                    changed = True

    # --- rebuild Objects ---
    objects['children'] = [
        c for c in objects['children']
        if object_meta(c)[0] not in drop
    ]

    # --- rebuild Connections (drop OO links touching removed objects) ---
    connections['children'] = [
        c for c in connections['children']
        if not (len(read_props(c)) >= 3
                and read_props(c)[0][0] in ('S', 'R')
                and read_props(c)[0][1] == b'OO'
                and (read_props(c)[1][1] in drop or read_props(c)[2][1] in drop))
    ]

    # --- recount Definitions ObjectType totals ---
    # new uid set = objects not dropped
    kept = set(uid_meta) - drop
    type_counts = {}
    for uid in kept:
        kind = uid_meta[uid][0]
        type_counts[kind] = type_counts.get(kind, 0) + 1

    def recount(node):
        for c in node['children']:
            if c['name'] == b'ObjectType':
                typ = first_str(c)[0]
                if typ in type_counts:
                    for ch in c['children']:
                        if ch['name'] == b'Count':
                            ch['props'] = b'I' + struct.pack('<i', type_counts[typ])
            recount(c)

    recount(definitions)

    # --- re-serialise ---
    header = data[:HEADER_LEN]
    out = bytearray(header)
    base = HEADER_LEN
    for r in roots:
        buf, base = serialize_node(r, base)
        out += buf
    out += tail
    return bytes(out)


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        sys.exit(1)
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    keep = set(sys.argv[3].split(','))
    data = src.read_bytes()
    out = filter_fbx(data, keep)
    dst.write_bytes(out)
    print('FILTER_FBX %s -> %s kept=%d models (%d -> %d bytes)'
          % (src, dst, len(keep), len(data), len(out)))


if __name__ == '__main__':
    main()