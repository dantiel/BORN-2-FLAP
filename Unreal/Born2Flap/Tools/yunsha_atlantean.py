"""Atlantean dressing of the Yunsha grotto society (Greek + Egyptian + organic).

Composes the imported modular kit into temple facades (columns, arch, cornice,
altar), a flight-platform forum (circle mosaic, column ring, mirrored Icarus
statues, Hermes, altar), hero spiral columns, and faint sandstone-tinted wall
bands. All positions are Unreal centimetres; the escarpment lives at x=-80000
offset from the generation-space origin.
"""
import math
import unreal as u

SHIFT = -80000


def _dims(sm):
    b = sm.get_bounds()
    return (2 * b.box_extent.x, 2 * b.box_extent.y, 2 * b.box_extent.z)


def _place_width(actor, label, sm, x, y, z, width, yaw=0, tags=()):
    """Place scaled so the horizontal span equals `width` (base at z)."""
    b = sm.get_bounds()
    w_native = 2 * max(b.box_extent.x, b.box_extent.y)
    s = width / w_native
    angle = math.radians(yaw)
    ox = s * (b.origin.x * math.cos(angle) - b.origin.y * math.sin(angle))
    oy = s * (b.origin.x * math.sin(angle) + b.origin.y * math.cos(angle))
    return actor(label, sm, (x - ox, y - oy, z - s * (b.origin.z - b.box_extent.z)), (s, s, s), yaw, tags=tags)


def _wall_material(material, expr, link, out, scalar, color, wall_texture):
    """Faint sandstone-tinted wall: authored relief texture x sandstone tint."""
    mat = material('AtlanteanWall', (0.62, 0.52, 0.40))
    M = u.MaterialEditingLibrary
    M.delete_all_material_expressions(mat)
    uv = expr(mat, 'TextureCoordinate')
    sample = expr(mat, 'TextureSample', texture=wall_texture)
    link(uv, sample, 'UVs')
    tint = color(mat, (0.62, 0.52, 0.40))
    mul = expr(mat, 'Multiply')
    link(sample, mul, 'A', 'RGB')
    link(tint, mul, 'B')
    out(mul, 'BASE_COLOR')
    out(scalar(mat, 0.9), 'ROUGHNESS')
    M.recompile_material(mat)
    u.EditorAssetLibrary.save_loaded_asset(mat)
    return mat


