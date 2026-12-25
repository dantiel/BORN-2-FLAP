"""Gobi desert scrub for Yunsha: saxaul, tamarisk, nitre bush, camel thorn,
feather grass, ephedra and sagebrush.

Built procedurally (matching the reeds/lotus pipeline) with the base at local
Z=0 so the shared height-scaled transform sits every plant exactly on the sand.
Species list follows the characteristic flora of the Gobi / Mongolia:

  - Haloxylon ammodendron  (saxaul)        leafless gnarled tree/shrub
  - Tamarix spp.           (tamarisk)      feathery pink-flushed shrub
  - Nitraria sibirica      (nitre bush)    spiny hummock-forming shrub
  - Alhagi sparsifolia     (camel thorn)   low spiny legume
  - Stipa gobica           (feather grass) pale tussock grass
  - Ephedra przewalskii    (ephedra)       jointed leafless green stems
  - Artemisia spp.         (sagebrush)     low gray-green rounded shrub

The pure-geometry helpers below are free of `unreal` imports so they can be
unit-tested standalone; `build()`/`plant()` pull in the editor API.
"""
import math
import random


# --------------------------------------------------------------------------
# Pure geometry (no `unreal` dependency)
# --------------------------------------------------------------------------

def _tapered_limb(v, t, p0, p1, r0, r1, sides=6, caps=True):
    """Add a tapered tube from p0 (radius r0) to p1 (radius r1)."""
    ax, ay, az = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
    length = math.sqrt(ax * ax + ay * ay + az * az)
    if length < 1e-6:
        return
    ax, ay, az = ax / length, ay / length, az / length
    if abs(az) < 0.9:
        ux, uy, uz = -ay, ax, 0.0
    else:
        ux, uy, uz = 1.0, 0.0, 0.0
    ul = math.sqrt(ux * ux + uy * uy + uz * uz)
    ux, uy, uz = ux / ul, uy / ul, uz / ul
    vx = ay * uz - az * uy
    vy = az * ux - ax * uz
    vz = ax * uy - ay * ux
    i0 = len(v)
    for j in range(sides):
        a = math.tau * j / sides
        ca, sa = math.cos(a), math.sin(a)
        v.append((p0[0] + r0 * (ca * ux + sa * vx),
                  p0[1] + r0 * (ca * uy + sa * vy),
                  p0[2] + r0 * (ca * uz + sa * vz)))
    i1 = len(v)
    for j in range(sides):
        a = math.tau * j / sides
        ca, sa = math.cos(a), math.sin(a)
        v.append((p1[0] + r1 * (ca * ux + sa * vx),
                  p1[1] + r1 * (ca * uy + sa * vy),
                  p1[2] + r1 * (ca * uz + sa * vz)))
    for j in range(sides):
        n = (j + 1) % sides
        t.extend([(i0 + j, i0 + n, i1 + n), (i0 + j, i1 + n, i1 + j)])
    if caps:
        for j in range(1, sides - 1):
            t.append((i0, i0 + j, i0 + j + 1))
            t.append((i1, i1 + j + 1, i1 + j))


def _blade(v, t, bx, by, bz, h, w, lean, yaw):
    """One crossed-quad grass/blade (reads from every viewing angle)."""
    ca, sa = math.cos(yaw), math.sin(yaw)
    tx, ty, tz = bx + lean * ca, by + lean * sa, bz + h
    w0, w1 = w, w * 0.25
    px, py = -sa, ca
    k = len(v)
    v.extend([(bx + px * w0, by + py * w0, bz),
              (bx - px * w0, by - py * w0, bz),
              (tx - px * w1, ty - py * w1, tz),
              (tx + px * w1, ty + py * w1, tz)])
    t.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])
    k = len(v)
    v.extend([(bx + ca * w0, by + sa * w0, bz),
              (bx - ca * w0, by - sa * w0, bz),
              (tx - ca * w1, ty - sa * w1, tz),
              (tx + ca * w1, ty + sa * w1, tz)])
    t.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])


def _saxaul(rng):
    """Gnarled leafless tree: short trunk + a few twisted limbs, each ending
    in a small fan of twigs (the rounded saxaul crown)."""
    v, t = [], []
    h = rng.uniform(300, 460)
    _tapered_limb(v, t, (0, 0, 0), (0, 0, h * 0.35), 9, 5)
    for _ in range(rng.randint(3, 5)):
        a = rng.uniform(0, math.tau)
        lean = rng.uniform(0.25, 0.55) * h
        bx, by = lean * math.cos(a), lean * math.sin(a)
        top = (bx, by, h * 0.6)
        _tapered_limb(v, t, (0, 0, h * 0.35), top, 4, 1.6, sides=5)
        # twig fan at limb tip
        for _ in range(rng.randint(2, 4)):
            a2 = rng.uniform(0, math.tau)
            tw = rng.uniform(0.12, 0.25) * h
            _tapered_limb(v, t, top, (top[0] + tw * math.cos(a2),
                                      top[1] + tw * math.sin(a2),
                                      top[2] + tw * rng.uniform(0.2, 0.5)),
                          rng.uniform(0.8, 1.4), 0.3, sides=4, caps=False)
    return v, t


