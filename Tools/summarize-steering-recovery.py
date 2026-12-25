"""Compare powered-turn TailControlTrace logs after the final yaw-stick release."""
import argparse
import math
import re
import statistics
from pathlib import Path


def vector(line, name):
    match = re.search(rf" {name}=\(([^)]+)\)", line)
    return tuple(map(float, match[1].split(",")))


def recovery(path):
    rows = []
    gate = None
    with path.open(encoding="utf-8-sig", errors="replace") as log:
        for line in log:
            if outcome := re.search(r"PoweredTurnTest (PASS|FAIL) ", line):
                gate = outcome[1]
            stamp = re.search(r"TailControlTrace t=([\d.]+)", line)
            if not stamp or " failures=" not in line or float(stamp[1]) < 3:
                continue
            time = float(stamp[1])
            if int(re.search(r" failures=(\d+)", line)[1]):
                raise ValueError(f"{path.name} reports a physics failure at {time}s")
            pilot = vector(line, "pilot")
            p, q, r = vector(line, "rates")
            u, v, w = vector(line, "velocity")
            cg = float(re.search(r" cg=(\S+)", line)[1])
            slip = math.atan2(v + r*cg, math.hypot(u, w - q*cg))
            shoulder = statistics.mean(vector(line, "shoulders"))
            rows.append((time, pilot, shoulder, math.degrees(p), math.degrees(r), math.degrees(slip)))
    if not gate or not rows or rows[-1][0] < 7.98:
        raise ValueError(f"{path.name} has an incomplete powered-turn trace")
    active = [i for i, row in enumerate(rows) if abs(row[1][3]) > 1e-5]
    if not active or active[-1] + 1 >= len(rows):
        raise ValueError(f"{path.name} needs a yaw pulse followed by centered yaw")
    if any(not 0 < b[0]-a[0] < 0.05 for a, b in zip(rows, rows[1:])):
        raise ValueError(f"{path.name} has duplicate or missing frames")
    post = rows[active[-1]+1:]
    middle = statistics.median(row[2] for row in post)
    # Measure only complete wingbeats. The shoulder position is the achieved
    # left/right mean, which rejects differential steering travel.
    peaks = [i for i in range(2, len(post)-2)
             if post[i][2] > middle and post[i][2] > post[i-1][2]
             and post[i][2] == max(row[2] for row in post[i-2:i+3])]
    if len(peaks) < 3:
        raise ValueError(f"{path.name} needs at least two complete wingbeats after release")
    beats = []
    for start, end in zip(peaks, peaks[1:]):
        samples = post[start:end+1]
        duration = samples[-1][0]-samples[0][0]
        beats.append([sum((b[0]-a[0]) * (a[k]+b[k])/2 for a, b in zip(samples, samples[1:])) / duration
                      for k in (3, 4, 5)])
    peak_roll, peak_yaw = (max(abs(b[k]) for b in beats) for k in (0, 1))
    slip = math.sqrt(statistics.mean(b[2]**2 for b in beats))
    return rows, (gate, post[0][0], len(beats), peak_roll, peak_yaw, slip)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    reference = None
    for path in args.logs:
        rows, (gate, release, count, roll, yaw, slip) = recovery(path)
        commands = [(r[0], r[1]) for r in rows]
        if reference is not None and commands != reference:
            parser.error("Supply traces with matching frame times and pilot commands")
        reference = commands
        print(f"{path.name}  {gate}  release {release:.3f}s  {count} beats  "
              f"peak mean roll {roll:.1f} deg/s  yaw {yaw:.1f} deg/s  RMS mean slip {slip:.1f} deg")
