"""Split the modular columns library into individually-placeable column meshes.

UE's glTF importer merges every mesh in a GLB into a single StaticMesh, which
would trap all 12 columns of the library in one grid. This prepare step emits
one GLB per column (baked to its own base-centred origin) so the placement
module can compose colonnades freely. Pure Python + numpy; no editor.

Run:  python Tools/prepare_yunsha_atlantean.py
"""
import json
import struct
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[1] / 'Saved' / 'YunshaSource'
SRC = ROOT / 'columns_library.glb'


def load_glb(path):
    raw = path.read_bytes()
    assert raw[:4] == b'glTF', path
    length = struct.unpack_from('<I', raw, 12)[0]
    doc = json.loads(raw[20:20 + length])
    binary = raw[28 + length:]
    return doc, binary


def read_accessor(doc, binary, idx):
    a = doc['accessors'][idx]
    v = doc['bufferViews'][a['bufferView']]
    dtype = {5126: '<f4', 5125: '<u4', 5123: '<u2', 5121: 'u1'}[a['componentType']]
    dim = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
    item = np.dtype(dtype).itemsize
    off = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.ndarray((a['count'], dim), dtype=dtype, buffer=binary, offset=off,
                      strides=(v.get('byteStride', item * dim), item)).copy()


def node_matrix(doc, i):
    n = doc['nodes'][i]
    if 'matrix' in n:
        return np.array(n['matrix']).reshape(4, 4).T
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    R = np.array([[1 - 2*(y*y + z*z), 2*(x*y - z*w), 2*(x*z + y*w)],
                  [2*(x*y + z*w), 1 - 2*(x*x + z*z), 2*(y*z - x*w)],
                  [2*(x*z - y*w), 2*(y*z + x*w), 1 - 2*(x*x + y*y)]])
    M = np.eye(4)
    M[:3, :3] = R @ np.diag(n.get('scale', [1, 1, 1]))
    M[:3, 3] = n.get('translation', [0, 0, 0])
    return M


def world_matrix(doc, i, parent):
    M = parent @ node_matrix(doc, i)
    return M


def collect(doc, i, parent):
    """Return list of (mesh_index, world_matrix) for node i and descendants."""
    M = world_matrix(doc, i, parent)
    out = []
    if 'mesh' in doc['nodes'][i]:
        out.append((doc['nodes'][i]['mesh'], M))
    for c in doc['nodes'][i].get('children', []):
        out += collect(doc, c, M)
    return out


def build_glb(meshes, materials, textures, images, samplers, image_blobs):
    """Assemble a minimal GLB from baked mesh dicts + shared material/texture data."""
    output = bytearray()
    views = []
    accessors = []

    def block(data):
        output.extend(b'\0' * (-len(output) % 4))
        views.append(dict(buffer=0, byteOffset=len(output), byteLength=len(data)))
        output.extend(data)
        return len(views) - 1

    def write_accessor(values, kind, component=5126, minmax=None):
        dtype = '<u4' if component == 5125 else ('<u2' if component == 5123 else '<f4')
        a = dict(bufferView=block(np.ascontiguousarray(values).astype(dtype).tobytes()),
                 componentType=component, count=len(values), type=kind)
        if kind == 'VEC3':
            arr = np.asarray(values, dtype='<f4')
            a.update(min=arr.min(axis=0).tolist(), max=arr.max(axis=0).tolist())
        accessors.append(a)
        return len(accessors) - 1

    new_meshes = []
    for md in meshes:
        prims = []
        for prim in md['primitives']:
            attrs = {}
            for k, arr in prim['attributes'].items():
                attrs[k] = write_accessor(arr, {1: 'SCALAR', 2: 'VEC2', 3: 'VEC3', 4: 'VEC4'}[arr.shape[1]])
            idx = prim['indices']
            prims.append(dict(attributes=attrs,
                              indices=write_accessor(idx.reshape(-1, 1), 'SCALAR', 5125),
                              material=prim.get('material'),
                              mode=prim.get('mode', 4)))
        new_meshes.append(dict(primitives=prims))

    # images: copy their bytes into the new binary blob, re-pointing bufferViews
    new_images = []
    for img in images:
        bv = img.get('bufferView')
        data = image_blobs[img['bufferView']]
        new_images.append(dict(mimeType=img.get('mimeType'), name=img.get('name'),
                               bufferView=block(data)))
    new_textures = []
    for t in textures:
        nt = dict(sampler=t.get('sampler'), source=t.get('source'))
        new_textures.append(nt)
    doc = dict(asset=dict(version='2.0'),
               buffers=[dict(byteLength=len(output))],
               bufferViews=views, accessors=accessors,
               meshes=new_meshes, materials=materials,
               textures=new_textures, images=new_images,
               samplers=samplers,
               nodes=[dict(mesh=i, name=f'mesh_{i}') for i in range(len(new_meshes))],
               scenes=[dict(nodes=list(range(len(new_meshes))))],
               scene=0)
    encoded = json.dumps(doc, separators=(',', ':')).encode()
    encoded += b' ' * (-len(encoded) % 4)
    blob = bytes(output) + b'\0' * (-len(output) % 4)
    total = 28 + len(encoded) + len(blob)
    header = struct.pack('<III', 0x46546c67, 2, total)
    return header + struct.pack('<II', len(encoded), 0x4e4f534a) + encoded \
        + struct.pack('<II', len(blob), 0x004e4942) + blob


