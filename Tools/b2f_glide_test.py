"""BORN 2 FLAP — self-contained glide/yaw/aeroelasticity probe (ABI 33).

Does NOT import b2f_harness (that module is pinned to an older ABI). Defines
the ABI-33 struct layouts directly and measures the three things the in-game
feel depends on:

  glide    -- launch at speed/pitch, throttle=0, hold ROLL stick; report roll
              rate, heading (yaw) rate, sideslip, speed & altitude retention.
  yaw      -- fixed-airspeed flap with full RUDDER; report Mx/My/Mz authority.
  shape    -- fixed-airspeed glide; report per-strip bend_m + twist_elastic_rad
              (the aeroelastic washout) as a function of span fraction.
  sweep    -- one-line shape summary across glide speeds (stall-delay proxy).

Usage:
  python Tools/b2f_glide_test.py glide [--speed 8] [--pitch -4] [--mass 0.050]
  python Tools/b2f_glide_test.py yaw   [--speed 6]
  python Tools/b2f_glide_test.py shape [--speed 8]
  python Tools/b2f_glide_test.py sweep
"""

from __future__ import annotations

import argparse
import ctypes as c
import math
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DLL = ROOT / "Unreal/Born2Flap/Binaries/ThirdParty/born2flap_math.dll"
ABI = 33
GRAVITY = 9.80665

# --------------------------------------------------------------------------- #
# ABI-33 layouts (Native/include/born2flap_math.h)
# --------------------------------------------------------------------------- #


class Pilot(c.Structure):
    _fields_ = [("throttle", c.c_double), ("roll", c.c_double), ("pitch", c.c_double),
                ("yaw", c.c_double), ("speed_mod", c.c_double), ("phase_mod", c.c_double),
                ("throttle_mode", c.c_double)]


class Body(c.Structure):
    _fields_ = [("dt", c.c_double), ("v", c.c_double * 3), ("w", c.c_double * 3),
                ("ground", c.c_double), ("inertia", c.c_double), ("up", c.c_double * 3)]


class Output(c.Structure):
    _fields_ = [("force", c.c_double * 3), ("moment", c.c_double * 3),
                ("power", c.c_double), ("separation", c.c_double),
                ("left", c.c_double), ("right", c.c_double),
                ("back_left", c.c_double), ("back_right", c.c_double),
                ("soc", c.c_double), ("envelope", c.c_double), ("coverage", c.c_double),
                ("phase_err", c.c_double), ("k_gain", c.c_double), ("flap_hz", c.c_double),
                ("flags", c.c_uint32)]


class Mass(c.Structure):
    _fields_ = [("total", c.c_double), ("fuselage", c.c_double), ("wing", c.c_double),
                ("tail", c.c_double), ("inertia", c.c_double * 3)]


class WingSection(c.Structure):
    _fields_ = [("span", c.c_double), ("chord", c.c_double), ("bend", c.c_double),
                ("twist_geo", c.c_double), ("twist_elastic", c.c_double), ("camber", c.c_double)]


_TUNING_FIELDS = [
    "servo_speed", "stall_torque", "backdrive", "bat_v", "bat_r", "bat_ah",
    "bat_c", "bat_burst_c", "flap_freq", "tail_elev", "glide_angle",
    "stroke_ferocity", "aileron_scale", "elevator_scale", "flap_centre",
    "body_mass", "vert_mount", "return_ferocity", "yaw_scale",
    "stroke_skew", "return_skew", "shape_mix", "thrust_shape_mix",
    "thrust_expo", "aileron_skew_mix", "throttle_skew_rate_mix",
    "aileron_skew_rate_mix", "elevator_ferocity_mix", "phase_shift",
    "back_stroke_scale", "back_centre", "back_aileron_scale",
]


class Tuning(c.Structure):
    _fields_ = [(n, c.c_double) for n in _TUNING_FIELDS]


