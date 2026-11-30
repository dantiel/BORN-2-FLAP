import re, math, xml.etree.ElementTree as ET

SVG = r"Tools/_aether-manta.svg"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
SCALE_CM = 47.7 / 371.73


def parse_path(d):
    toks = re.findall(r"[A-Za-z]|-?[0-9.]+(?:[eE][+-]?[0-9]+)?", d)
    knots, cubics = [], []
    cx = cy = sx = sy = 0.0
    cmd = None
    i = 0
    while i < len(toks):
        t = toks[i]
        if t.isalpha():
            cmd = t; i += 1
        if cmd in ("M", "m"):
            x, y = float(toks[i]), float(toks[i+1]); i += 2
            cx, cy = (cx+x, cy+y) if cmd == "m" else (x, y)
            sx, sy = cx, cy
            knots.append((cx, cy))
            cmd = "l" if cmd == "m" else "L"
        elif cmd in ("L", "l"):
            x, y = float(toks[i]), float(toks[i+1]); i += 2
            cx, cy = (cx+x, cy+y) if cmd == "l" else (x, y)
            knots.append((cx, cy))
        elif cmd in ("C", "c"):
            startx, starty = cx, cy
            pts = []
            for _ in range(3):
                x, y = float(toks[i]), float(toks[i+1]); i += 2
                cx, cy = (startx+x, starty+y) if cmd == "c" else (x, y)
                pts.append((cx, cy))
            cubics.append((knots[-1], pts[0], pts[1], pts[2]))
            knots.append(pts[2])
        elif cmd in ("H", "h"):
            x = float(toks[i]); i += 1
            cx = (cx+x) if cmd == "h" else x
            knots.append((cx, cy))
        elif cmd in ("V", "v"):
            y = float(toks[i]); i += 1
            cy = (cy+y) if cmd == "v" else y
            knots.append((cx, cy))
        elif cmd in ("Z", "z"):
            cx, cy = sx, sy
    return knots, cubics


def cubic(p0, c1, c2, p1, t):
    mt = 1-t
    return (mt**3*p0[0]+3*mt**2*t*c1[0]+3*mt*t**2*c2[0]+t**3*p1[0],
            mt**3*p0[1]+3*mt**2*t*c1[1]+3*mt*t**2*c2[1]+t**3*p1[1])


def sample_open(knots, cubics, per_curve):
    pts = [knots[0]]
    si = 0
    for j in range(1, len(knots)):
        if si < len(cubics):
            p0, c1, c2, p1 = cubics[si]
            if (abs(p0[0]-knots[j-1][0]) < 1e-6 and abs(p0[1]-knots[j-1][1]) < 1e-6
                    and abs(p1[0]-knots[j][0]) < 1e-6 and abs(p1[1]-knots[j][1]) < 1e-6):
                for k in range(1, per_curve+1):
                    pts.append(cubic(p0, c1, c2, p1, k/per_curve))
                si += 1
                continue
        pts.append(knots[j])
    return pts


def get_path(lbl):
    for e in ET.fromstring(open(SVG, "rb").read().decode("utf-8")).iter():
        if e.get(INK+"label") == lbl:
            return e.get("d")


def dedupe(pts, eps=0.25):
    out = []
    for p in pts:
        if not out or math.hypot(p[0]-out[-1][0], p[1]-out[-1][1]) > eps:
            out.append(p)
    if len(out) > 1 and math.hypot(out[0][0]-out[-1][0], out[0][1]-out[-1][1]) < eps:
        out.pop()
    return out


