"""Generate C++ coordinate arrays for the aether-manta fuselage, tail membrane,
and wing-painting adornment, plus the key landmarks (nose / tail root / tail tip /
wing shoulder).  Writes Tools/_manta_cpp_snippet.txt.

Frame: Unreal cm, X = nose-forward (+), Y = right/starboard (+), Z = 0 (flat),
origin at the NOSE.  Mirroring the SVG "right side" half across the sagittal
centreline gives the full symmetric outline.
"""
from __future__ import annotations
import re
import math
import xml.etree.ElementTree as ET

SVG = r"Tools/_aether-manta.svg"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
SCALE_CM = 47.7 / 371.73  # cm per SVG unit (wing mesh 100 units -> 47.7 cm)


def parse_path(d: str):
    toks = re.findall(r"[A-Za-z]|-?[0-9.]+(?:[eE][+-]?[0-9]+)?", d)
    knots, cubics = [], []
    cx = cy = sx = sy = 0.0
    cmd = None
    i = 0
    while i < len(toks):
        t = toks[i]
        if t.isalpha():
            cmd = t
            i += 1
        if cmd in ("M", "m"):
            x, y = float(toks[i]), float(toks[i + 1]); i += 2
            cx, cy = (cx + x, cy + y) if cmd == "m" else (x, y)
            sx, sy = cx, cy
            knots.append((cx, cy))
            cmd = "l" if cmd == "m" else "L"
        elif cmd in ("L", "l"):
            x, y = float(toks[i]), float(toks[i + 1]); i += 2
            cx, cy = (cx + x, cy + y) if cmd == "l" else (x, y)
            knots.append((cx, cy))
        elif cmd in ("C", "c"):
            startx, starty = cx, cy
            pts = []
            for _ in range(3):
                x, y = float(toks[i]), float(toks[i + 1]); i += 2
                cx, cy = (startx + x, starty + y) if cmd == "c" else (x, y)
                pts.append((cx, cy))
            cubics.append((knots[-1], pts[0], pts[1], pts[2]))
            knots.append(pts[2])
        elif cmd in ("H", "h"):
            x = float(toks[i]); i += 1
            cx = (cx + x) if cmd == "h" else x
            knots.append((cx, cy))
        elif cmd in ("V", "v"):
            y = float(toks[i]); i += 1
            cy = (cy + y) if cmd == "v" else y
            knots.append((cx, cy))
        elif cmd in ("Z", "z"):
            cx, cy = sx, sy
    return knots, cubics


def cubic(p0, c1, c2, p1, t):
    mt = 1 - t
    return (mt**3 * p0[0] + 3 * mt**2 * t * c1[0] + 3 * mt * t**2 * c2[0] + t**3 * p1[0],
            mt**3 * p0[1] + 3 * mt**2 * t * c1[1] + 3 * mt * t**2 * c2[1] + t**3 * p1[1])


def sample_open(knots, cubics, per_curve=12):
    pts = [knots[0]]
    seg_idx = 0
    for j in range(1, len(knots)):
        if seg_idx < len(cubics):
            p0, c1, c2, p1 = cubics[seg_idx]
            if (abs(p0[0]-knots[j-1][0]) < 1e-6 and abs(p0[1]-knots[j-1][1]) < 1e-6
                    and abs(p1[0]-knots[j][0]) < 1e-6 and abs(p1[1]-knots[j][1]) < 1e-6):
                for k in range(1, per_curve + 1):
                    pts.append(cubic(p0, c1, c2, p1, k / per_curve))
                seg_idx += 1
                continue
        pts.append(knots[j])
    return pts


def get_path(lbl):
    for e in ET.fromstring(open(SVG, "rb").read().decode("utf-8")).iter():
        if e.get(INK + "label") == lbl:
            return e.get("d")
    raise KeyError(lbl)


def decimate(pts, target):
    if len(pts) <= target:
        return pts
    out = [pts[0]]
    for k in range(1, target):
        out.append(pts[int(round(k * (len(pts) - 1) / (target - 1)))])
    out.append(pts[-1])
    return out