class B2F:
    def __init__(self):
        self.lib = c.CDLL(str(DLL.resolve()))
        assert self.lib.b2f_math_abi_version() == ABI, "ABI mismatch"
        assert self.lib.b2f_math_runtime_init() == 1
        self.lib.b2f_math_create_firmware_vehicle.restype = c.c_void_p
        self.lib.b2f_math_create_firmware_vehicle.argtypes = [c.c_void_p]
        self.lib.b2f_math_destroy_firmware_vehicle.argtypes = [c.c_void_p]
        self.lib.b2f_math_reconfigure_firmware_vehicle.argtypes = [c.c_void_p, c.POINTER(Tuning)]
        self.lib.b2f_math_step_firmware_vehicle.argtypes = [c.c_void_p, c.POINTER(Pilot), c.POINTER(Body), c.POINTER(Output)]
        self.lib.b2f_math_get_mass_properties.argtypes = [c.c_void_p, c.c_double, c.POINTER(Mass)]
        self.lib.b2f_math_set_wing_model.argtypes = [c.c_void_p, c.c_uint32]
        self.lib.b2f_math_get_wing_shape.argtypes = [c.c_void_p, c.c_uint32, c.POINTER(WingSection), c.POINTER(WingSection)]
        self.lib.b2f_math_set_mass_frame.argtypes = [c.c_void_p, c.c_double, c.c_double, c.c_double]
        self.lib.b2f_math_set_mass_frame.restype = c.c_int32
        self.lib.b2f_math_get_external_force.argtypes = [c.c_void_p, c.POINTER(c.c_double * 3)]
        self.lib.b2f_math_get_external_force.restype = c.c_int32

    def new(self, t: Tuning, model: int = 2) -> int:
        ctx = self.lib.b2f_math_create_firmware_vehicle(None)
        assert ctx, "create failed"
        self.lib.b2f_math_set_wing_model(ctx, model)
        assert self.lib.b2f_math_reconfigure_firmware_vehicle(ctx, c.byref(t)) == 1
        return ctx

    def mass(self, ctx, cgx=0.0):
        m = Mass()
        self.lib.b2f_math_get_mass_properties(ctx, cgx, c.byref(m))
        return dict(total=m.total, fuselage=m.fuselage, wing=m.wing, tail=m.tail,
                    i_xx=m.inertia[0], i_yy=m.inertia[1], i_zz=m.inertia[2])

    def set_mass_frame(self, ctx, cgx, iy, iz):
        return self.lib.b2f_math_set_mass_frame(ctx, cgx, iy, iz) == 1

    def external_force(self, ctx):
        arr = (c.c_double * 3)()
        if self.lib.b2f_math_get_external_force(ctx, arr) == 1:
            return (arr[0], arr[1], arr[2])
        return (0.0, 0.0, 0.0)

    def step(self, ctx, pilot, body):
        out = Output()
        if self.lib.b2f_math_step_firmware_vehicle(ctx, c.byref(pilot), c.byref(body), c.byref(out)) != 1:
            raise RuntimeError('Firmware vehicle step failed')
        return out


def make_tuning(*, mass_kg=0.050, glide_angle=-4.0, aileron_scale=40.0,
                elevator_scale=60.0, yaw_scale=60.0, tail_elev=-2.3,
                stroke_ferocity=62.0, return_ferocity=42.0) -> Tuning:
    vals = dict(
        servo_speed=750.0, stall_torque=1.33, backdrive=20.0,
        bat_v=7.4, bat_r=0.05, bat_ah=0.35, bat_c=30.0, bat_burst_c=60.0,
        flap_freq=50.0, tail_elev=tail_elev, glide_angle=glide_angle,
        stroke_ferocity=stroke_ferocity, aileron_scale=aileron_scale,
        elevator_scale=elevator_scale, flap_centre=0.0, body_mass=mass_kg,
        vert_mount=0.0, return_ferocity=return_ferocity, yaw_scale=yaw_scale,
        stroke_skew=0.0, return_skew=0.0, shape_mix=0.0, thrust_shape_mix=0.0,
        thrust_expo=0.0, aileron_skew_mix=60.0, throttle_skew_rate_mix=0.0,
        aileron_skew_rate_mix=0.0, elevator_ferocity_mix=0.0, phase_shift=0.0,
        back_stroke_scale=100.0, back_centre=0.0, back_aileron_scale=100.0,
    )
    return Tuning(**vals)


