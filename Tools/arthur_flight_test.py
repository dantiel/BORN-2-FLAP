"""Arthurdactylus (physics model 8, gearbox) 6-DOF flight probe (ABI 33).

Runs the real born2flap_math.dll with the giant 4.5 m / 2.0 kg gearbox
ornithopter and reports whether it (a) holds a glide without divergence and
(b) flies under power with bounded flap angle. Mirrors the Unreal FlightPawn
integration recipe (same frames/mass-frame/g-gravity handling as
b2f_glide_test.glide).
"""
from __future__ import annotations
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tools"))

import ctypes as c  # noqa: E402

from b2f_glide_test import (  # noqa: E402
    B2F, Tuning, make_tuning, Pilot, Body, Output, Quat, _yaw_of, _cross)

GRAVITY = 9.80665
MODEL = 8          # physics id: arthurdactylus
MASS = 2.0


def flight(b2f, *, throttle, speed, pitch_deg, seconds=8.0, hz=480, substeps=4,
           amp_deg=35.0, dihedral_deg=0.0, elevon_v_deg=0.0):
    t = make_tuning(mass_kg=MASS)
    ctx = b2f.new(t, model=MODEL)
    try:
        # Configure the GEARBOX drive (propulsionType=1) — otherwise the
        # context falls back to the default servo pair (the SERVO-tab bug).
        b2f.lib.b2f_math_set_propulsion.argtypes = [c.c_void_p, c.c_uint32, c.c_void_p,
                                                     c.c_double, c.c_double, c.c_double]
        b2f.lib.b2f_math_set_propulsion.restype = c.c_int32
        rc = b2f.lib.b2f_math_set_propulsion(ctx, 1, None, amp_deg, dihedral_deg, elevon_v_deg)
        assert rc == 1, f"set_propulsion failed rc={rc}"
        m = b2f.mass(ctx, 0.0)
        total = max(m["total"], 1e-3)
        I = (max(m["i_xx"], 1e-9), max(m["i_yy"], 1e-9), max(m["i_zz"], 1e-9))
        if not b2f.set_mass_frame(ctx, 0.0, I[1], I[2]):
            raise RuntimeError("mass frame rejected")
        dt = 1.0 / hz
        h = dt / substeps
        steps = int(seconds * hz)
        lp = math.radians(pitch_deg)
        q = Quat(math.cos(lp / 2), 0.0, -math.sin(lp / 2), 0.0)
        v_world = (speed * math.cos(lp), 0.0, speed * math.sin(lp))
        omega = (0.0, 0.0, 0.0)
        pos = (0.0, 0.0, 100.0)
        alt0 = pos[2]
        pilot = Pilot(throttle, 0.0, 0.0, 0.0, 0.5, 0.5, 1.0)
        out = None
        max_flap = 0.0
        max_sep = 0.0
        max_abs_rate = 0.0
        nan = False
        for _ in range(steps):
            for _ in range(substeps):
                invq = Quat(q.w, -q.x, -q.y, -q.z)
                up_body = invq.rotate((0.0, 0.0, 1.0))
                v_com = invq.rotate(v_world)
                v_body = (v_com[0] - (omega[1] * 0.0 - omega[2] * 0.0),
                          v_com[1], v_com[2])
                body = Body(h, v_body, omega, max(pos[2], 0.0), I[0], up_body)
                out = b2f.step(ctx, pilot, body)
                Fb = tuple(out.force[i] for i in range(3))
                Mb = tuple(out.moment[i] for i in range(3))
                ext = b2f.external_force(ctx)
                Mcg = (Mb[0], Mb[1] - (0.0 - 0.0 * ext[0]), Mb[2])
                Fw = q.rotate(Fb)
                Fw = (Fw[0], Fw[1], Fw[2] - total * GRAVITY)
                v_world = tuple(v_world[i] + Fw[i] / total * h for i in range(3))
                omega = tuple(omega[i] + h * Mcg[i] / I[i] for i in range(3))
                q = q.integrate(omega, h)
                pos = tuple(pos[i] + v_world[i] * h for i in range(3))
                max_flap = max(max_flap, abs(out.left), abs(out.right))
                max_sep = max(max_sep, abs(out.separation))
                rate = math.sqrt(omega[0]**2 + omega[1]**2 + omega[2]**2)
                max_abs_rate = max(max_abs_rate, math.degrees(rate))
                if any(not math.isfinite(x) for x in Fw) or any(not math.isfinite(x) for x in omega):
                    nan = True
        vfinal = math.sqrt(sum(x * x for x in v_world))
        alt_loss = alt0 - pos[2]
        roll, pitch, _ = q.euler()
        return dict(mass=round(total, 3), v_end=round(vfinal, 2), alt_loss=round(alt_loss, 2),
                    max_flap=round(max_flap, 1), max_sep=round(max_sep, 2),
                    max_rate=round(max_abs_rate, 1), roll=round(math.degrees(-roll), 1),
                    pitch=round(math.degrees(pitch), 1), nan=nan, flags=out.flags)
    finally:
        b2f.lib.b2f_math_destroy_firmware_vehicle(ctx)


def main():
    b2f = B2F()
    print("=== Arthurdactylus (model 8, gearbox, 2.0 kg, 4.5 m) ===")
    for label, kw in [
        ("glide 12 m/s", dict(throttle=0.0, speed=12.0, pitch_deg=-2.0)),
        ("glide 15 m/s", dict(throttle=0.0, speed=15.0, pitch_deg=-2.0)),
        ("power 12 m/s", dict(throttle=1.0, speed=12.0, pitch_deg=-1.0)),
        ("power 8 m/s ", dict(throttle=1.0, speed=8.0, pitch_deg=-2.0)),
    ]:
        r = flight(b2f, **kw)
        status = "CRASH/NaN" if r["nan"] else "ok"
        print(f"  {label}: {status}  vEnd={r['v_end']}m/s  altLoss={r['alt_loss']}m  "
              f"maxFlap={r['max_flap']}deg  maxSep={r['max_sep']}  "
              f"maxRate={r['max_rate']}deg/s  roll={r['roll']}deg  pitch={r['pitch']}deg")
    return 0


if __name__ == "__main__":
    sys.exit(main())