"""Murex cabritii terminal. Right handed model coordinates in metres, +Y airside.

Galbraith, Prusinkiewicz & Wyvill, sections 2.1 and 3. The web of the canal,
the scalloped last varix and both sides of the lip share the sweep grid.
Only the occupied portion of the final turn needs a lumen (paper Fig. 10).
"""
import math
from functools import lru_cache
from math import cos, sin, exp, radians, tau, pi

PHI = (1 + math.sqrt(5)) / 2
GOLDEN_ANGLE = tau / PHI**2
RHO, BETA, WHORLS = 1.3, radians(22.5), 7
VARIX = radians(116)
WHORL = 3 * VARIX
END = WHORLS * WHORL
D_OVER_R = (RHO - 1) / ((RHO + 1) * sin(BETA))
R0 = 0.2
MODEL_METRES = 53.0
BODY_R = MODEL_METRES * R0 * RHO ** (END / tau)
BODY_X, AXIS_Y = -1240., -455.
AXIS_DIP = radians(-3)
AXIS_Z = 0.
# Orientation: lay the cone nearly flat and half-buried. A gentle negative dip
# keeps the spire (tail) just above grade while the aperture opens as a grand
# ground-level arch. The flip points the mouth upward as the opera-hall entrance.
SHELL_FLIP_Z = True
SHELL_GROUND = 0.
SHELL_SINK = 8.
MOUTH_ROLL = radians(5)
CANAL_LENGTH_RADII = 3.35
CANAL_VISIBLE_WHORLS = 4/3
CANAL_PROFILE_POWER = 4.
CANAL_TIP_RADIUS = .075
CANAL_TWIST = radians(21)
APERTURE_FLARE = .34
LIP_GROWTH_ARC = radians(41)
LUMEN_DEPTH = radians(71)
LUMEN_SCALE = .88
RADIAL_FULLNESS, AXIAL_FULLNESS = 1.18, .99
INNER_LIP_CANAL = .94
SPINE_BEND = radians(30)
SPINE_LENGTH = .78                 # in local generating-curve radii
SPINE_HALF_WIDTH = radians(5.8)
VARIX_HALF_WIDTH = radians(6)
RIDGE_HEIGHT = .115
RIBLET_AMPLITUDE = .078
BEAD_SETS = 5
BEAD_WIDTH = .12
CANAL_SPINE_LENGTH = .74           # in whorl radii
CANAL_SPINE_FIRST, CANAL_SPINE_LAST = .18, .90
CANAL_SPINE_WIDTH = .068
GROWTH_LINES = 13
OUTLINE_STEPS, STEPS_PER_SECTOR = 144, 60
CHAMBER_STEPS, LIP_STEPS = 42, 8
LEVEL_COUNT, LEVEL_SPACING, FLOOR_THICKNESS = 7, 5., .40
MEZZANINE_WIDTH = .50
FLOOR_SETBACK = radians(10)
PROMENADE_WIDTH = 9.
PARK = (-1280., -620., .28)
TOWER_DECK = (-1225., -343., 83.)
TOWER_CAB = (*TOWER_DECK[:2], 77.6)
TOWER_BASE = (-1236., -404., 0.)
GALLERY = (-1230., -352., 52.)
SCULPTURE_CENTER = (-1314., -642., .1)
SCULPTURE_HEIGHT, SCULPTURE_PLINTH_H = 4.5, .9
SCULPTURE_MARGIN = .40
GATE_LENGTHS = tuple(48 + 106 * PHI**(-.72*i) for i in range(6))
PLANE_LENGTHS, PLANE_SPANS = (62,52,44,36,29,24), (60,46,38,31,25,22)
GATE_STATIONS = (.0, .22, .42, .60, .77, .92)
GATE_FAN = .30
# Diffuse linear RGB. Age bands follow the generating curve on the outside.
CHALK = (.88, .75, .53)
OCHRE = (.44, .208, .076)
NACRE = (.97, .855, .72)
RIM_COLOR = (.91, .61, .32)
SHELL_ROUGHNESS = .47
PIGMENT_BANDS, PIGMENT_DRIFT, PIGMENT_GAIN = 8, .74, .82
RIM_STAIN = .32
# Organic window mosaic: a warped Voronoi field over the growth chart seeds
# opaque nacre, metallic panes and transparent glazing into one indexed wall.
CELLS_PER_VARIX = 8.5
CELLS_AROUND_OUTLINE = 15
CELL_SEAM = .083
CELL_WARP = .92
CLOUD_COVERAGE = .12
CELL_SEED_JITTER = .76
CELL_BRANCH_DENSITY = .35
MOSAIC_SEED = 290926
GLASS_CLOUD_METRES = 22.
# Metallic nacre palette: bronze, brass, champagne-gold, rose-gold, platinum.
# Warm pearly metallics only -- no gem hues. Drives both the opaque metallic
# panes and the big transparent glazing.
GLASS_BRONZE = (.34, .19, .09)
GLASS_BRASS = (.70, .55, .26)
GLASS_CHAMPAGNE = (.72, .56, .38)
GLASS_ROSEGOLD = (.66, .40, .35)
GLASS_PLATINUM = (.80, .80, .84)
LAMELLAE_PER_TURN, LAMELLA_CONTRAST = 144, .17
LAMELLA_WARP_PER_METRE = .37
# Tables 1 and 2, checked against the columns in the typeset PDF.
SPINES = (
    (), ((50,.8),), ((50,.9),), ((40,.8),(50,1.5),(60,.7)),
    ((20,.9),(30,.7),(40,1.5),(50,.64),(60,1.06)),
    ((-10,.55),(0,.8),(10,1.55),(20,.64),(30,.7),(40,.55),(50,.96),(60,.6)),
    tuple(zip(range(-90,81,10), (.55,.64,.55,1.14,.55,1.92,.55,.82,.55,1.44,.64,.64,.55,1.62,.72,.64,.55,.5))),
)
CANAL_ROWS = ((.96,.92,.84,.68,.45,.25),(.95,.99,.76,.51,.35,.28),(1.,.90,.92,.70,.60))
ANGLES = tuple(-pi + tau*i/OUTLINE_STEPS for i in range(OUTLINE_STEPS))