class Quat:
    __slots__ = ("w", "x", "y", "z")

    def __init__(self, w=1.0, x=0.0, y=0.0, z=0.0):
        self.w, self.x, self.y, self.z = w, x, y, z

    def rotate(self, v):
        w, x, y, z = self.w, self.x, self.y, self.z
        vx, vy, vz = v
        tx = 2 * (y * vz - z * vy)
        ty = 2 * (z * vx - x * vz)
        tz = 2 * (x * vy - y * vx)
        return (vx + w * tx + (y * tz - z * ty),
                vy + w * ty + (z * tx - x * tz),
                vz + w * tz + (x * ty - y * tx))

    def integrate(self, body_rates, dt):
        wx, wy, wz = body_rates
        rate = math.sqrt(wx * wx + wy * wy + wz * wz)
        if rate == 0:
            return self
        half_angle = 0.5 * rate * dt
        scale = math.sin(half_angle) / rate
        a, b, c, d = math.cos(half_angle), scale * wx, scale * wy, scale * wz
        w, x, y, z = self.w, self.x, self.y, self.z
        return Quat(w*a-x*b-y*c-z*d, w*b+x*a+y*d-z*c,
                    w*c-x*d+y*a+z*b, w*d+x*c-y*b+z*a)

    def euler(self):
        w, x, y, z = self.w, self.x, self.y, self.z
        sinp = max(-1.0, min(1.0, 2 * (w * y - z * x)))
        pitch = math.asin(sinp)
        roll = math.atan2(2 * (w * x + y * z), 1 - 2 * (x * x + y * y))
        yaw = math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z))
        return roll, pitch, yaw


