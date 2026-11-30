"""Extract the aether-manta wing (pectoral fin) outline from the Inkscape SVG.

Mirrors Tools/build_kestrel_wing_textures.py: the kestrel outline was lifted
straight from its "wingmembrane shape" path and re-expressed as (span, chord)
polylines — LE (forward) and TE (aft) sampled at uniform span fractions.

Here the manta's fin is path7, inkscape:label="wing membrane" (right side).
The group "right side" carries a rotate() around a far point; rotation is rigid
so it does not change the planform (chord-vs-span) — only orientation, which we
re-derive anyway.  We therefore sample the raw path coordinates.

SVG frame (Y down): the fin's leading edge runs from the forward root up-and-out
to the tip; the trailing edge returns from the tip to the aft root.  Span ~ +X,
chord ~ +Y.  We re-parametrise by normalized span X and emit (LE, TE) chords.

Run:  python Tools/extract_manta_wing.py
"""
from __future__ import annotations
import re
import xml.etree.ElementTree as ET


SVG = r"Tools/_aether-manta.svg"
INK = "{http://www.inkscape.org/namespaces/inkscape}"


def parse_path(d: str):
    """Parse an SVG path d-string into (segments, subpaths).

    Returns a list of subpaths; each subpath is a list of segments; each segment
    is (cmd, [points]) with points as (x, y) ABSOLUTE, cmd in 'M','L','C','Z'.
    Relative commands are resolved against the running cursor.
    """
    toks = re.findall(r"[A-Za-z]|-?[0-9.]+(?:[eE][+-]?[0-9]+)?", d)
    segs = []
    cx = cy = 0.0
    sx = sy = 0.0
    cmd = None
    i = 0
    def num():
        nonlocal i
        v = float(toks[i]); i += 1
        return v
    while i < len(toks):
        t = toks[i]
        if t.isalpha():
            cmd = t; i += 1
        if cmd in ("M", "m"):
            x, y = num(), num()
            if cmd == "m":
                cx, cy = cx + x, cy + y
            else:
                cx, cy = x, y
            sx, sy = cx, cy
            segs.append(("M", [(cx, cy)]))
            cmd = "l" if cmd == "m" else "L"
        elif cmd in ("L", "l"):
            x, y = num(), num()
            if cmd == "l":
                cx, cy = cx + x, cy + y
            else:
                cx, cy = x, y
            segs.append(("L", [(cx, cy)]))
        elif cmd in ("C", "c"):
            pts = []
            for _ in range(3):
                x, y = num(), num()
                if cmd == "c":
                    cx, cy = cx + x, cy + y
                else:
                    cx, cy = x, y
                pts.append((cx, cy))
            segs.append(("C", pts))
        elif cmd in ("Z", "z"):
            cx, cy = sx, sy
            segs.append(("Z", [(cx, cy)]))
        elif cmd in ("H", "h", "V", "v", "S", "s", "Q", "q", "T", "t", "A", "a"):
            raise NotImplementedError(f"unsupported cmd {cmd}")
    return segs


def cubic(p0, c1, c2, p1, t):
    mt = 1 - t
    x = (mt**3)*p0[0] + 3*(mt**2)*t*c1[0] + 3*mt*(t**2)*c2[0] + (t**3)*p1[0]
    y = (mt**3)*p0[1] + 3*(mt**2)*t*c1[1] + 3*mt*(t**2)*c2[1] + (t**3)*p1[1]
    return (x, y)


def sample_curve(points, n):
    """points: list of absolute (x,y) knots. Segments are cubic between consecutive
    knots except the first (which may be a straight line). Returns n samples."""
    # Build a flat polyline via fine sampling of the cubic segments.
    out = []
    # segment 0: line p0 -> p1  (the 'm ... 9.03,-171.89' implicit line)
    out.append(points[0])
    out.append(points[1])
    # remaining knots define cubic segments (each with 2 control pts + end)
    # path7: p0 move, p1 line-end, then 4 cubic segments -> 5 knots after p0.
    # We reconstruct cubic segments from the original d directly below.
    return points