def build(imported, place_asset, actor, material, mesh, ground, front,
          living, temples, forum, expr, link, out, scalar, color):
    rng = __import__('random').Random(221022)

    # --- retained assets ---
    col_ionic = imported('ColumnIonic1')
    col_corinthian = imported('ColumnCorinthian1')
    col_tuscan = imported('ColumnTuscan1')
    col_scamozzi = imported('ColumnScamozzi1')
    spiral = imported('SpiralColumn')
    mosaic = imported('ForumMosaic')
    arch = imported('ArchTemple')
    cornice = imported('Cornice')
    icarus = imported('Icarus')
    hermes = imported('Hermes')
    altar = imported('GreekAltar')
    wall = imported('GreekWall')
    carved_door = imported('CarvedDoor')
    stone_arch = imported('StoneArch')

    columns = [col_ionic, col_corinthian, col_tuscan, col_scamozzi]

    # --- faint sandstone wall tint ---
    wall_tex = None
    for p in u.EditorAssetLibrary.list_assets('/Game/WorldAssets/Yunsha/GreekWall'):
        o = u.load_asset(p)
        if isinstance(o, u.Texture2D):
            wall_tex = o
            break
    faint = _wall_material(material, expr, link, out, scalar, color, wall_tex) if wall_tex else material('AtlanteanWall', (0.62, 0.52, 0.40))

    def facade(idx, cy, cz, ry, rz, depth):
        mx = front(cy, cz) + SHIFT              # mouth x (world)
        fx = mx - depth * 0.45                  # facade line, inside the alcove
        col_h = rz * 0.92
        n = 4
        style = idx % 4
        for j in range(n):
            t = (j - (n - 1) / 2) / ((n - 1) / 2)
            y = cy + t * ry * 0.70
            a = place_asset('Atlantean temple %d column %d' % (idx, j),
                            columns[(style + j) % 4], fx, y, cz, col_h, yaw=0,
                            tags=['YunshaAtlantean'])
        # arch set into the rock behind the portico
        place_asset('Atlantean temple %d arch' % idx, arch, fx - 220, cy, cz,
                    rz * 1.55, yaw=90, tags=['YunshaAtlantean'])
        # cornice beam across the column tops
        _place_width(actor, 'Atlantean temple %d cornice' % idx, cornice, fx, cy,
                     cz + col_h * 0.92, ry * 1.5, yaw=90, tags=('YunshaAtlantean',))
        # altar on the alcove floor
        place_asset('Atlantean temple %d altar' % idx, altar, fx - depth * 0.30,
                    cy, cz, rz * 0.34, yaw=0, tags=['YunshaAtlantean'])

    # --- hero spiral columns guard the temple entrances ---
    for idx, (cy, cz, ry, rz, depth) in enumerate(temples):
        facade(idx, cy, cz, ry, rz, depth)
        mx = front(cy, cz) + SHIFT
        for side in (-1, 1):
            place_asset('Spiral column %d %d' % (idx, side), spiral,
                        mx + 260, cy + side * ry * 0.95, cz, rz * 1.05, yaw=0,
                        tags=['YunshaAtlantean'])

    # --- the flight-platform forum ---
    cy, cz, ry, rz, depth = forum
    mx = front(cy, cz) + SHIFT
    centre = (mx - depth * 0.50, cy, cz)
    cx, cyy, ccz = centre
    # circle mosaic floor (scaled to the recess, flat)
    _place_width(actor, 'Forum circle mosaic', mosaic, cx, cyy, ccz - 60, ry * 0.72,
                 yaw=0, tags=('YunshaAtlantean', 'YunshaForum'))
    # column ring
    ring = 10
    for j in range(ring):
        ang = math.tau * j / ring
        y = cyy + ry * 0.52 * math.cos(ang)
        x = cx + ry * 0.52 * math.sin(ang)
        place_asset('Forum ring column %d' % j, columns[j % 4], x, y, ccz,
                    rz * 0.42, yaw=0, tags=['YunshaAtlantean'])
    # mirrored Icarus statues flanking the centre
    for side, ang in ((0, 0), (1, math.pi)):
        y = cyy + ry * 0.30 * math.cos(ang)
        x = cx + ry * 0.30 * math.sin(ang)
        place_asset('Forum Icarus %d' % side, icarus, x, y, ccz, rz * 0.72,
                    yaw=math.degrees(ang), tags=['YunshaAtlantean'])
    # Hermes Trismegistus at the centre (the Atlantean sage)
    place_asset('Forum Hermes', hermes, cx, cyy, ccz, rz * 0.80, yaw=180,
                tags=['YunshaAtlantean'])
    # small altar before Hermes
    place_asset('Forum altar', altar, cx - ry * 0.22, cyy, ccz, rz * 0.26,
                yaw=0, tags=['YunshaAtlantean'])

    # --- faint sandstone wall bands: texture relief on the cliff face ---
    for idx, (cy, cz, ry, rz, depth) in enumerate(temples):
        mx = front(cy, cz) + SHIFT
        band = _place_width(actor, 'Atlantean wall band %d' % idx, wall, mx + 40, cy,
                            cz + rz * 0.55, ry * 1.9, yaw=90, tags=('YunshaAtlantean',))
        band.static_mesh_component.set_material(0, faint)

    # --- carved doors set into a few living grottoes ---
    for idx in (0, 7, 15, 23, 31):
        cy, cz, ry, rz, depth = living[idx]
        mx = front(cy, cz) + SHIFT
        place_asset('Carved door %d' % idx, carved_door, mx - depth * 0.55, cy, cz,
                    rz * 0.9, yaw=0, tags=['YunshaAtlantean'])

    return temples