def main():
    nose = (-267.33374, -28.857276)
    tk, tc = parse_path(get_path("tail membrane"))
    tail_tip = tk[-1]
    d = (nose[0] - tail_tip[0], nose[1] - tail_tip[1])
    dl = math.hypot(*d)
    d = (d[0] / dl, d[1] / dl)
    right = (-d[1], d[0])

    def to_unreal(pt):
        px, py = pt[0] - nose[0], pt[1] - nose[1]
        return (round((px * d[0] + py * d[1]) * SCALE_CM, 3),
                round((px * right[0] + py * right[1]) * SCALE_CM, 3))

    def mirror(pts):
        out = []
        for (x, y) in pts:
            px, py = x - nose[0], y - nose[1]
            proj = px * d[0] + py * d[1]
            out.append((2 * proj * d[0] - px + nose[0], 2 * proj * d[1] - py + nose[1]))
        return out

    def full_outline(lbl, per_curve, target):
        knots, cubics = parse_path(get_path(lbl))
        pts = sample_open(knots, cubics, per_curve)
        right_edge = decimate(pts, target // 2)
        left_edge = list(reversed(decimate(mirror(pts), target // 2)))
        full = right_edge + left_edge
        return [to_unreal(p) for p in full]

    lines = []
    lines.append(f"// aether-manta: SCALE_CM = {SCALE_CM:.6f} cm/unit")
    lines.append(f"// total length nose->tail tip = {dl * SCALE_CM:.2f} cm")

    fus = full_outline("fuselage membrane", 14, 28)
    lines.append(f"\n// Fuselage (lifting body) full outline, {len(fus)} pts, X=nose-forward Y=right, nose at X=0")
    lines.append("static const FVector MantaFuselage[] = {")
    for p in fus:
        lines.append(f"    FVector({p[0]:.2f},{p[1]:.2f},0),")
    lines.append("};")
    xs = [p[0] for p in fus]; ys = [p[1] for p in fus]
    lines.append(f"//   X[{min(xs):.2f}..{max(xs):.2f}] Y[{min(ys):.2f}..{max(ys):.2f}]")

    tail = full_outline("tail membrane", 6, 40)
    lines.append(f"\n// Tail membrane full outline, {len(tail)} pts (root near X=-27, tip near X=-95)")
    lines.append("static const FVector MantaTail[] = {")
    for p in tail:
        lines.append(f"    FVector({p[0]:.2f},{p[1]:.2f},0),")
    lines.append("};")
    xs = [p[0] for p in tail]; ys = [p[1] for p in tail]
    lines.append(f"//   X[{min(xs):.2f}..{max(xs):.2f}] Y[{min(ys):.2f}..{max(ys):.2f}]")

    # wing membrane landmarks
    wk, wc = parse_path(get_path("wing membrane"))
    lines.append("\n// Wing membrane knots (local SVG -> Unreal cm):")
    for k in wk:
        u = to_unreal(k)
        lines.append(f"//   ({k[0]:.2f},{k[1]:.2f}) -> ({u[0]:.2f},{u[1]:.2f})")

    # wing painting -> wing-local (U,V)
    pk, pc = parse_path(get_path("wing painting"))
    paint = sample_open(pk, pc, 10)
    x_root, span = -179.76554, 371.73
    tip_y = 79.59
    scale = 100.0 / span
    # MantaLE / MantaTE (span 0..100 -> chord) copied from Born2FlapWingMesh.cpp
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
                t = (Y - poly[i-1][0]) / (poly[i][0] - poly[i-1][0])
                return poly[i-1][1] + t * (poly[i][1] - poly[i-1][1])
        return poly[-1][1]
    uv = []
    for (x, y) in paint:
        V = (x - x_root) / span
        Y = V * 100.0
        chord = (tip_y - y) * scale
        le, te = samp(LE, Y), samp(TE, Y)
        U = (chord - le) / (te - le) if abs(te - le) > 1e-9 else 0.0
        uv.append((U, V))
    us = [p[0] for p in uv]; vs = [p[1] for p in uv]
    lines.append(f"\n// Wing painting (right side) mapped to wing-local (U=chord 0LE..1TE, V=span 0root..1tip)")
    lines.append(f"//   U[{min(us):.2f}..{max(us):.2f}] V[{min(vs):.2f}..{max(vs):.2f}]")
    # local bbox
    pxs = [p[0] for p in paint]; pys = [p[1] for p in paint]
    lines.append(f"//   local SVG x[{min(pxs):.2f}..{max(pxs):.2f}] y[{min(pys):.2f}..{max(pys):.2f}]")

    open(r"Tools/_manta_cpp_snippet.txt", "w").write("\n".join(lines))
    print("\n".join(lines[:6]))
    print(f"fuselage {len(fus)} pts, tail {len(tail)} pts, painting {len(uv)} pts")
    print(f"painting U[{min(us):.2f}..{max(us):.2f}] V[{min(vs):.2f}..{max(vs):.2f}]")
    print("written Tools/_manta_cpp_snippet.txt")


if __name__ == "__main__":
    main()
