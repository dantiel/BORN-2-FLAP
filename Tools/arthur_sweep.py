"""Arthurdactylus stability sweep (ABI 33).

Loads the freshly-built born2flap_math.dll directly (bypasses the editor-locked
deployed copy) and searches the forward-swept tailless pterosaur's parameter
space for the least-stall / least-tumble configuration. Also answers the
question: does MORE wing twist (via vertical mount angle -> washout coupling)
make flapping flight more stable?

Usage:
  python Tools/arthur_sweep.py [path-to-dll]
"""
from __future__ import annotations
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tools"))

import ctypes as c  # noqa: E402
import b2f_glide_test as gt  # noqa: E402

GRAVITY = 9.80665
MODEL = 8  # arthurdactylus

DEFAULT_DLL = (ROOT / "MathCore/dist-newstyle/build/x86_64-windows/ghc-9.10.3/"
               "born2flap-math-0.1.0.0/f/born2flap_math/opt/build/born2flap_math/"
               "born2flap_math.dll")


def flight(b2f, *, throttle, speed, pitch_deg, mass_kg, vert_mount, cgx, amp_deg,
           seconds=5.0, hz=480, substeps=4):
    t = gt.make_tuning(mass_kg=mass_kg)
    t.body_mass = mass_kg
    t.vert_mount = vert_mount          # vertical mount incidence [deg] -> washout
    ctx = b2f.new(t, model=MODEL)
    try:
        b2f.lib.b2f_math_set_propulsion.argtypes = [c.c_void_p, c.c_uint32, c.c_void_p,
                                                     c.c_double, c.c_double, c.c_double]
        b2f.lib.b2f_math_set_propulsion.restype = c.c_int32
        rc = b2f.lib.b2f_math_set_propulsion(ctx, 1, None, amp_deg, 0.0, 0.0)
        if rc != 1:
            return None
        m = b2f.mass(ctx, cgx)
        total = max(m["total"], 1e-3)
        I = (max(m["i_xx"], 1e-9), max(m["i_yy"], 1e-9), max(m["i_zz"], 1e-9))
        if not b2f.set_mass_frame(ctx, cgx, I[1], I[2]):
            return None
        dt = 1.0 / hz
        h = dt / substeps
        steps = int(seconds * hz)
        lp = math.radians(pitch_deg)
        q = gt.Quat(math.cos(lp / 2), 0.0, -math.sin(lp / 2), 0.0)
        v_world = (speed * math.cos(lp), 0.0, speed * math.sin(lp))
        omega = (0.0, 0.0, 0.0)
        pos = (0.0, 0.0, 100.0)
        alt0 = pos[2]
        pilot = gt.Pilot(throttle, 0.0, 0.0, 0.0, 0.5, 0.5, 1.0)
        out = None
        max_flap = max_sep = max_rate = 0.0
        sep_sum = sep_n = 0.0
        nan = False
        for _ in range(steps):
            for _ in range(substeps):
                invq = gt.Quat(q.w, -q.x, -q.y, -q.z)
                up_body = invq.rotate((0.0, 0.0, 1.0))
                v_com = invq.rotate(v_world)
                v_body = (v_com[0], v_com[1], v_com[2])
                body = gt.Body(h, v_body, omega, max(pos[2], 0.0), I[0], up_body)
                out = b2f.step(ctx, pilot, body)
                Fb = tuple(out.force[i] for i in range(3))
                Mb = tuple(out.moment[i] for i in range(3))
                Fw = q.rotate(Fb)
                Fw = (Fw[0], Fw[1], Fw[2] - total * GRAVITY)
                v_world = tuple(v_world[i] + Fw[i] / total * h for i in range(3))
                omega = tuple(omega[i] + h * Mb[i] / I[i] for i in range(3))
                q = q.integrate(omega, h)
                pos = tuple(pos[i] + v_world[i] * h for i in range(3))
                max_flap = max(max_flap, abs(out.left), abs(out.right))
                max_sep = max(max_sep, abs(out.separation))
                sep_sum += abs(out.separation)
                sep_n += 1
                rate = math.sqrt(omega[0] ** 2 + omega[1] ** 2 + omega[2] ** 2)
                max_rate = max(max_rate, math.degrees(rate))
                if any(not math.isfinite(x) for x in Fw) or any(not math.isfinite(x) for x in omega):
                    nan = True
        alt_loss = alt0 - pos[2]
        return dict(max_sep=round(max_sep, 2), mean_sep=round(sep_sum / max(sep_n, 1), 2),
                    max_rate=round(max_rate, 1), max_flap=round(max_flap, 1),
                    alt_loss=round(alt_loss, 2), nan=nan)
    finally:
        b2f.lib.b2f_math_destroy_firmware_vehicle(ctx)


