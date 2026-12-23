"""Strip the scene-dressing objects out of the modular apartment FBX.

The `modernresidentialappartmentbuilding` FBX ships a product-viz scene: the
apartment block PLUS a large flat ground plane and two tall backdrop walls
(Cylinder.001 / Cylinder.002 / Plane.013).  Importing the whole file would
place 13 stacked ground planes + backdrops in Shiomori Bay, so this drops
those three objects (Model + Geometry + their OO connections) and re-counts
the Definitions ObjectType totals, leaving a clean single-building FBX.

Pure Python — no UnrealEditor needed.  Run before map regeneration:

    python Tools/fbx_strip_apartment.py

Reads  G:\\Downloads\\modernresidentialappartmentbuilding\\Untitled.fbx
Writes Unreal/Born2Flap/Saved/ShiomoriSource/apartment_block.fbx
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fbx_filter_meshes import filter_fbx, object_meta, parse_roots, find_child_by_name
from fbx_rename_bones import parse_node, serialize_node, HEADER_LEN, _TAG_FIXED, _TAG_ARRAY

SRC = Path(r'G:\Downloads\modernresidentialappartmentbuilding\Untitled.fbx')
DST = Path(__file__).resolve().parents[1] / 'Saved' / 'ShiomoriSource' / 'apartment_block.fbx'

# The three scene-dressing objects (identified by their out-of-building bounds:
# a 157 m backdrop, a 68 m backdrop, and the 51.7 x 44.8 m flat ground plane).
DROP = {'Cylinder.001', 'Cylinder.002', 'Plane.013'}


def _read_props(props):
    cur, n, out = 0, len(props), []
    while cur < n:
        tag = props[cur:cur + 1]; cur += 1
        if tag in _TAG_FIXED:
            fmt = {b'Y': '<h', b'C': 'B', b'I': '<i', b'F': '<f', b'D': '<d', b'L': '<q'}[tag]
            out.append((tag.decode(), struct.unpack_from(fmt, props, cur)[0]))
            cur += _TAG_FIXED[tag]
        elif tag in (b'S', b'R'):
            ln = struct.unpack_from('<I', props, cur)[0]; cur += 4
            out.append((tag.decode(), bytes(props[cur:cur + ln]))); cur += ln
        elif tag in _TAG_ARRAY:
            arrlen, enc, cl = struct.unpack_from('<III', props, cur); cur += 12 + cl
            out.append((tag.decode(), arrlen))
        else:
            out.append(('?', tag)); cur = n
    return out


def _patch_unit_scale(data):
    """Rewrite GlobalSettings.UnitScaleFactor 1.0 -> 100.0.

    The BlenderKit export stores metre geometry but flags UnitScaleFactor=1.0
    (i.e. cm), so Unreal would import a ~20 cm dollhouse.  Setting the factor to
    100 makes Unreal treat the metre geometry as such (1 unit = 100 cm = 1 m).
    """
    header = data[:HEADER_LEN]
    roots = []
    off = HEADER_LEN
    while off < len(data):
        if struct.unpack_from('<I', data, off)[0] == 0:
            break
        node, off = parse_node(data, off)
        roots.append(node)
    tail = data[off:]
    changed = [0]

    def rewrite_double(props, newval):
        cur, n, out = 0, len(props), bytearray()
        while cur < n:
            tag = props[cur:cur + 1]; cur += 1
            out += tag
            if tag in _TAG_FIXED:
                sz = _TAG_FIXED[tag]; out += props[cur:cur + sz]; cur += sz
            elif tag == b'D':
                out += struct.pack('<d', newval); cur += 8
            elif tag in (b'S', b'R'):
                ln = struct.unpack_from('<I', props, cur)[0]; cur += 4
                out += props[cur - 4:cur + ln]; cur += ln
            elif tag in _TAG_ARRAY:
                arrlen, enc, cl = struct.unpack_from('<III', props, cur)
                out += props[cur:cur + 12 + cl]; cur += 12 + cl
            else:
                raise ValueError('unknown tag %r' % tag)
        return bytes(out)

    def walk(node):
        node = dict(node)
        if node['name'] == b'P':
            props = _read_props(node['props'])
            if len(props) >= 2 and props[0][0] == 'S' and props[0][1] == b'UnitScaleFactor':
                node['props'] = rewrite_double(node['props'], 100.0)
                changed[0] += 1
        node['children'] = [walk(c) for c in node['children']]
        return node

    roots = [walk(r) for r in roots]
    out = bytearray(header)
    base = HEADER_LEN
    for r in roots:
        buf, base = serialize_node(r, base)
        out += buf
    out += tail
    assert changed[0] == 1, 'UnitScaleFactor patch found %d nodes' % changed[0]
    return bytes(out)


def main():
    assert SRC.exists(), 'Missing source FBX: ' + str(SRC)
    data = SRC.read_bytes()
    roots, _tail = parse_roots(data)
    objects = find_child_by_name(roots, b'Objects')
    assert objects is not None, 'No Objects section'

    # Keep every Mesh model (we only want to drop the named scene dressing), so
    # build the full keep-set and let `drop_names` remove exactly those three.
    mesh_names = set()
    for c in objects['children']:
        _uid, kind, name, cls = object_meta(c)
        if kind == 'Model' and cls == 'Mesh':
            mesh_names.add(name)

    out = filter_fbx(data, keep_models=mesh_names, drop_names=DROP)
    out = _patch_unit_scale(out)
    DST.parent.mkdir(parents=True, exist_ok=True)
    DST.write_bytes(out)
    print('APARTMENT_FBX_STRIPPED %s -> %s (%d -> %d bytes, kept %d mesh models, unit_scale=100)'
          % (SRC, DST, len(data), len(out), len(mesh_names)))


if __name__ == '__main__':
    main()