def _yaw_of(q):
    return math.atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z))


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def glide(b2f, *, roll_cmd, speed, pitch_deg, seconds=6.0, hz=480, mass_kg=0.050,
          substeps=4, cg_offset_mm=0.0):
    """6-DOF glide, mirroring the Unreal FlightPawn's integration recipe.

    The engine takes BODY-frame origin velocity, BODY-frame world-up, and a mass
    frame (CG x + y/z inertias). It returns a host-equivalent force (which
    compensates for host gravity) and an origin-frame moment; the host shifts the moment to
    the CG with the raw surface force and adds gravity once. The previous
    version fed world velocity into body.v (frame bug) and hard-coded up=(0,0,1),
    turning every bank into a spurious sideslip and diverging the explicit
    integrator.
    """
    t = make_tuning(mass_kg=mass_kg)
    ctx = b2f.new(t)
    try:
        cgx = -cg_offset_mm / 1000.0          # aft-positive UI -> -x body
        cg_body = (cgx, 0.0, 0.0)
        m = b2f.mass(ctx, cgx)                # dry tensor about the CG
        total = max(m["total"], 1e-3)
        I = (max(m["i_xx"], 1e-9), max(m["i_yy"], 1e-9), max(m["i_zz"], 1e-9))
        Ix, Iy, Iz = I
        if not b2f.set_mass_frame(ctx, cgx, Iy, Iz):
            raise RuntimeError('The solver rejected the host mass frame')
        dt = 1.0 / hz
        h = dt / substeps
        steps = int(seconds * hz)
        lp = math.radians(pitch_deg)
        q = Quat(math.cos(lp / 2), 0.0, -math.sin(lp / 2), 0.0)
        v_world = (speed * math.cos(lp), 0.0, speed * math.sin(lp))
        omega = (0.0, 0.0, 0.0)
        pos = (0.0, 0.0, 50.0)
        alt = pos[2]
        pilot = Pilot(0.0, roll_cmd, 0.0, 0.0, 0.5, 0.5, 1.0)
        h0 = _yaw_of(q)
        prev_roll = prev_heading = None
        rr_sum = rr_n = 0.0
        max_roll = max_yawrate = max_ss = 0.0
        alt0 = alt
        sep_sum = sep_n = 0.0
        crashed = False
        vfinal = speed
        out = None
        for i in range(steps):
            for _ in range(substeps):
                invq = Quat(q.w, -q.x, -q.y, -q.z)
                up_body = invq.rotate((0.0, 0.0, 1.0))
                v_com_body = invq.rotate(v_world)
                # Engine wants ORIGIN velocity: v_origin = v_com - omega x r_com
                v_body = (v_com_body[0] - (omega[1] * cg_body[2] - omega[2] * cg_body[1]),
                          v_com_body[1] - (omega[2] * cg_body[0] - omega[0] * cg_body[2]),
                          v_com_body[2] - (omega[0] * cg_body[1] - omega[1] * cg_body[0]))
                body = Body(h, (v_body[0], v_body[1], v_body[2]),
                            (omega[0], omega[1], omega[2]),
                            max(alt, 0.0), Ix, (up_body[0], up_body[1], up_body[2]))
                out = b2f.step(ctx, pilot, body)
                Fb = (out.force[0], out.force[1], out.force[2])
                Mb = (out.moment[0], out.moment[1], out.moment[2])
                # Shift origin-frame moment to the CG using the raw surface force.
                ext = b2f.external_force(ctx)
                Mcg = (Mb[0] - (cg_body[1] * ext[2] - cg_body[2] * ext[1]),
                       Mb[1] - (cg_body[2] * ext[0] - cg_body[0] * ext[2]),
                       Mb[2] - (cg_body[0] * ext[1] - cg_body[1] * ext[0]))
                Fw = q.rotate(Fb)
                Fw = (Fw[0], Fw[1], Fw[2] - total * GRAVITY)
                v_world = (v_world[0] + Fw[0] / total * h,
                           v_world[1] + Fw[1] / total * h,
                           v_world[2] + Fw[2] / total * h)
                # The ABI already includes gyroscopic coupling in the solved
                # angular impulse. Apply the same predictor as the pawn.
                omega = tuple(rate + h * moment / inertia
                              for rate, moment, inertia in zip(omega, Mcg, I))
                q = q.integrate(omega, h)
                pos = (pos[0] + v_world[0] * h, pos[1] + v_world[1] * h,
                       pos[2] + v_world[2] * h)
                alt = pos[2]
            roll, _, _ = q.euler()
            roll = -roll  # Unreal roll is positive for right-wing-down.
            heading = _yaw_of(q)
            invq = Quat(q.w, -q.x, -q.y, -q.z)
            vbody = invq.rotate(v_world)
            ss = math.degrees(math.atan2(vbody[1], max(1e-3, vbody[0])))
            if prev_roll is not None and i < int(1.5 * hz):
                rr_sum += (math.degrees(roll) - prev_roll) / dt
                rr_n += 1
            max_roll = max(max_roll, abs(math.degrees(roll)))
            if prev_heading is not None:
                d = heading - prev_heading
                while d > math.pi:
                    d -= 2 * math.pi
                while d < -math.pi:
                    d += 2 * math.pi
                yr = d / dt
            else:
                yr = 0.0
            max_yawrate = max(max_yawrate, abs(math.degrees(yr)))
            max_ss = max(max_ss, abs(ss))
            sep_sum += out.separation
            sep_n += 1
            vfinal = math.sqrt(v_world[0] ** 2 + v_world[1] ** 2 + v_world[2] ** 2)
            prev_roll = math.degrees(roll)
            prev_heading = heading
            if alt <= 0.0 and i > hz // 2:
                crashed = True
                break
        d_heading = heading - h0
        while d_heading > math.pi:
            d_heading -= 2 * math.pi
        while d_heading < -math.pi:
            d_heading += 2 * math.pi
        return dict(
            roll_cmd=roll_cmd, max_roll=round(max_roll, 1),
            roll_rate=round(rr_sum / max(rr_n, 1), 1),
            d_heading=round(math.degrees(d_heading), 1),
            yaw_rate=round(max_yawrate, 1), sideslip=round(max_ss, 1),
            alt_loss=round(alt0 - alt, 1), v_end=round(vfinal, 1),
            mean_sep=round(sep_sum / max(sep_n, 1), 2), crashed=crashed)
    finally:
        b2f.lib.b2f_math_destroy_firmware_vehicle(ctx)