def mix(a, b, t):
    return tuple(x + (y-x)*t for x,y in zip(a,b))


def smooth(t):
    t = min(1., max(0., t))
    return t*t*(3-2*t)


def radius(theta):
    return MODEL_METRES * R0 * RHO**(theta/tau)


def world(axial, radial, azimuth):
    # Rigidly lay the scientific model on its side. H and R stay in metres.
    x = axial - BODY_R / math.tan(BETA)
    z = -radial*cos(azimuth)
    zz = AXIS_Z - x*sin(AXIS_DIP) + z*cos(AXIS_DIP)
    if SHELL_FLIP_Z:
        zz = 2 * SHELL_GROUND - zz
    return (BODY_X + x*cos(AXIS_DIP) + z*sin(AXIS_DIP),
            AXIS_Y - radial*sin(azimuth),
            zz + SHELL_SINK)


def pigment(a, theta, sector, bead, relief):
    phase = theta/VARIX*tau
    vein = cos(PIGMENT_BANDS*a + PIGMENT_DRIFT*sin(phase) + sin(3*a - phase))
    lines = cos(GROWTH_LINES*phase + sin(a*3))
    stain = smooth(.44 + .34*vein + .13*cos(phase + sector*GOLDEN_ANGLE)
                   + .09*lines) * PIGMENT_GAIN
    # Pigment UV: x carries the weathered-stain gradient (chalk -> ochre), y is
    # the polished-nacre weight (0 exterior, 1 inner lining). The material maps
    # this onto the metallic nacre palette instead of a flat RGB tint.
    stain *= 1 - min(.82, bead*.38 + relief*.43)
    return stain, 0.


