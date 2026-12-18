"""Replay low-speed reversals and powered strokes through the ABI 33 flight step."""
import ctypes as c
import math
import statistics
import sys
import time
from pathlib import Path


class Output(c.Structure):
    _fields_ = [("values", c.c_double * 18), ("flags", c.c_uint32)]


def run(path, tier, hz):
    lib = c.CDLL(str(Path(path).resolve()))
    ptr, d, i = c.c_void_p, c.c_double, c.c_int32

    def bind(name, result, *args):
        fn = getattr(lib, "b2f_math_" + name)
        fn.restype, fn.argtypes = result, args
        return fn

    assert bind("abi_version", i)() == 33
    assert bind("runtime_init", i)() == 1
    ctx = bind("create_firmware_vehicle", ptr, ptr)(None)
    assert ctx
    try:
        assert bind("set_wing_model", i, ptr, c.c_uint32)(ctx, 2)
        mass = (d * 7)()
        assert bind("get_mass_properties", i, ptr, d, c.POINTER(d))(ctx, 0, mass)
        assert bind("set_mass_frame", i, ptr, d, d, d)(ctx, 0, mass[5], mass[6])
        assert bind("set_solver_quality", i, ptr, d, i)(ctx, 1e-3, 15)
        assert bind("set_wake_resolution", i, ptr, d, d)(ctx, 15 if tier == 2 else 30, 1 if tier == 2 else .5)
        assert bind("set_wake_model", i, ptr, i)(ctx, tier)
        assert bind("set_aero_detail", i, ptr, i)(ctx, tier)
        step = bind("step_firmware_vehicle", i, ptr, c.POINTER(d), c.POINTER(d), c.POINTER(Output))
        out = Output()
        times = []
        failures = []
        for n in range(6 * hz):
            t = n / hz
            pilot = (d * 7)(.72 if (n * 240 // hz) % 200 < 135 else 0, math.sin(4*t), -.14,
                            math.sin(3*t), .739, .5, 1)
            body = (d * 12)(1/hz, 2+4*math.cos(3*t), math.sin(t), math.sin(5*t),
                            2*math.sin(5*t), math.cos(t), -math.sin(t), .5,
                            mass[4], 0, 0, 1)
            start = time.perf_counter_ns()
            ok = step(ctx, pilot, body, c.byref(out))
            times.append((time.perf_counter_ns() - start) / 1e6)
            if not ok:
                failures.append(n)
            else:
                assert all(map(math.isfinite, out.values))
                assert max(map(abs, out.values[8:10])) <= 85
        print(f"{hz} Hz tier {tier}: {len(failures)} rejected, first {failures[:8]}, "
              f"median {statistics.median(times):.3f} ms, "
              f"p95 {sorted(times)[int(.95*len(times))]:.3f} ms, mean {statistics.mean(times):.3f} ms", flush=True)
        return not failures
    finally:
        bind("destroy_firmware_vehicle", None, ptr)(ctx)


if __name__ == "__main__":
    rates = [int(arg) for arg in sys.argv[2:]] or [240, 120, 60]
    sys.exit(0 if all([run(sys.argv[1], tier, hz) for hz in rates for tier in (1, 2)]) else 1)