def _tamarisk(rng):
    """Feathery shrub: a clump of thin wispy stems, each capped with a soft
    fan of very fine twigs (pinkish flower haze rendered via the material)."""
    v, t = [], []
    h = rng.uniform(200, 320)
    for _ in range(rng.randint(4, 6)):
        a = rng.uniform(0, math.tau)
        lean = rng.uniform(0.1, 0.3) * h
        bx, by = lean * math.cos(a), lean * math.sin(a)
        top = (bx, by, h * 0.8)
        _tapered_limb(v, t, (0, 0, 0), top, 2.5, 0.9, sides=5, caps=False)
        for _ in range(rng.randint(3, 5)):
            a2 = rng.uniform(0, math.tau)
            tw = rng.uniform(0.1, 0.22) * h
            _tapered_limb(v, t, top, (top[0] + tw * math.cos(a2),
                                      top[1] + tw * math.sin(a2),
                                      top[2] + tw * rng.uniform(0.1, 0.35)),
                          0.8, 0.15, sides=3, caps=False)
    return v, t


def _nitre_bush(rng):
    """Spiny mound shrub: short radiating spiny twigs from a central crown."""
    v, t = [], []
    h = rng.uniform(60, 120)
    for _ in range(rng.randint(8, 12)):
        a = rng.uniform(0, math.tau)
        lean = rng.uniform(0.3, 0.7) * h
        _tapered_limb(v, t, (0, 0, h * 0.2),
                      (lean * math.cos(a), lean * math.sin(a), h * rng.uniform(0.6, 0.9)),
                      1.6, 0.25, sides=4, caps=False)
    return v, t


def _camel_thorn(rng):
    """Low spiny legume: a few dry arching stems with sparse side thorns."""
    v, t = [], []
    h = rng.uniform(70, 140)
    for _ in range(rng.randint(5, 8)):
        a = rng.uniform(0, math.tau)
        lean = rng.uniform(0.4, 0.8) * h
        top = (lean * math.cos(a), lean * math.sin(a), h * rng.uniform(0.6, 1.0))
        _tapered_limb(v, t, (0, 0, 0), top, 1.4, 0.3, sides=4, caps=False)
        for _ in range(rng.randint(1, 3)):
            a2 = rng.uniform(0, math.tau)
            tw = rng.uniform(0.1, 0.2) * h
            _tapered_limb(v, t, top, (top[0] + tw * math.cos(a2),
                                      top[1] + tw * math.sin(a2),
                                      top[2] - tw * rng.uniform(0.1, 0.3)),
                          0.4, 0.12, sides=3, caps=False)
    return v, t


def _feather_grass(rng):
    """Pale tussock grass: many dry blades, some arcing outward."""
    v, t = [], []
    for _ in range(rng.randint(14, 20)):
        a = rng.uniform(0, math.tau)
        _blade(v, t, 0, 0, 0, rng.uniform(50, 90), rng.uniform(4, 7),
               rng.uniform(8, 26), a)
    return v, t


def _ephedra(rng):
    """Jointed leafless green stems: a few straight segmented twigs."""
    v, t = [], []
    h = rng.uniform(60, 130)
    for _ in range(rng.randint(4, 6)):
        a = rng.uniform(0, math.tau)
        lean = rng.uniform(0.08, 0.25) * h
        top = (lean * math.cos(a), lean * math.sin(a), h * rng.uniform(0.7, 1.0))
        # jointed look: two stacked segments with a slight radius step
        mid = (top[0] * 0.5, top[1] * 0.5, top[2] * 0.55)
        _tapered_limb(v, t, (0, 0, 0), mid, 1.4, 1.1, sides=5, caps=False)
        _tapered_limb(v, t, mid, top, 1.2, 0.35, sides=5, caps=False)
    return v, t


def _sagebrush(rng):
    """Low gray-green rounded shrub: a dome of short radiating blades."""
    v, t = [], []
    h = rng.uniform(50, 110)
    for _ in range(rng.randint(12, 18)):
        a = rng.uniform(0, math.tau)
        _blade(v, t, 0, 0, h * 0.1, h * rng.uniform(0.5, 0.9),
               rng.uniform(3, 6), rng.uniform(4, 14), a)
    return v, t