def main():
    nose = (-267.33374, -28.857276)
    tk, tc = parse_path(get_path("tail membrane"))
    tail_tip = tk[-1]
    d = (nose[0]-tail_tip[0], nose[1]-tail_tip[1])
    dl = math.hypot(*d)
    d = (d[0]/dl, d[1]/dl)
    right = (-d[1], d[0])

    def unreal(p):
        px, py = p[0]-nose[0], p[1]-nose[1]
        return ((px*d[0]+py*d[1])*SCALE_CM, (px*right[0]+py*right[1])*SCALE_CM)

    def mirror(pts):
        out = []
        for (x, y) in pts:
            px, py = x-nose[0], y-nose[1]
            proj = px*d[0]+py*d[1]
            out.append((2*proj*d[0]-px+nose[0], 2*proj*d[1]-py+nose[1]))
        return out

    def full(lbl, per_curve, target):
        knots, cubics = parse_path(get_path(lbl))
        pts = sample_open(knots, cubics, per_curve)
        right_edge = [unreal(p) for p in pts]
        # decimate the right edge only, then mirror -> perfectly symmetric full outline
        half = target // 2
        if len(right_edge) > half:
            idx = [int(round(k*(len(right_edge)-1)/(half-1))) for k in range(half)]
            right_edge = [right_edge[i] for i in idx]
        left_edge = [unreal(p) for p in reversed(mirror(pts))]
        # decimate the left edge at the SAME span fractions as the right (symmetric)
        if len(left_edge) > half:
            idx = [int(round(k*(len(left_edge)-1)/(half-1))) for k in range(half)]
            left_edge = [left_edge[i] for i in idx]
        # right_edge goes nose->tailbase, left_edge goes tailbase->nose; join without dupes
        full = dedupe(right_edge + left_edge[1:-1])
        return full

    fus = full("fuselage membrane", 14, 26)
    tail = full("tail membrane", 7, 40)
    tail_root = tail[0]
    tail_rel = [(round(p[0]-tail_root[0], 2), round(p[1]-tail_root[1], 2)) for p in tail]

    lines = []
    lines.append("// fuselage nose-origin (nose at 0); build shifts +17 in X")
    lines.append("static constexpr int32 MantaFuselageCount = %d;" % len(fus))
    lines.append("static const FVector2D MantaFuselage[] = {")
    for p in fus:
        lines.append("    FVector2D(%.2ff,%.2ff)," % p)
    lines.append("};")

    lines.append("")
    lines.append("static constexpr int32 MantaTailCount = %d;" % len(tail_rel))
    lines.append("static const FVector2D MantaTail[] = {  // tail-root origin")
    for p in tail_rel:
        lines.append("    FVector2D(%.2ff,%.2ff)," % p)
    lines.append("};")

    pk, pc = parse_path(get_path("wing painting"))
    paint = dedupe(sample_open(pk, pc, 8), 1.0)
    x_root, span = -179.76554, 371.73
    tip_y = 79.59
    scale = 100.0/span
    LE = [(0,22.5874),(8.3333,22.2105),(16.6667,21.7725),(25,21.2628),(33.3333,20.6462),
          (41.6667,19.8150),(50,18.1623),(58.3333,15.9048),(66.6667,13.3220),(75,10.4905),
          (83.3333,7.4170),(91.6667,4.0364),(100,0.0)]
    TE = [(0,-24.6188),(8.3333,-27.1451),(16.6667,-28.1795),(25,-27.8160),(33.3333,-26.6460),
          (41.6667,-25.2173),(50,-23.6445),(58.3333,-21.7336),(66.6667,-19.4062),(75,-16.5432),
          (83.3333,-12.9315),(91.6667,-8.1012),(100,0.0)]
    def samp(poly, Y):
        if Y <= poly[0][0]: return poly[0][1]
        for i in range(1, len(poly)):
            if Y <= poly[i][0]:
                t = (Y-poly[i-1][0])/(poly[i][0]-poly[i-1][0])
                return poly[i-1][1]+t*(poly[i][1]-poly[i-1][1])
        return poly[-1][1]
    uv = []
    for (x, y) in paint:
        V = (x-x_root)/span
        Y = V*100.0
        chord = (tip_y-y)*scale
        le, te = samp(LE, Y), samp(TE, Y)
        U = (chord-le)/(te-le) if abs(te-le) > 1e-9 else 0.0
        uv.append((round(U, 3), round(V, 3)))
    uv = dedupe(uv, 0.01)
    # (U,V) form for the wing mesh (built in 100-unit mesh space via SampleMembrane)
    lines.append("")
    lines.append("static constexpr int32 MantaPaintCount = %d;" % len(uv))
    lines.append("static const FVector2D MantaPaint[] = {  // (U=chord 0LE..1TE, V=span 0root..1tip) right side")
    for p in uv:
        lines.append("    FVector2D(%.3ff,%.3ff)," % p)
    lines.append("};")

    open(r"Tools/_manta_cpp_final.txt", "w").write("\n".join(lines))
    print("fus %d, tail %d, paint %d" % (len(fus), len(tail_rel), len(uv)))


if __name__ == "__main__":
    main()