def outline(theta, a, lining=False):
    """Meridian profile in the moving radial/axial plane, Table 1 angle a.
    The anterior lobe narrows and curls towards the columella as it lengthens.
    Returning its azimuth as well lets spine tips bend along the coil.
    """
    r = radius(theta)
    d = D_OVER_R*r
    progress = smooth((theta-END+CANAL_VISIBLE_WHORLS*WHORL)/(CANAL_VISIBLE_WHORLS*WHORL))
    flare = APERTURE_FLARE*smooth(1 - (END-theta)/LIP_GROWTH_ARC)
    c, s = cos(a), sin(a)
    lobe = max(0., -s)**CANAL_PROFILE_POWER
    neck = progress*lobe
    # The inner meridian retreats progressively from the canal down the throat.
    inner = smooth((END-theta)/FLOOR_SETBACK) if lining else 0.
    canal = neck * ((1-inner)*INNER_LIP_CANAL if lining else 1.)
    breadth = d*(1+flare)*(LUMEN_SCALE if lining else 1.)
    axial = r/math.tan(BETA) - breadth*AXIAL_FULLNESS*s + CANAL_LENGTH_RADII*r*canal
    radial = r*(1 - (1-CANAL_TIP_RADIUS)*canal) + breadth*RADIAL_FULLNESS*c*(1-canal)**2
    az = theta-END + MOUTH_ROLL + CANAL_TWIST*canal
    if lining:
        return world(axial, radial, az), (0., 1.)

    sector = min(WHORLS*3, max(1, round(theta/VARIX)))
    distance = abs(theta - sector*VARIX)
    ridge = exp(-(distance/VARIX_HALF_WIDTH)**2)
    # Compact conical profiles with a circular-arc centreline. Final tangent
    # turns by SPINE_BEND. Distinct bases fuse along the same varical ridge.
    local = distance / VARIX_HALF_WIDTH
    table = SPINES[(sector-1)//3]
    height = 0.
    if local < 1:
        for deg, relative in table:
            q = math.hypot((a-radians(deg))/SPINE_HALF_WIDTH, local)
            height = max(height, relative*max(0., 1-q))
    # Five beaded costae per interval. Fibonacci phasing shifts only the fine
    # beads within each riblet, leaving all measured varix positions intact.
    f = (theta/VARIX) % 1
    row = round(f*(BEAD_SETS+1))
    spacing = (f*(BEAD_SETS+1)-row)/BEAD_WIDTH
    bead = (exp(-spacing**2) if 0 < row <= BEAD_SETS else 0.)
    bead *= (.5+.5*cos((2*BEAD_SETS)*a + sin(row*GOLDEN_ANGLE)))**2
    relief = RIDGE_HEIGHT*ridge + RIBLET_AMPLITUDE*bead
    axial -= d*relief*s*(1-neck)
    radial += d*relief*c*(1-neck)
    # Parameter along the bent cone is normalized independently of its size.
    if height:
        # Find the dominating spine's undeformed length for the circular warp.
        rel = max(table, key=lambda it: it[1]*max(0., 1-math.hypot(
            (a-radians(it[0]))/SPINE_HALF_WIDTH, local)))[1]
        k = SPINE_BEND*height/rel
        arm = d*SPINE_LENGTH*rel/SPINE_BEND
        axial -= s*arm*sin(k)
        radial += c*arm*sin(k)
        az += arm*(1-cos(k))/radial
    if sector >= WHORLS*3-2 and local < 1 and c > 0 and s < 0:
        sizes = CANAL_ROWS[sector-(WHORLS*3-2)]
        for i, size in enumerate(sizes):
            station = CANAL_SPINE_FIRST + (CANAL_SPINE_LAST-CANAL_SPINE_FIRST)*i/(len(sizes)-1)
            u = max(0., 1-math.hypot((lobe-station)/CANAL_SPINE_WIDTH, local))
            arm = r*CANAL_SPINE_LENGTH*size/SPINE_BEND
            radial += arm*sin(SPINE_BEND*u)
            az += arm*(1-cos(SPINE_BEND*u))/radial
    return world(axial, radial, az), pigment(a,theta,sector,bead,height)
def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def scale(a, k):
    return tuple(x * k for x in a)


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def unit(a):
    return scale(a, 1 / max(1e-12, math.sqrt(sum(x*x for x in a))))


class Scene:
    def __init__(self):
        self.meshes = []
        self.instances = []
        self.gates = []
        self.landmarks = dict(tower_deck=TOWER_DECK, tower_cab=TOWER_CAB, gallery=GALLERY,
                              park=PARK)

    def mesh(self, name, vertices, triangles, material, tags=(), collision=True):
        faces = [t for t in triangles if sum(v*v for v in cross(
            sub(vertices[t[1]], vertices[t[0]]), sub(vertices[t[2]], vertices[t[0]]))) > 1e-12]
        self.meshes.append(dict(name=name, vertices=vertices, triangles=faces,
                                material=material, tags=list(tags), collision=collision))

    def grid(self, name, rows, material, tags=(), closed=False, collision=True):
        n = len(rows[0])
        vs = [p for row in rows for p in row]
        ts = []
        for j in range(len(rows)-1):
            for i in range(n if closed else n-1):
                a, b, c, d = j*n+i, j*n+(i+1)%n, (j+1)*n+i, (j+1)*n+(i+1)%n
                ts.extend(((a, b, c), (b, d, c)))
        self.mesh(name, vs, ts, material, tags, collision)

    def tube(self, name, points, radii, material, tags=(), sides=12, collision=True):
        rows = []
        for i, (p, radius) in enumerate(zip(points, radii)):
            tangent = unit(sub(points[min(i+1, len(points)-1)], points[max(0, i-1)]))
            reference = (0, 0, 1) if abs(tangent[2]) < .9 else (0, 1, 0)
            a = unit(cross(tangent, reference))
            b = unit(cross(tangent, a))
            rows.append([add(p, add(scale(a, radius*math.cos(k*math.tau/sides)),
                                    scale(b, radius*math.sin(k*math.tau/sides)))) for k in range(sides)])
        self.grid(name, rows, material, tags, closed=True, collision=collision)
        for index in (0, -1):
            ring = rows[index]
            self.mesh(name+('Base' if index == 0 else 'Tip'), [points[index]]+ring,
                      [(0, k+1, (k+1)%sides+1) for k in range(sides)], material, tags, collision)

    def item(self, kind, p, dimensions, yaw=0, tags=()):
        self.instances.append(dict(kind=kind, position=p, size=dimensions, yaw=yaw, tags=list(tags)))

    def beam(self, kind, a, b, width=.16, height=None):
        delta = sub(b, a)
        self.instances.append(dict(kind=kind, position=scale(add(a, b), .5),
                                   size=(math.sqrt(sum(v*v for v in delta)), width, height or width),
                                   direction=delta, yaw=0, tags=[]))

    def polygon(self, name, points, material, tags=(), collision=True):
        center = tuple(sum(p[k] for p in points)/len(points) for k in range(3))
        self.mesh(name, [center]+points, [(0, 1+i, 1+(i+1)%len(points)) for i in range(len(points))],
                  material, tags, collision)




def shell_surface(scene):
    # Walk the exterior from apex to mouth, roll back through the nacre lip,
    # then follow the chamber wall to its blind end. Every seam reuses IDs.
    verts, colors, tris = [], [], []
    def ring(points):
        start = len(verts)
        for p, color in points:
            verts.append(p)
            colors.append(color)
        if start:
            for i in range(OUTLINE_STEPS):
                a, b = start+i, start+(i+1)%OUTLINE_STEPS
                tris.extend(((a-OUTLINE_STEPS, b-OUTLINE_STEPS, a),
                             (b-OUTLINE_STEPS, b, a)))
    steps = 3*WHORLS*STEPS_PER_SECTOR
    for j in range(steps+1):
        theta = END*j/steps
        ring([outline(theta,a) for a in ANGLES])
    outer = verts[-OUTLINE_STEPS:]
    lining = [outline(END,a,True)[0] for a in ANGLES]
    for j in range(1,LIP_STEPS+1):
        w = pi*j/LIP_STEPS
        row = []
        for p,q in zip(outer,lining):
            x,y,z = mix(p,q,(1-cos(w))/2)
            roll = min(math.dist(p,q)/2, FLOOR_THICKNESS*4)*sin(w)
            row.append(((x,y-roll,z), mix((RIM_STAIN, 0.), (0., 1.), j/LIP_STEPS)))
        ring(row)
    for j in range(1,CHAMBER_STEPS+1):
        theta = END - LUMEN_DEPTH*j/CHAMBER_STEPS
        ring([outline(theta,a,True) for a in ANGLES])
    for start, reverse in ((0,True), (len(verts)-OUTLINE_STEPS,False)):
        section = verts[start:start+OUTLINE_STEPS]
        p = tuple(sum(col)/len(section) for col in zip(*section))
        tip = len(verts)
        verts.append(p)
        colors.append(colors[start])
        for i in range(OUTLINE_STEPS):
            a,b = start+i,start+(i+1)%OUTLINE_STEPS
            tris.append((tip,a,b) if reverse else (tip,b,a))
    # Grid order follows the inner normal in this coordinate convention.
    # Orient the entire closed component, including the return into the lumen.
    v0 = verts[0]
    signed = sum(sum(x*y for x,y in zip(sub(verts[a],v0),
                 cross(sub(verts[b],v0),sub(verts[c],v0)))) for a,b,c in tris)
    if signed < 0:
        tris = [(a,c,b) for a,b,c in tris]
    scene.meshes.append(dict(name='ShellBody', vertices=verts, triangles=tris,
        pigment_uvs=colors, material='ShellPorcelain', collision=True,
        tags=['MurexShell','MurexMainHall','MurexShellAxis','MurexSiphonalCanal']))


def cell_random(x, y, n):
    # Stable integer hash across negative stations and the closed meridian seam.
    v = (x*0x9E3779B1 + y*0x85EBCA77 + n*0x27D4EB2D + MOSAIC_SEED) & 0xffffffff
    v = (v ^ (v >> 16)) * 0x7FEB352D & 0xffffffff
    v = (v ^ (v >> 15)) * 0x846CA68B & 0xffffffff
    return (v ^ (v >> 16)) / 4294967296.


def mantle_cloud(u, v):
    a = tau * v / CELLS_AROUND_OUTLINE
    large = .44*u + 1.24*sin(a + .14*u) + .61*sin(2*a - .22*u)
    return (.53*sin(large) + .30*cos(2*a - .26*u + sin(large)) +
            .17*sin(4*a + .71*u + cos(large*PHI)))


@lru_cache(maxsize=16384)
def mantle_seeds(i, j):
    k = j % CELLS_AROUND_OUTLINE
    split = cell_random(i, k, 1) < CELL_BRANCH_DENSITY * (1 + .5*mantle_cloud(i, j))
    result = []
    for child in range(1 + int(split)):
        lane = 7 * child
        dx = .5 + CELL_SEED_JITTER * (cell_random(i, k, lane+2) - .5)
        dy = .5 + CELL_SEED_JITTER * (cell_random(i, k, lane+3) - .5)
        if split:
            dx = .5*dx + .5*child
        x, y = i + dx, j + dy
        cloud = mantle_cloud(x, y)
        salt = cell_random(i, k, lane+4)
        wet = cloud + CLOUD_COVERAGE + .47*(salt - .5) > 0
        hue = (.52 + .44*cloud + .23*(cell_random(i, k, lane+5) - .5)) % 1.
        tint = (hue, cell_random(i, k, lane+6))
        result.append((x, y, (i, k, child) if wet else None, tint))
    return result


@lru_cache(maxsize=32768)
def nearby_seeds(i, j):
    return tuple(s for x in range(i-2, i+3) for y in range(j-2, j+3)
                 for s in mantle_seeds(x, y))


def mantle_sample(u, v):
    a = tau * v / CELLS_AROUND_OUTLINE
    drift = mantle_cloud(u, v)
    x = u + CELL_WARP * (sin(a + .31*u) + .36*sin(3*a + .57*u + drift))
    y = v + CELL_WARP * (sin(.44*u + 2*a) + .28*cos(.83*u - a + drift))
    first = second = None
    d1 = d2 = float('inf')
    for s in nearby_seeds(math.floor(x), math.floor(y)):
        distance = (x - s[0])**2 + (y - s[1])**2
        if distance < d1:
            d2, second, d1, first = d1, first, distance, s
        elif distance < d2:
            d2, second = distance, s
    clearance = (d2 - d1) / (2*math.hypot(first[0]-second[0], first[1]-second[1]))
    key, tint = first[2:]
    field = clearance - CELL_SEAM if key is not None else -CELL_SEAM
    return key, (0. if abs(field) < .0015 else field), max(.001, clearance), tint


def sweep_angles():
    # Ring thetas matching shell_surface()'s vertex order: the flat exterior
    # sweep, then the nacre lip, then the chamber return.
    steps = 3 * WHORLS * STEPS_PER_SECTOR
    angles = [END * j / steps for j in range(steps + 1)]
    angles.extend([END] * LIP_STEPS)
    angles.extend(END - LUMEN_DEPTH * j / CHAMBER_STEPS for j in range(1, CHAMBER_STEPS + 1))
    return angles


def shell_chart():
    angles = sweep_angles()
    for j, theta in enumerate(angles):
        for a in ANGLES:
            # Solid nacre at the apex, along each varical ridge, and at the
            # blind end of the lumen. Elsewhere the growth chart seeds panes.
            if theta < VARIX or abs(math.remainder(theta, VARIX)) < .72*VARIX_HALF_WIDTH or j == len(angles)-1:
                yield None
            else:
                yield theta/VARIX*CELLS_PER_VARIX, (a/tau + .5)*CELLS_AROUND_OUTLINE
    # The two cap fans add one centroid vertex each: solid nacre, no window.
    yield None
    yield None


def mosaic(mesh, chart):
    """Embed the warped Voronoi panes into the existing triangles. Split an
    edge once for both neighbours. Glass, shell and the inset branching seams
    remain one indexed wall with exactly one surface at each location."""
    vertices = mesh['vertices']
    uvs = mesh.get('pigment_uvs')
    dry = (None, -CELL_SEAM, CELL_SEAM, (0., 0.))
    samples = [mantle_sample(*uv) if uv is not None else dry for uv in chart]
    assert len(samples) == len(vertices)
    faces, slots, tints = [], [], []
    dividers, contours = {}, {}
    cells = set()
    is_mantle = mesh['name'] == 'ShellBody'
    chamber_start = (END - LUMEN_DEPTH) / VARIX * CELLS_PER_VARIX
    # The exterior walk and the chamber-wall return share theta (and therefore
    # the same pigment cells), so key alone cannot tell them apart. Ring order
    # is fixed: the last CHAMBER_STEPS rings are the inner lumen lining, whose
    # back face points into the hall. Split vertices land above original_count.
    original_count = len(vertices)
    lining_start = (original_count // OUTLINE_STEPS - CHAMBER_STEPS) * OUTLINE_STEPS if is_mantle else original_count

    def is_lining(face):
        return any(lining_start <= v < original_count for v in face)

    def emit(face, key=None, tint=None):
        faces.append(face)
        # A metallic pane closes the unoccupied early coils and the whole
        # exterior; only the inner lumen lining admits transmitted light.
        slots.append(0 if key is None else 2 if is_mantle and (key[0] < chamber_start or not is_lining(face)) else 1)
        tints.append(tint)
        if key is not None:
            cells.add(key)

    def cut(a, b, fraction, cache):
        if a > b:
            a, b, fraction = b, a, 1 - fraction
        key = (a, b)
        if key not in cache:
            cache[key] = len(vertices)
            vertices.append(mix(vertices[a], vertices[b], fraction))
            samples.append(dry)
            if uvs is not None:
                uvs.append(mix(uvs[a], uvs[b], fraction))
        return cache[key]

    def pane(face, key, tint):
        values = [samples[i][1] for i in face]
        if key is None or max(values) <= 0:
            emit(face)
            return
        if min(values) >= 0:
            emit(face, key, tint)
            return
        glass, stone = [], []
        for a, b in zip(face, (*face[1:], face[0])):
            fa, fb = samples[a][1], samples[b][1]
            if fa >= 0:
                glass.append(a)
            if fa <= 0:
                stone.append(a)
            if fa * fb < 0:
                t = fa / (fa - fb)
                q = cut(a, b, t, contours)
                glass.append(q)
                stone.append(q)
        for poly, label, color in ((stone, None, None), (glass, key, tint)):
            for i in range(1, len(poly) - 1):
                emit((poly[0], poly[i], poly[i+1]), label, color)

    for face in mesh['triangles']:
        labels = [samples[i][0] for i in face]
        if labels[0] == labels[1] == labels[2]:
            pane(face, labels[0], samples[face[0]][3])
            continue
        edges = []
        for a, b in zip(face, (*face[1:], face[0])):
            if samples[a][0] == samples[b][0]:
                edges.append(None)
            else:
                da, db = samples[a][2], samples[b][2]
                edges.append(cut(a, b, max(.08, min(.92, da / (da + db))), dividers))
        center = None
        if None not in edges:
            center = len(vertices)
            vertices.append(tuple(sum(k) / 3 for k in zip(*(vertices[i] for i in edges))))
            samples.append(dry)
            if uvs is not None:
                uvs.append(tuple(sum(k) / 3 for k in zip(*(uvs[i] for i in edges))))
        for j, edge in enumerate(edges):
            if edge is None:
                continue
            k = (j + 1) % 3
            anchor = face[k]
            poly = [edge, anchor]
            while edges[k] is None:
                k = (k + 1) % 3
                poly.append(face[k])
            poly.append(edges[k])
            if center is not None:
                poly.append(center)
            for i in range(1, len(poly) - 1):
                pane((poly[0], poly[i], poly[i+1]), samples[anchor][0], samples[anchor][3])
    mesh.update(triangles=faces,
                material_slots=((mesh['material'], 'AbaloneGlass', 'AbaloneMirror') if is_mantle else (mesh['material'], 'AbaloneGlass')),
                face_slots=slots, face_tints=tints, glass_cells=len(cells))


def chamber_span(section, z):
    """Horizontal chord of the rounded hall, stopping at the first side wall."""
    hits = []
    for p,q in zip(section, section[1:]+section[:1]):
        if min(p[2],q[2]) <= z < max(p[2],q[2]):
            hits.append(mix(p,q,(z-p[2])/(q[2]-p[2])))
    if len(hits) >= 2:
        return sorted(hits)[:2]


def hall(scene):
    sections = [[outline(END - j*LUMEN_DEPTH/CHAMBER_STEPS,a,True)[0]
                 for a in ANGLES] for j in range(CHAMBER_STEPS+1)]
    # The mouth lip can curl well below the chamber floor when the shell lies
    # shallow. Walk upward from the mouth to the first level that opens across
    # at least two lumen sections, so each slab actually spans the interior
    # instead of hugging the aperture lip.
    floor = None
    z0 = math.ceil(min(p[2] for p in sections[0]))
    for z in range(z0, z0 + 200):
        if sum(1 for s in sections if chamber_span(s, z)) >= 2:
            floor = float(z)
            break
    if floor is None:
        raise ValueError('hall: no spanning floor')
    # The pedestrian entrance is the aperture mouth itself, at grade, so the
    # promenade stays flat even though the first interior slab sits a little
    # higher inside the lip.
    mouth_z = min(p[2] for p in sections[0]) + 1.
    mouth_span = chamber_span(sections[0], mouth_z)
    if mouth_span:
        scene.landmarks['entrance'] = mix(mouth_span[0], mouth_span[1], .5)
    for i in range(LEVEL_COUNT):
        z = floor+i*LEVEL_SPACING
        rows = []
        for section in sections:
            span = chamber_span(section,z)
            if not span:
                if rows:
                    break
                continue
            left,right = span
            if i:
                right = mix(left,right,MEZZANINE_WIDTH)
            rows.append([left,right])
        if len(rows) < 2:
            raise ValueError(f'Level {i} has no usable floor')
        # Fascia and soffit close each slab, with an atrium to its east.
        left,right = rows[0]
        rings = [[a,b,add(b,(0,0,-FLOOR_THICKNESS)),add(a,(0,0,-FLOOR_THICKNESS))]
                 for a,b in rows]
        scene.grid(f'HallLevel{i+1}',rings,'WarmStone',('MurexInterior',),closed=True)
        for end in (0,-1):
            scene.polygon(f'HallLevel{i+1}End{abs(end)}',rings[end],'Bronze')
        if i:
            edge = [row[1] for row in rows]
            scene.grid(f'MezzanineGlass{i}',[[p,add(p,(0,0,1.25))] for p in edge],
                       'Glazing',('MurexEntranceGlazing',) if i == 1 else ())
    scene.landmarks['hall_levels'] = [floor+i*LEVEL_SPACING for i in range(LEVEL_COUNT)]


def tower(scene):
    root_z = TOWER_BASE[2]
    pts, rs = [], []
    for i in range(37):
        t = i / 36
        p = (TOWER_BASE[0] + (TOWER_DECK[0]-TOWER_BASE[0])*t,
             TOWER_BASE[1] + (TOWER_DECK[1]-TOWER_BASE[1])*smooth(t),
             root_z + (TOWER_DECK[2] - root_z) * t)
        pts.append(p)
        rs.append(9.0 * PHI ** (-2.0 * t) + 1.5)
    scene.tube('DominantTowerSpine', pts, rs, 'ShellIvory', ('MurexTowerSpine',), 32)
    for k in range(5):
        line = []
        for i, (p, r) in enumerate(zip(pts, rs)):
            angle = k * GOLDEN_ANGLE + .35 * i / 36
            line.append(add(p, (r * math.cos(angle), r * math.sin(angle), 0)))
        scene.tube('TowerGrowthFlute%d' % k, line, [.28] * len(line), 'ShellSand', sides=8)
    for name, center, radius, height, mat, tags in (
        ('TowerCabGlazing', TOWER_CAB, 8.4, 5.4, 'Glazing', ('MurexTowerCab',)),
        ('TowerCabRoof', TOWER_DECK, 9.3, .75, 'ShellPearl', ('MurexTowerDeck',)),
        ('TowerGallery', GALLERY, 11.0, .65, 'WarmStone', ('MurexTowerGallery',))):
        scene.tube(name, [center, add(center, (0, 0, height))], [radius, radius], mat, tags, 32)
    for i in range(16):
        a = i * math.tau / 16
        x, y = TOWER_CAB[0] + 8.4 * math.cos(a), TOWER_CAB[1] + 8.4 * math.sin(a)
        scene.item('Bronze', (x, y, TOWER_CAB[2] + 2.7), (.12, .12, 5.4))
    scene.item('Bronze', add(TOWER_DECK, (7, 0, 3)), (.16, .16, 5))
    scene.item('Red', add(TOWER_DECK, (7, 0, 5.7)), (.45, .45, .45))


# ---------------------------------------------------------------------------
# Gate spines -- bent, diminishing airside terminals
# ---------------------------------------------------------------------------

def gate_spines(scene):
    for i in range(6):
        # Gates follow the six clearance stations on the airside canal wall.
        station = GATE_STATIONS[i]
        theta = END - VARIX
        a = -math.asin(station**(1/CANAL_PROFILE_POWER))
        rx, ry, rz = outline(theta,a,True)[0]
        # All six docks are supported at apron level beneath the canal.
        root_x = BODY_X + CANAL_LENGTH_RADII*BODY_R*station
        start_y = ry - 6.
        length = GATE_LENGTHS[i]
        width = 6.5 + 17.0 * PHI ** (-0.8 * i)
        height = 4.5 + 11.0 * PHI ** (-0.8 * i)
        rows, floor_left, floor_right = [], [], []
        for j in range(33):
            v = j / 32
            x = root_x + length * GATE_FAN * v * v + 5.0 * math.sin(math.pi * v) * (1 - i / 6)
            y = start_y + length * v
            half = width * (.48 * (1 - v) ** .8 + .12)
            h = 3.8 + (height - 3.8) * (1 - v) ** .8
            rows.append([(x + half * math.cos(a * math.pi / 24), y,
                          .55 + h * math.sin(a * math.pi / 24)) for a in range(25)])
            floor_left.append((x - half, y, .5))
            floor_right.append((x + half, y, .5))
        name = 'GateSpine%02d' % (i + 1)
        scene.grid(name, rows, 'ShellIvory', ('MurexGateSpine', 'MurexGate%d' % (i + 1)))
        scene.polygon(name + 'Floor', floor_left + list(reversed(floor_right)), 'WarmStone')
        for j in (5, 13, 21, 32):
            scene.tube(name + 'Rib%d' % j, rows[j], [.18] * 25, 'ShellSand', sides=8)
        end = rows[-1]
        scene.polygon(name + 'GlassEnd', [(end[0][0], end[0][1] + .08, .5)] + end +
                      [(end[-1][0], end[-1][1] + .08, .5)], 'Glazing', ('MurexGateGlazing',))
        for side_index in (3, 21):
            ribbon = [[row[side_index], row[side_index + 1]] for row in rows[5:]]
            scene.grid(name + 'Windows%d' % side_index,
                       [[(x, y, z + .06) for x, y, z in row] for row in ribbon], 'Glazing')
        gx = (end[0][0] + end[-1][0]) / 2
        gy = end[0][1]
        airplane_length = PLANE_LENGTHS[i]
        airplane_span = PLANE_SPANS[i]
        plane_center = (gx, gy + airplane_length / 2 + 12, 0)
        scene.gates.append(dict(id=i + 1, root=(root_x, start_y, .5), tip=(gx, gy, .5),
                                position=(gx, gy, .5), plane_len=airplane_length, length=length, width=width, plane_center=plane_center,
                                plane_length=airplane_length, plane_span=airplane_span))
        scene.item('Concrete', (gx, gy + airplane_length * .5 + 12, .08),
                   (airplane_span + 14, airplane_length + 16, .16))
        bridge_end = (gx - 2.3, gy + 12 + airplane_length * .20, 4.1)
        scene.beam('WarmStone', (gx, gy - 1, 4.1), bridge_end, 3.0, .5)
        scene.beam('Glazing', (gx, gy - 1, 5.3), add(bridge_end, (0, 0, 1.2)), 2.8, 2.2)
        scene.beam('ShellPearl', (gx, gy - 1, 6.6), add(bridge_end, (0, 0, 2.5)), 3.1, .24)
        for dy in range(0, int(airplane_length + 18), 5):
            scene.item('YellowPaint', (gx, gy + dy, .20), (.16, 2.5, .025))
        scene.item('YellowPaint', (gx, gy + airplane_length * .75, .21), (7, .18, .025))
        aircraft(scene, i + 1, plane_center, airplane_length, airplane_span)


def aircraft(scene, number, center, length, span):
    def world(p):
        x, y, z = p
        return (center[0] + y, center[1] - x, z)

    def put(name, vs, ts, material, tags=()):
        scene.mesh('Aircraft%02d%s' % (number, name), [world(v) for v in vs], ts, material,
                   ('MurexScaleAircraft', 'MurexAircraft%d' % number, *tags))
    body_radius = length * .031
    center_z = 1.5 + body_radius
    rows = []
    for j in range(41):
        t = j / 40
        radius = body_radius * max(.025, math.sin(math.pi * t) ** .42)
        x = length * (t - .5)
        rows.append([(x, radius * math.cos(i * math.tau / 24), center_z + radius * math.sin(i * math.tau / 24)) for i in range(24)])
    vs = [p for row in rows for p in row]
    ts = []
    for j in range(40):
        for i in range(24):
            a, b, d, e = j * 24 + i, j * 24 + (i + 1) % 24, (j + 1) * 24 + i, (j + 1) * 24 + (i + 1) % 24
            ts.extend(((a, b, d), (b, e, d)))
    put('Fuselage', vs, ts, 'AircraftWhite')
    for side in (-1, 1):
        wing = [(length * .10, side * body_radius * .7, center_z), (-length * .13, side * span * .5, center_z + 1.25),
                (-length * .20, side * span * .5, center_z + 1.25), (-length * .16, side * body_radius, center_z)]
        wing_lower = [(x, y, z - .3) for x, y, z in wing]
        faces = [(0, 1, 2), (0, 2, 3), (4, 6, 5), (4, 7, 6), (0, 4, 5), (0, 5, 1), (1, 5, 6), (1, 6, 2), (2, 6, 7), (2, 7, 3)]
        put('Wing%d' % side, wing + wing_lower, faces, 'AircraftWhite')
        tail = [(-length * .34, side * body_radius * .5, center_z + .5), (-length * .45, side * span * .20, center_z + 1),
                (-length * .49, side * span * .20, center_z + 1), (-length * .48, side * body_radius * .5, center_z + .5)]
        put('Tailplane%d' % side, tail, [(0, 1, 2), (0, 2, 3)], 'AircraftWhite')
        for j in range(max(5, int(length / .95))):
            x = -length * .30 + j * (length * .63 / max(5, int(length / .95)))
            r = body_radius * math.sin(math.pi * (x / length + .5)) ** .42
            y = side * r * .955
            z = center_z + r * .30
            put('Window%d_%d' % (side, j), [(x - .17, y, z - .21), (x + .17, y, z - .21), (x + .17, y, z + .21), (x - .17, y, z + .21)],
                [(0, 1, 2), (0, 2, 3)], 'AircraftGlass')
        ex, ey, ez = -.01 * length, side * span * .23, center_z - 1.0
        r = max(.48, length * .018)
        ps = [world((ex + offset, ey, ez)) for offset in (-r * 1.6, 0, r * 1.7)]
        scene.tube('Aircraft%02dEngine%d' % (number, side), ps, [r * .8, r, r * .9], 'AircraftWhite', ('MurexScaleAircraft',), 16)
        intake = [world((ex + r * 1.72, ey + r * .72 * math.cos(i * math.tau / 20), ez + r * .72 * math.sin(i * math.tau / 20))) for i in range(20)]
        scene.polygon('Aircraft%02dIntake%d' % (number, side), intake, 'AircraftGlass')
    fin = [(-length * .32, 0, center_z + body_radius * .6), (-length * .42, 0, center_z + length * .16),
           (-length * .49, 0, center_z + length * .16), (-length * .49, 0, center_z + body_radius * .4)]
    put('VerticalFin', fin, [(0, 1, 2), (0, 2, 3)], 'AircraftGold')
    for x, y in ((length * .29, 0), (-length * .13, -body_radius * 1.6), (-length * .13, body_radius * 1.6)):
        p = world((x, y, .60))
        scene.item('Wheel', p, (1.1, .55, 1.1), 90)
        scene.item('Bronze', world((x, y, 1.3)), (.18, .18, 1.4))
    for side in (-1, 1):
        put('Cockpit%d' % side, [(length * .40, side * body_radius * .65, center_z + .2),
                                 (length * .32, side * body_radius * .90, center_z + .5),
                                 (length * .32, side * body_radius * .62, center_z + body_radius * .75),
                                 (length * .40, side * body_radius * .34, center_z + body_radius * .50)],
            [(0, 1, 2), (0, 2, 3)], 'AircraftGlass')



def entrance_park(scene):
    cx, cy = PARK[:2]
    ex, ey, ez = scene.landmarks['entrance']
    boundary = [(cx + (208 + 7 * math.sin(3 * a)) * math.cos(a), cy + (85 + 5 * math.sin(2 * a)) * math.sin(a), .1)
                for a in [i * math.tau / 96 for i in range(96)]]
    scene.polygon('EntranceParkGround', boundary, 'ParkGrass', ('MurexEntrancePark',))
    road = []
    for i in range(97):
        a = i * math.tau / 96
        road.append([(cx + r * math.cos(a), cy + (r * .43) * math.sin(a), .18) for r in (193, 201)])
    scene.grid('ParkDropoffLoop', road, 'Asphalt', ('MurexParkAccess',))
    path = []
    for i in range(65):
        t = i / 64
        y = cy + (ey-cy)*t
        x = cx + (ex-cx)*t - 12*sin(pi*t)
        width = PROMENADE_WIDTH
        z = PARK[2] + (ez-PARK[2])*smooth(t)
        path.append([(x - width,y,z),(x + width,y,z)])
    scene.grid('AperturePromenade', path, 'WarmStone', ('MurexEntranceWalk',))
    for sign in (-1, 1):
        walk = []
        for i in range(57):
            a = -math.pi * .55 + math.pi * 1.12 * i / 56
            x = cx + sign * (65 + 48 * math.cos(a))
            y = cy + 45 * math.sin(a)
            walk.append([(x - 2.5, y, .24), (x + 2.5, y, .24)])
        scene.grid('GardenWalk%d' % sign, walk, 'WarmStone')

    park_trees = []
    for i in range(55):
        a = i * GOLDEN_ANGLE
        radius = math.sqrt((i + .5) / 55)
        x = cx + 174 * radius * math.cos(a)
        y = cy + 64 * radius * math.sin(a)
        t = (y-cy)/(ey-cy)
        path_x = cx + (ex-cx)*t - 12*sin(pi*t)
        if abs(x - path_x) < 19 or ((x - cx) / 185) ** 2 + ((y - cy) / 77) ** 2 > .89:
            continue
        h = 7.5 + 2.8 * (.5 + .5 * math.sin(i * GOLDEN_ANGLE))
        park_trees.append((x, y, h, i % 4))
    scene.landmarks['park_trees'] = park_trees

    for i in range(13):
        a = i * GOLDEN_ANGLE
        x, y = cx + 125 * math.cos(a), cy + 49 * math.sin(a)
        scene.item('Bench', (x, y, .65), (2.4, .65, .15), math.degrees(a))
        scene.item('Bronze', (x - .7, y, .32), (.12, .52, .64))
        scene.item('Bronze', (x + .7, y, .32), (.12, .52, .64))
    for i in range(12):
        x = -1410 + 23 * i
        y = -662 - 12 * math.sin(i * .5)
        scene.item('Bronze', (x, y, 2.7), (.12, .12, 5.4))
        scene.item('AmberSoft', (x, y, 5.45), (.65, .65, .18))
    for i in range(8):
        a = math.pi * 1.13 + i * .08
        x, y = cx + 197 * math.cos(a), cy + 85 * math.sin(a)
        yaw = math.degrees(math.atan2(85 * math.cos(a), -197 * math.sin(a)))
        scene.item('CarBody', (x, y, .8), (4.6, 1.85, 1.25), yaw)
        scene.item('AircraftGlass', (x, y, 1.5), (2.5, 1.65, .55), yaw)
    scene.landmarks['park_tree_count'] = len(park_trees)


def sculpture_replica(scene, architecture, fittings):
    # Meshes with world-space vertices share one pivot and transform; the editor
    # instances these same baked assets as a miniature in the park. The park and
    # the miniature itself are outside this snapshot.
    points = [p for m in architecture for p in m['vertices']]
    bounds = [(min(axis), max(axis)) for axis in zip(*points)]
    cx, cy = [(a + b) / 2 for a, b in bounds[:2]]
    scale_factor = SCULPTURE_HEIGHT / max(bounds[2][1], TOWER_DECK[2])
    px, py, pz = SCULPTURE_CENTER
    top = pz + SCULPTURE_PLINTH_H
    offset = (px - scale_factor * cx, py - scale_factor * cy, top)
    radius = SCULPTURE_MARGIN + scale_factor * max(math.hypot(x - cx, y - cy) for x, y, z in points)
    scene.replica = dict(scale=scale_factor, offset=offset,
                         meshes={m['name'] for m in architecture}, fittings=fittings)
    ring = [(px + radius * cos(i * tau / 64), py + radius * sin(i * tau / 64)) for i in range(64)]
    scene.grid('ShellSculpturePlinth', [[(x, y, h) for x, y in ring] for h in (pz, top)],
               'SculptureBronze', ('MurexSculptureBase',), closed=True)
    scene.polygon('ShellSculpturePlinthTop', [(x, y, top) for x, y in ring],
                  'SculptureBronze', ('MurexSculptureBase',))
    scene.landmarks.update(sculpture=SCULPTURE_CENTER, sculpture_scale=scale_factor,
                           sculpture_radius=radius, sculpture_mesh_count=len(architecture))


def build_scene():
    scene = Scene()
    shell_surface(scene)
    mosaic(scene.meshes[0], shell_chart())
    hall(scene)
    tower(scene)
    gate_spines(scene)
    groups = {}
    remaining = []
    for mesh in scene.meshes:
        if not mesh['name'].startswith('Aircraft'):
            remaining.append(mesh)
            continue
        key = (mesh['name'][:10], mesh['material'])
        if key not in groups:
            groups[key] = dict(name=key[0] + '_' + key[1], vertices=[], triangles=[],
                               material=key[1], tags=['MurexScaleAircraft', 'Murex' + key[0]], collision=True)
        group = groups[key]
        offset = len(group['vertices'])
        group['vertices'].extend(mesh['vertices'])
        group['triangles'].extend(tuple(i + offset for i in t) for t in mesh['triangles'])
    scene.meshes = remaining + list(groups.values())
    sculpture_replica(scene, list(scene.meshes), list(scene.instances))
    entrance_park(scene)
    for m in scene.meshes:
        m['verts'], m['tris'] = m['vertices'], m['triangles']
        m['color'], m['roughness'] = MATERIAL_HINTS[m['material']]
    for gate in scene.gates:
        scene.landmarks['gate_%d' % gate['id']] = gate['tip']
    return scene



MATERIAL_HINTS = {
    'ShellPorcelain': (CHALK,SHELL_ROUGHNESS), 'AbaloneGlass': (GLASS_CHAMPAGNE,.13),
    'AbaloneMirror': (GLASS_PLATINUM,.16),
    'ShellIvory': (CHALK,SHELL_ROUGHNESS), 'ShellPearl': (NACRE,.34),
    'ShellSand': ((.57,.45,.31),.65), 'WarmStone': ((.68,.62,.50),.77),
    'Bronze': ((.19,.15,.10),.32), 'Glazing': ((.13,.30,.36),.05),
    'SculptureBronze': ((.66,.44,.18),.13),
    'AircraftWhite': ((.87,.87,.83),.29), 'AircraftGlass': ((.025,.065,.085),.15),
    'AircraftGold': ((.43,.24,.075),.36), 'ParkGrass': ((.19,.29,.10),1.),
    'Asphalt': ((.16,.16,.17),.94),
}


if __name__ == '__main__':
    import json
    result = build_scene()
    print(json.dumps(dict(meshes=len(result.meshes), triangles=sum(len(m['tris']) for m in result.meshes),
                          gates=[(g['id'],g['length']) for g in result.gates],
                          landmarks=result.landmarks), indent=2))