_SPECIES = [
    ('saxaul', _saxaul, (0.58, 0.55, 0.42), (250, 460)),
    ('tamarisk', _tamarisk, (0.52, 0.44, 0.40), (200, 320)),
    ('nitre', _nitre_bush, (0.44, 0.42, 0.32), (60, 120)),
    ('camelthorn', _camel_thorn, (0.52, 0.50, 0.42), (70, 140)),
    ('feathergrass', _feather_grass, (0.74, 0.68, 0.52), (50, 90)),
    ('ephedra', _ephedra, (0.42, 0.50, 0.35), (60, 130)),
    ('sagebrush', _sagebrush, (0.55, 0.55, 0.50), (50, 110)),
]


def build(mesh, material):
    """Create the desert plant static meshes. `mesh`/`material` are the factory
    helpers from create_yunsha_map. Returns {name: (mesh, (lo_cm, hi_cm))}."""
    import unreal as u  # local import so the geometry helpers stay importable
    plants = {}
    for name, builder, tint, size in _SPECIES:
        rng = random.Random(hash(name) & 0xffffffff)
        verts, tris = builder(rng)
        mat = material('Desert' + name.capitalize(), tint)
        sm = mesh('Desert' + name.capitalize(), verts, tris, mat,
                  False, recompute_normals=True)
        plants[name] = (sm, size)
    return plants


# --------------------------------------------------------------------------
# Scatter
# --------------------------------------------------------------------------

def plant(ground, plants):
    """Scatter desert scrub in a handful of named patches across the Yunsha
    desert — around the oasis rim and a few dry basins/wadis — never across the
    whole map, never into the water or the lush oasis/lake or the palace."""
    import unreal as u
    rng = random.Random(991708)

    def lake_radius(x, y):
        return math.hypot(x / 15600.0, (y + 52000.0) / 9600.0)

    def clear(x, y):
        if ground(x, y) <= 0.0:
            return False
        # keep out of the lush oasis bank and the palace promenade
        if lake_radius(x, y) < 1.4:
            return False
        if abs(x - 13000) < 6800 and -74500 < y < -30500:
            return False
        if math.hypot(x - 2500, y + 48500) < 3200:
            return False
        return True

    # (cx, cy, radius) — sparse ring just outside the oasis, plus a few dry
    # basins/wadis further out. Chosen inside the 6 km playable desert.
    patches = [
        ('oasis rim N', -22000, -30000, 9000, 120),
        ('oasis rim W', -30000, -56000, 8000, 120),
        ('oasis rim E', 26000, -56000, 8000, 120),
        ('dry wadi N', -90000, 30000, 16000, 260),
        ('dry wadi E', 110000, 70000, 17000, 300),
        ('dry basin S', 140000, -120000, 15000, 260),
        ('dry basin W', -180000, -30000, 15000, 240),
        ('gravel flat', 70000, 160000, 14000, 220),
        ('foothills', -220000, 90000, 14000, 220),
    ]

    # species mix weights (feather grass & sagebrush dominate; saxaul is a
    # sparse accent tree, matching real Gobi sparse cover)
    weights = [('feathergrass', 40), ('sagebrush', 24), ('ephedra', 14),
               ('nitre', 12), ('camelthorn', 12), ('tamarisk', 7), ('saxaul', 4)]
    names = [w[0] for w in weights]
    wsum = sum(w[1] for w in weights)

    batches = {}
    for name, (sm, size) in plants.items():
        a = u.EditorLevelLibrary.spawn_actor_from_class(u.Born2FlapYunshaBatch, u.Vector())
        a.set_actor_label('Yunsha desert ' + name)
        a.tags = ['Yunsha', 'YunshaDesertFlora']
        c = a.instances
        c.set_static_mesh(sm)
        c.set_collision_profile_name('BlockAll' if name == 'saxaul' else 'NoCollision')
        batches[name] = (c, sm)

    for label, cx, cy, radius, count in patches:
        placed = 0
        for _ in range(count * 40):
            if placed >= count:
                break
            a = rng.uniform(0, math.tau)
            r = radius * math.sqrt(rng.random())
            x = cx + r * math.cos(a)
            y = cy + r * math.sin(a)
            if not clear(x, y):
                continue
            roll = rng.random()
            acc = 0
            name = names[-1]
            for n, w in weights:
                acc += w
                if roll <= acc / wsum:
                    name = n
                    break
            c, sm = batches[name]
            lo, hi = plants[name][1]
            h = rng.uniform(lo, hi)
            bounds = sm.get_bounds()
            s = h / max(1.0, 2 * bounds.box_extent.z)
            z = ground(x, y) - s * (bounds.origin.z - bounds.box_extent.z)
            c.add_instance(u.Transform(
                location=u.Vector(x, y, z),
                rotation=u.Rotator(yaw=rng.uniform(0, 360)),
                scale=u.Vector(s, s, s)), False)
            placed += 1
        u.log('YUNSHA_DESERT_FLORA %s %d/%d' % (label, placed, count))