def main():
    doc, binary = load_glb(SRC)
    scene = doc.get('scene', 0)
    roots = doc['scenes'][scene].get('nodes', [])
    # (mesh_index, world_matrix) for every mesh node in the scene graph
    entries = []
    for r in roots:
        entries += collect(doc, r, np.eye(4))

    # image bytes (shared across all columns)
    image_blobs = {}
    for img in doc.get('images', []):
        bv = img['bufferView']
        v = doc['bufferViews'][bv]
        image_blobs[bv] = binary[v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']]

    # retain the shared material / texture / image / sampler tables verbatim
    materials = doc.get('materials', [])
    textures = doc.get('textures', [])
    images = doc.get('images', [])
    samplers = doc.get('samplers', [])

    emitted = []
    for mi, M in entries:
        mesh = doc['meshes'][mi]
        raw = mesh.get('name', f'mesh_{mi}')
        # prefab_column_ionic_2_LOD0_Material_columns_final_0 -> column_ionic_2
        import re
        m = re.match(r'prefab_column_(\w+?)_(\d)_', raw)
        name = f'column_{m.group(1)}_{m.group(2)}' if m else re.sub(r'[^A-Za-z0-9_]+', '_', raw)
        # base = min-Y, centred X/Z; column then extends up (+Y in glTF, +Z in UE)
        allpos = []
        for prim in mesh['primitives']:
            pos = read_accessor(doc, binary, prim['attributes']['POSITION'])
            pos = (np.c_[pos, np.ones(len(pos))] @ M.T)[:, :3]
            allpos.append(pos)
        concat = np.concatenate(allpos, axis=0)
        minv, maxv = concat.min(axis=0), concat.max(axis=0)
        center_x = (minv[0] + maxv[0]) / 2
        center_z = (minv[2] + maxv[2]) / 2
        base_y = minv[1]
        shift = np.array([center_x, base_y, center_z])

        baked_prims = []
        for prim in mesh['primitives']:
            pos = read_accessor(doc, binary, prim['attributes']['POSITION'])
            pos = (np.c_[pos, np.ones(len(pos))] @ M.T)[:, :3] - shift
            attrs = {'POSITION': pos}
            # normals: rotate by inverse-transpose of the linear part, renormalise
            if 'NORMAL' in prim['attributes']:
                nrm = read_accessor(doc, binary, prim['attributes']['NORMAL'])
                R = M[:3, :3]
                try:
                    nt = np.linalg.inv(R).T
                except np.linalg.LinAlgError:
                    nt = np.eye(3)
                nrm = nrm @ nt.T
                nrm = nrm / np.maximum(np.linalg.norm(nrm, axis=1)[:, None], 1e-10)
                attrs['NORMAL'] = nrm
            if 'TEXCOORD_0' in prim['attributes']:
                attrs['TEXCOORD_0'] = read_accessor(doc, binary, prim['attributes']['TEXCOORD_0'])
            if 'COLOR_0' in prim['attributes']:
                attrs['COLOR_0'] = read_accessor(doc, binary, prim['attributes']['COLOR_0'])
            idx = read_accessor(doc, binary, prim['indices']).reshape(-1)
            # flip winding if the world transform has negative determinant
            if np.linalg.det(M[:3, :3]) < 0:
                idx = idx.reshape(-1, 3)[:, [0, 2, 1]].reshape(-1)
            baked_prims.append(dict(attributes=attrs, indices=idx,
                                    material=prim.get('material'), mode=prim.get('mode', 4)))

        out = ROOT / f'{name}.glb'
        out.write_bytes(build_glb([dict(primitives=baked_prims)], materials, textures,
                                  images, samplers, image_blobs))
        emitted.append((name, (maxv - minv).tolist()))
        print(f'{name:42s} size=({maxv[0]-minv[0]:.2f},{maxv[1]-minv[1]:.2f},{maxv[2]-minv[2]:.2f})')

    (ROOT / 'columns_split.json').write_text(json.dumps(emitted, indent=2), encoding='utf-8')
    print(f'SPLIT {len(emitted)} columns')


if __name__ == '__main__':
    main()