def score(r, power):
    """Lower is better. Penalise NaN, stall, tumble; light penalty on alt loss."""
    if r is None or r["nan"]:
        return 1e9
    s = 0.0
    s += r["mean_sep"] * 400.0        # stall is the dominant instability
    s += r["max_rate"] * 0.5          # tumble rate
    s += max(0.0, r["alt_loss"]) * (0.0 if power else 8.0)  # glide should hold altitude
    if not power:
        s += max(0.0, r["max_flap"] - 90.0) * 5.0  # flap should stay bounded
    return s


def main():
    dll = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_DLL
    print(f"DLL: {dll}")
    assert dll.exists(), "fresh DLL not found"
    gt.DLL = dll
    b2f = gt.B2F()
    print(f"ABI={b2f.lib.b2f_math_abi_version()}")

    print("\n=== (1) vertical mount angle [deg] sweep (mass=2.0, cgx=0, amp=35, glide 12 m/s) ===")
    mount_results = []
    for vm in [-9, -6, -3, 0, 3, 6, 9, 12]:
        r = flight(b2f, throttle=0.0, speed=12.0, pitch_deg=-2.0, mass_kg=2.0,
                   vert_mount=vm, cgx=0.0, amp_deg=35.0)
        s = score(r, False)
        mount_results.append((vm, s, r))
        print(f"  vert_mount={vm:+3d}  meanSep={r['mean_sep'] if r else '--'}  "
              f"maxRate={r['max_rate'] if r else '--'} deg/s  altLoss={r['alt_loss'] if r else '--'}  "
              f"score={s:.0f}")
    best_vm = min(mount_results, key=lambda x: x[1])
    print(f"  >> best mount angle: {best_vm[0]} (score {best_vm[1]:.0f})")

    print("\n=== (2) mass [kg] sweep (best mount, cgx=0, amp=35, glide 12 m/s) ===")
    mass_results = []
    for mass in [1.4, 1.7, 2.0, 2.3, 2.6, 3.0]:
        r = flight(b2f, throttle=0.0, speed=12.0, pitch_deg=-2.0, mass_kg=mass,
                   vert_mount=best_vm[0], cgx=0.0, amp_deg=35.0)
        s = score(r, False)
        mass_results.append((mass, s, r))
        print(f"  mass={mass:.1f}  meanSep={r['mean_sep'] if r else '--'}  "
              f"maxRate={r['max_rate'] if r else '--'}  score={s:.0f}")
    best_mass = min(mass_results, key=lambda x: x[1])
    print(f"  >> best mass: {best_mass[0]} (score {best_mass[1]:.0f})")

    print("\n=== (3) CG x [m] sweep (best mount+mass, amp=35, glide 12 m/s) ===")
    cg_results = []
    for cgx in [-0.35, -0.20, -0.10, 0.0, 0.10, 0.20]:
        r = flight(b2f, throttle=0.0, speed=12.0, pitch_deg=-2.0, mass_kg=best_mass[0],
                   vert_mount=best_vm[0], cgx=cgx, amp_deg=35.0)
        s = score(r, False)
        cg_results.append((cgx, s, r))
        print(f"  cgx={cgx:+.2f}  meanSep={r['mean_sep'] if r else '--'}  "
              f"maxRate={r['max_rate'] if r else '--'}  score={s:.0f}")
    best_cg = min(cg_results, key=lambda x: x[1])
    print(f"  >> best cgx: {best_cg[0]} (score {best_cg[1]:.0f})")

    print("\n=== (4) flap amplitude [deg] sweep (best so far, POWER 12 m/s) ===")
    amp_results = []
    for amp in [20, 30, 40, 50, 60]:
        r = flight(b2f, throttle=1.0, speed=12.0, pitch_deg=-1.0, mass_kg=best_mass[0],
                   vert_mount=best_vm[0], cgx=best_cg[0], amp_deg=amp)
        s = score(r, True)
        amp_results.append((amp, s, r))
        print(f"  amp={amp:+.0f}  meanSep={r['mean_sep'] if r else '--'}  "
              f"maxFlap={r['max_flap'] if r else '--'}  maxRate={r['max_rate'] if r else '--'}  "
              f"score={s:.0f}")
    best_amp = min(amp_results, key=lambda x: x[1])

    print("\n=== (5) does MORE twist (mount angle) help POWERED flapping? ===")
    for vm in [best_vm[0] - 6, best_vm[0], best_vm[0] + 6, best_vm[0] + 12]:
        r = flight(b2f, throttle=1.0, speed=12.0, pitch_deg=-1.0, mass_kg=best_mass[0],
                   vert_mount=vm, cgx=best_cg[0], amp_deg=35.0)
        print(f"  vert_mount={vm:+3d}  meanSep={r['mean_sep'] if r else '--'}  "
              f"maxRate={r['max_rate'] if r else '--'}  score={score(r, True):.0f}")

    print("\n=== RESULT ===")
    print(f"  vert_mount={best_vm[0]} deg  mass={best_mass[0]} kg  cgx={best_cg[0]} m  "
          f"amp={best_amp[0]} deg")
    return 0


if __name__ == "__main__":
    sys.exit(main())