def main():
    data = open(SVG, "rb").read().decode("utf-8")
    root = ET.fromstring(data)
    wing_d = None
    for e in root.iter():
        if e.get(INK + "label") == "wing membrane":
            wing_d = e.get("d")
    assert wing_d, "wing membrane path not found"
    segs = parse_path(wing_d)

    # Absolute knots in order.
    knots = []
    for cmd, pts in segs:
        knots.extend(pts)
    # segs: M (-188.80,167.51); L (-179.77,-4.38); then 4 C segments.
    print("knots:")
    for k in knots:
        print("  %.4f, %.4f" % k)

    # Reconstruct the cubic segments explicitly.
    # After M and L, the remaining are the 4 cubic segments.
    cubics = []
    cursor = knots[1]  # end of the line segment
    for cmd, pts in segs:
        if cmd == "C":
            c1, c2, end = pts
            cubics.append((cursor, c1, c2, end))
            cursor = end

    # LE = cubics[0:2] (root-fwd -> tip), TE = cubics[2:4] (tip -> root-aft).
    LE = cubics[:2]
    TE = cubics[2:]

    # Dense sample each cubic chain.
    def sample_chain(chain, n_per_seg):
        pts = []
        for p0, c1, c2, p1 in chain:
            for k in range(n_per_seg + 1):
                pts.append(cubic(p0, c1, c2, p1, k / n_per_seg))
        return pts

    LE_pts = sample_chain(LE, 100)
    TE_pts = sample_chain(TE, 100)  # tip -> root-aft

    # Invert X->Y. LE is monotonic increasing in X; TE monotonic decreasing.
    def inv_y(pts, x):
        # find segment bracket
        xs = [p[0] for p in pts]
        assert xs == sorted(xs) or xs == sorted(xs, reverse=True), "non-monotonic"
        for a, b in zip(pts, pts[1:]):
            lo, hi = (a, b) if a[0] <= b[0] else (b, a)
            if lo[0] - 1e-9 <= x <= hi[0] + 1e-9:
                if abs(hi[0] - lo[0]) < 1e-12:
                    return lo[1]
                t = (x - lo[0]) / (hi[0] - lo[0])
                return lo[1] + t * (hi[1] - lo[1])
        return pts[-1][1]

    # Span origin = LE root X (the inboard-most leading-edge point, "shoulder").
    x_root = LE_pts[0][0]
    x_tip = LE_pts[-1][0]
    span = x_tip - x_root
    print(f"\nLE root X={x_root:.4f}  tip X={x_tip:.4f}  span={span:.4f} units")
    print(f"LE root Y={LE_pts[0][1]:.4f}  TE root Y={inv_y(TE_pts, x_root):.4f}")

    # Emit 13 span stations (fraction i/12), chord in "span units" (span=100).
    print("\nstations  (fraction, LE_y, TE_y, chord  [span units, span=100])")
    le_list, te_list = [], []
    for i in range(13):
        f = i / 12.0
        x = x_root + f * span
        ley = inv_y(LE_pts, x)
        tey = inv_y(TE_pts, x)
        le_units = (ley - 0)  # keep raw Y for now; normalize below
        te_units = (tey - 0)
        le_list.append(ley)
        te_list.append(tey)

    # Normalise: span -> 100 units; chord in the same units. Shift Y so that the
    # tip Y is the common LE/TE meeting point (chord -> 0 at tip).
    tip_y = LE_pts[-1][1]
    scale = 100.0 / span
    print("\nnormalised (span=100 units, chord units; Y shifted so tip chord=0):")
    norm = []
    for ley, tey in zip(le_list, te_list):
        # Sign: SVG Y is DOWN, so the forward (LE) edge sits at smaller Y. Flip so
        # LE is +forward / TE is -aft, matching the kestrel MembraneLE/TE arrays.
        le = -(ley - tip_y) * scale
        te = -(tey - tip_y) * scale
        norm.append((le, te))
        print(f"  f={len(norm)-1}/12  LE={le:9.4f}  TE={te:9.4f}  chord={le-te:8.4f}")

    # C++ arrays
    def cpp(name, vals):
        s = f"const FVector2D {name}[13] = {{\n"
        for i, v in enumerate(vals):
            comma = "," if i < 12 else ""
            s += f"    FVector2D({i*100/12:.4f}, {v:.4f}){comma}\n"
        s += "};"
        return s

    print("\n==== C++ (WingMesh) ====")
    print(cpp("MantaLE", [n[0] for n in norm]))
    print(cpp("MantaTE", [n[1] for n in norm]))

    print("\n==== Haskell outline (Model.hs)  [(le,te), ...] ====")
    hs = ", ".join(f"({n[0]:.4f},{n[1]:.4f})" for n in norm)
    print(f"outline = [{hs}]")


if __name__ == "__main__":
    main()