def yaw_auth(b2f, *, speed, rudder=1.0, seconds=3.0, hz=480, warmup=1.0, mass_kg=0.050):
    t = make_tuning(mass_kg=mass_kg)
    ctx = b2f.new(t)
    try:
        dt = 1.0 / hz
        body = Body(dt, (speed, 0.0, 0.0), (0.0, 0.0, 0.0), 1000.0, 0.008, (0.0, 0.0, 1.0))
        pilot = Pilot(1.0, 0.0, 0.0, rudder, 0.5, 0.5, 1.0)
        mx = my = mz = 0.0
        n = 0
        warm = int(warmup * hz)
        for i in range(int(seconds * hz)):
            out = b2f.step(ctx, pilot, body)
            if i >= warm:
                mx += out.moment[0]; my += out.moment[1]; mz += out.moment[2]
                n += 1
        return dict(Mx=round(mx / n, 4), My=round(my / n, 4), Mz=round(mz / n, 4))
    finally:
        b2f.lib.b2f_math_destroy_firmware_vehicle(ctx)


def shape(b2f, *, speed, seconds=3.0, hz=480, warmup=1.0, mass_kg=0.050):
    """Return list of (span_fraction, bend_m, twist_elastic_deg) for the right wing."""
    t = make_tuning(mass_kg=mass_kg)
    ctx = b2f.new(t)
    try:
        dt = 1.0 / hz
        body = Body(dt, (speed, 0.0, 0.0), (0.0, 0.0, 0.0), 1000.0, 0.008, (0.0, 0.0, 1.0))
        pilot = Pilot(0.0, 0.0, 0.0, 0.0, 0.5, 0.5, 1.0)
        warm = int(warmup * hz)
        for i in range(int(seconds * hz)):
            b2f.step(ctx, pilot, body)
        L = (WingSection * 16)()
        R = (WingSection * 16)()
        n = b2f.lib.b2f_math_get_wing_shape(ctx, 16, L, R)
        return [(round(R[i].span, 2), round(R[i].bend * 1000, 2),
                 round(math.degrees(R[i].twist_elastic), 2)) for i in range(n)]
    finally:
        b2f.lib.b2f_math_destroy_firmware_vehicle(ctx)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["glide", "yaw", "shape", "sweep"])
    ap.add_argument("--speed", type=float, default=8.0)
    ap.add_argument("--pitch", type=float, default=-4.0)
    ap.add_argument("--mass", type=float, default=0.050)
    args = ap.parse_args()

    b2f = B2F()
    if args.mode == "glide":
        for roll in (0.0, 0.3, 0.6, 1.0):
            r = glide(b2f, roll_cmd=roll, speed=args.speed, pitch_deg=args.pitch, mass_kg=args.mass)
            print(f"roll={r['roll_cmd']:+.1f}  rollRate={r['roll_rate']:+.1f}deg/s "
                  f"maxRoll={r['max_roll']:+.1f}  dHead={r['d_heading']:+.1f}deg "
                  f"yawRate={r['yaw_rate']:+.1f}deg/s  ss={r['sideslip']:+.1f}deg "
                  f"altLoss={r['alt_loss']:.1f}m  vEnd={r['v_end']:.1f}m/s sep={r['mean_sep']:.2f}")
    elif args.mode == "yaw":
        print("flap yaw authority:", yaw_auth(b2f, speed=args.speed, mass_kg=args.mass))
    elif args.mode == "shape":
        for row in shape(b2f, speed=args.speed, mass_kg=args.mass):
            print(f"span={row[0]:.2f}  bend={row[1]:+5.2f}mm  twistElastic={row[2]:+5.2f}deg")
    else:
        for v in (6, 8, 10, 12):
            r = glide(b2f, roll_cmd=0.0, speed=v, pitch_deg=-4.0, mass_kg=args.mass)
            print(f"v={v}  altLoss={r['alt_loss']}m  vEnd={r['v_end']}  sep={r['mean_sep']}")


if __name__ == "__main__":
    main()