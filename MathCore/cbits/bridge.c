#include <HsFFI.h>
/* The wasm32-wasi RTS provides hs_init_with_rtsopts (T symbol in libHSrts) but
 * its bundled HsFFI.h only declares hs_init. Declare it here so the reactor can
 * opt into RtsOptsAll: plain hs_init() forces RtsOptsSafeOnly, which rejects
 * -A/-M/-K ("Most RTS options are disabled. Use hs_init_with_rtsopts()..."). */
extern void hs_init_with_rtsopts(int *argc, char **argv[]);
#include <stdatomic.h>

#if defined(_WIN32)
#define B2F_EXPORT __declspec(dllexport)
#else
#define B2F_EXPORT __attribute__((visibility("default")))
#endif

/* -------------------------------------------------------------------------
 * iOS RTS link-time overrides.
 *
 * The ghc-ios toolchain ships GHC's RTS with strong definitions of
 * mprotectForLinker (MMap.o) and osReserveHeapMemory (OSMem.o). On iOS both
 * must be replaced; Tools/weaken-rts-symbols.py marks the RTS definitions
 * N_WEAK_DEF so these strong definitions win at link time.
 *
 *   mprotectForLinker   -> no-op. GHC's linker makes pages executable with
 *                          mprotect(PROT_EXEC); iOS W^X forbids runtime JIT
 *                          (MAP_JIT) and kills the process with "Invalid Page".
 *                          A static build has no dynamically-loaded code, so
 *                          this call is unnecessary and a no-op is correct.
 *
 *   osReserveHeapMemory  -> capped reservation. GHC defaults to reserving
 *                          1 TiB of address space up front; iOS grants ~1 GB
 *                          and rejects the giant mmap. Cap it to a device-
 *                          friendly size instead.
 *
 * Only compiled for the iOS static-library build (Tools/build-math-ios.sh
 * passes -DB2F_IOS_RTS=1). Desktop/macOS/Windows builds keep the RTS defaults.
 * ------------------------------------------------------------------------- */
#if defined(B2F_IOS_RTS)

#include <stdint.h>
#include <stddef.h>
#include <sys/mman.h>
#include <unistd.h>

void mprotectForLinker(void *start, size_t len, int mode) {
    (void)start; (void)len; (void)mode;
}

void *osReserveHeapMemory(void *startAddressPtr, uintptr_t *len) {
    const uintptr_t maxHeap = (uintptr_t)512 * 1024 * 1024; /* 512 MiB */

    uintptr_t size = *len;
    if (size > maxHeap) {
        size = maxHeap;
    }

    uintptr_t pageSize = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (pageSize == 0 || pageSize == (uintptr_t)-1) {
        pageSize = 4096;
    }
    size &= ~(pageSize - 1);
    if (size < pageSize) {
        size = pageSize;
    }

    /* Reserve address space without committing (PROT_NONE); the RTS commits
     * pages later with osCommitMemory (RW, not RWX — no W^X violation). */
    void *base = mmap(startAddressPtr, size, PROT_NONE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED && startAddressPtr != NULL) {
        /* The hint (often a high address) may be unmappable on iOS. */
        base = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    }
    if (base == MAP_FAILED) {
        return NULL; /* the RTS caller barfs with a useful message */
    }

    *len = size;
    return base;
}

/* -------------------------------------------------------------------------
 * RTS diagnostic routing.
 *
 * GHC's RtsMessages.c defines barf/errorBelch/sysErrorBelch/debugBelch as
 * strong symbols whose default implementations fprintf(stderr, ...). On iOS
 * there is no terminal, so a runtime panic's message goes nowhere and the
 * RTS then calls stg_exit() silently. The ghc-ios toolchain documents this as
 * the third required link-time override: "barf and friends route through
 * os_log, so runtime panics are readable in Console".
 *
 * Tools/weaken-rts-symbols.py marks the RTS definitions in RtsMessages.o
 * N_WEAK_DEF so these strong overrides win at link time. Each override also
 * writes to stderr so `devicectl device process launch --console` captures it.
 * ------------------------------------------------------------------------- */
#include <os/log.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static void b2f_rts_emit(const char *tag, const char *fmt, va_list ap)
{
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    fprintf(stderr, "[ghc-rts:%s] %s\n", tag, buf);

    static os_log_t log;
    if (!log) {
        log = os_log_create("com.darographix.Born2Flap", "ghc-rts");
    }
    os_log_error(log, "[%{public}s] %{public}s", tag, buf);
}

void debugBelch(const char *s, ...)
{
    va_list ap; va_start(ap, s); b2f_rts_emit("debug", s, ap); va_end(ap);
}

int vdebugBelch(const char *s, va_list ap)
{
    b2f_rts_emit("debug", s, ap);
    return 0;
}

void errorBelch(const char *s, ...)
{
    va_list ap; va_start(ap, s); b2f_rts_emit("error", s, ap); va_end(ap);
}

void verrorBelch(const char *s, va_list ap)
{
    b2f_rts_emit("error", s, ap);
}

void sysErrorBelch(const char *s, ...)
{
    va_list ap; va_start(ap, s); b2f_rts_emit("syserror", s, ap); va_end(ap);
}

void vsysErrorBelch(const char *s, va_list ap)
{
    b2f_rts_emit("syserror", s, ap);
}

void barf(const char *s, ...)
{
    va_list ap; va_start(ap, s); b2f_rts_emit("barf", s, ap); va_end(ap);
    exit(1);
}

void vbarf(const char *s, va_list ap)
{
    b2f_rts_emit("barf", s, ap);
    exit(1);
}

#endif /* B2F_IOS_RTS */

static int b2f_rts_started = 0;
static atomic_flag b2f_init_lock = ATOMIC_FLAG_INIT;

extern HsWord32 hs_b2f_math_abi_version(void);
extern HsInt32 hs_b2f_math_runtime_init(void);
extern void hs_b2f_math_runtime_shutdown(void);
extern void hs_b2f_math_prime_models(void);
extern HsPtr hs_b2f_math_create_default_vehicle(void);
extern void hs_b2f_math_destroy_vehicle(HsPtr context);
extern HsInt32 hs_b2f_math_step_vehicle(HsPtr context, HsPtr input, HsPtr output);
extern HsPtr hs_b2f_math_create_firmware_vehicle(HsPtr config);
extern void hs_b2f_math_destroy_firmware_vehicle(HsPtr context);
extern HsInt32 hs_b2f_math_step_firmware_vehicle(HsPtr context, HsPtr pilot, HsPtr body, HsPtr output);
extern HsInt32 hs_b2f_math_set_stabilization(HsPtr context, HsWord32 enabled);
extern HsInt32 hs_b2f_math_set_wind_phase_noise(HsPtr context, HsDouble noise);
extern HsInt32 hs_b2f_math_reconfigure_firmware_vehicle(HsPtr context, HsPtr tuning);
extern HsInt32 hs_b2f_math_get_wing_shape(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right);
extern HsInt32 hs_b2f_math_get_wing_forces(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right);
extern HsInt32 hs_b2f_math_get_wing_fields(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right);
extern HsInt32 hs_b2f_math_get_back_wing_fields(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right);
extern HsInt32 hs_b2f_math_set_strip_wind(HsPtr context, HsWord32 count, HsPtr left, HsPtr right);
B2F_EXPORT HsInt32 b2f_math_get_wing_fields(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right) {
    return hs_b2f_math_get_wing_fields(context, capacity, left, right);
}
B2F_EXPORT HsInt32 b2f_math_get_back_wing_fields(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right) {
    return hs_b2f_math_get_back_wing_fields(context, capacity, left, right);
}
B2F_EXPORT HsInt32 b2f_math_set_strip_wind(HsPtr context, HsWord32 count, HsPtr left, HsPtr right) {
    return hs_b2f_math_set_strip_wind(context, count, left, right);
}

B2F_EXPORT HsInt32 b2f_math_get_wing_shape(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right) {
    return hs_b2f_math_get_wing_shape(context, capacity, left, right);
}
B2F_EXPORT HsInt32 b2f_math_get_wing_forces(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right) {
    return hs_b2f_math_get_wing_forces(context, capacity, left, right);
}
extern HsInt32 hs_b2f_math_get_wing_membrane(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right, HsPtr leftReflex, HsPtr rightReflex);
B2F_EXPORT HsInt32 b2f_math_get_wing_membrane(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right, HsPtr leftReflex, HsPtr rightReflex) {
    return hs_b2f_math_get_wing_membrane(context, capacity, left, right, leftReflex, rightReflex);
}
extern HsInt32 hs_b2f_math_get_wake_loops(HsPtr context, HsWord32 capacity, HsPtr loops);
B2F_EXPORT HsInt32 b2f_math_get_wake_loops(HsPtr context, HsWord32 capacity, HsPtr loops) {
    return hs_b2f_math_get_wake_loops(context, capacity, loops);
}
extern HsInt32 hs_b2f_math_get_wake_field(HsPtr context, HsWord32 nx, HsWord32 ny, HsWord32 nz, HsPtr origin, HsPtr spacing, HsPtr field);
B2F_EXPORT HsInt32 b2f_math_get_wake_field(HsPtr context, HsWord32 nx, HsWord32 ny, HsWord32 nz, HsPtr origin, HsPtr spacing, HsPtr field) {
    return hs_b2f_math_get_wake_field(context, nx, ny, nz, origin, spacing, field);
}
B2F_EXPORT HsWord32 b2f_math_abi_version(void) {
    /* Version probing must be safe before the RTS starts, so this is a plain
     * constant instead of a call into the (uninitialised) Haskell RTS.
      * KEEP IN SYNC with B2F_MATH_ABI_VERSION in Native/include/born2flap_math.h
      * and b2f_math_abi_version in MathCore/src/Born2Flap/Math/FFI.hs. */
      return 33;
  }

B2F_EXPORT HsInt32 b2f_math_runtime_init(void) {
    while (atomic_flag_test_and_set_explicit(&b2f_init_lock, memory_order_acquire)) {}
    if (!b2f_rts_started) {
#if defined(B2F_IOS_RTS)
        /* The ghc-ios RTS is built single-threaded and hs_init() runs with
         * RtsOptsSafeOnly. Under that mode -M/-A are OPTION_UNSAFE and -N
         * requires a -threaded build, so procRtsOpts() calls stg_exit() ->
         * exit() for ANY of +RTS -N1 -M512m -A16m -RTS, and exit() then crashes
         * Unreal via re-entrant C++ destructors during BeginPlay.
         *
         * Do NOT pass RTS flags here. The 1 TiB default reservation is already
         * capped to 512 MiB by the osReserveHeapMemory override above, and the
         * non-threaded RTS defaults to a single capability. A clean argv makes
         * hs_init() use those safe defaults. */
        int argc = 1;
        char programName[] = "born2flap_math";
        char *args[] = { programName, 0 };
        char **argv = args;
        hs_init(&argc, &argv);
#elif defined(__wasm32__) || defined(__wasi__)
        /* wasm32-wasi reactor (-no-hs-main): plain hs_init() forces
         * RtsOptsSafeOnly, so procRtsOpts() rejects -A/-M/-K (OPTION_UNSAFE)
         * with "Most RTS options are disabled. Use hs_init_with_rtsopts() to
         * enable them." and calls stg_exit() -> exit() -> a silent WASI
         * proc_exit at level load. hs_init_with_rtsopts() opts into RtsOptsAll
         * so the same nursery/heap tuning as the desktop DLL path (GHCRTS=-A32m)
         * is honored. The wake/vortex Biot-Savart solver allocates ~3 GB/s of
         * short-lived data; the default 1 MB nursery turns that into ~11%
         * minor-GC overhead and, on the wasm target's smaller default heap,
         * heap exhaustion. */
        int argc = 6;
        char programName[] = "born2flap_math";
        char *args[] = { programName, "+RTS", "-A32m", "-M1g", "-RTS", 0 };
        char **argv = args;
        hs_init_with_rtsopts(&argc, &argv);
#else
        /* Desktop DLL (Windows/macOS/Linux): hs_init_with_rtsopts() (RtsOptsAll)
         * so the -A32m nursery tuning is honored. Do NOT pass -M here: the
         * 1 GiB cap is a wasm-target accommodation, not a desktop limit. */
        int argc = 4;
        char programName[] = "born2flap_math";
        char *args[] = { programName, "+RTS", "-A32m", "-RTS", 0 };
        char **argv = args;
        hs_init_with_rtsopts(&argc, &argv);
#endif
        b2f_rts_started = 1;
        /* Force the built-in wing-model CAFs (planform + elasticity + inertia)
         * to WHNF right here, on a freshly initialised RTS. In the standalone
         * Windows build the first lazy model-CAF force inside a foreign call
         * corrupts a closure pointer and fastfails (0xc0000409); pre-forcing
         * keeps that lazy evaluation out of the host's hot path. */
        hs_b2f_math_prime_models();
    }
    atomic_flag_clear_explicit(&b2f_init_lock, memory_order_release);
    return 1;
}

B2F_EXPORT void b2f_math_runtime_shutdown(void) {
    /* Process-lifetime RTS: destroy contexts individually. GHC cannot safely
       restart after hs_exit. Hosts MUST keep this library loaded until exit. */
}

B2F_EXPORT HsPtr b2f_math_create_default_vehicle(void) {
    return hs_b2f_math_create_default_vehicle();
}

B2F_EXPORT void b2f_math_destroy_vehicle(HsPtr context) {
    hs_b2f_math_destroy_vehicle(context);
}

B2F_EXPORT HsInt32 b2f_math_step_vehicle(HsPtr context, HsPtr input, HsPtr output) {
    return hs_b2f_math_step_vehicle(context, input, output);
}

B2F_EXPORT HsPtr b2f_math_create_firmware_vehicle(HsPtr config) {
    return hs_b2f_math_create_firmware_vehicle(config);
}

B2F_EXPORT void b2f_math_destroy_firmware_vehicle(HsPtr context) {
    hs_b2f_math_destroy_firmware_vehicle(context);
}

B2F_EXPORT HsInt32 b2f_math_step_firmware_vehicle(HsPtr context, HsPtr pilot, HsPtr body, HsPtr output) {
    return hs_b2f_math_step_firmware_vehicle(context, pilot, body, output);
}

B2F_EXPORT HsInt32 b2f_math_set_stabilization(HsPtr context, HsWord32 enabled) {
    return hs_b2f_math_set_stabilization(context, enabled);
}

B2F_EXPORT HsInt32 b2f_math_set_wind_phase_noise(HsPtr context, HsDouble noise) {
    return hs_b2f_math_set_wind_phase_noise(context, noise);
}

B2F_EXPORT HsInt32 b2f_math_reconfigure_firmware_vehicle(HsPtr context, HsPtr tuning) {
    return hs_b2f_math_reconfigure_firmware_vehicle(context, tuning);
}
extern HsInt32 hs_b2f_math_set_wing_model(HsPtr context, HsWord32 model_id);
extern HsInt32 hs_b2f_math_get_roll_balance(HsPtr context, HsPtr output);
B2F_EXPORT HsInt32 b2f_math_get_roll_balance(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_roll_balance(context, output);
}
B2F_EXPORT HsInt32 b2f_math_set_wing_model(HsPtr context, HsWord32 model_id) {
    return hs_b2f_math_set_wing_model(context, model_id);
}
extern HsDouble hs_b2f_math_get_model_mass_kg(HsWord32 model_id);
B2F_EXPORT HsDouble b2f_math_get_model_mass_kg(HsWord32 model_id) {
    return hs_b2f_math_get_model_mass_kg(model_id);
}
extern HsInt32 hs_b2f_math_load_model(HsPtr manifest_json);
B2F_EXPORT HsInt32 b2f_math_load_model(const char* manifest_json) {
    return hs_b2f_math_load_model((HsPtr)manifest_json);
}
extern HsInt32 hs_b2f_math_set_wing_model_by_name(HsPtr context, HsPtr name);
B2F_EXPORT HsInt32 b2f_math_set_wing_model_by_name(HsPtr context, const char* name) {
    return hs_b2f_math_set_wing_model_by_name(context, (HsPtr)name);
}
extern HsWord32 hs_b2f_math_get_model_count(void);
B2F_EXPORT HsWord32 b2f_math_get_model_count(void) {
    return hs_b2f_math_get_model_count();
}
extern HsInt32 hs_b2f_math_get_model_name(HsWord32 index, HsPtr buffer, HsWord32 buffer_size);
B2F_EXPORT HsInt32 b2f_math_get_model_name(HsWord32 index, char* buffer, HsWord32 buffer_size) {
    return hs_b2f_math_get_model_name(index, (HsPtr)buffer, buffer_size);
}
extern HsInt32 hs_b2f_math_get_mass_properties(HsPtr context, HsDouble cg_x, HsPtr output);
B2F_EXPORT HsInt32 b2f_math_get_mass_properties(HsPtr context, HsDouble cg_x, HsPtr output) {
    return hs_b2f_math_get_mass_properties(context, cg_x, output);
}

extern HsInt32 hs_b2f_math_transport_airfields(HsPtr context, HsPtr rotation);
extern HsInt32 hs_b2f_math_get_wing_loads(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right);
B2F_EXPORT HsInt32 b2f_math_get_wing_loads(HsPtr context, HsWord32 capacity, HsPtr left, HsPtr right) {
    return hs_b2f_math_get_wing_loads(context, capacity, left, right);
}
extern HsInt32 hs_b2f_math_get_tail_incidence(HsPtr context, HsPtr output);
extern HsInt32 hs_b2f_math_get_tail_fields(HsPtr context, HsWord32 capacity, HsPtr output);
extern HsInt32 hs_b2f_math_get_body_fields(HsPtr context, HsWord32 capacity, HsPtr output);
extern HsInt32 hs_b2f_math_get_external_force(HsPtr context, HsPtr output);
extern HsInt32 hs_b2f_math_set_mass_frame(HsPtr context, HsDouble cg_x, HsDouble iy, HsDouble iz);
extern HsInt32 hs_b2f_math_set_wing_camber_bias(HsPtr context, HsDouble left, HsDouble right);
extern HsInt32 hs_b2f_math_set_solver_quality(HsPtr context, HsDouble tolerance, HsInt32 max_iterations);
extern HsInt32 hs_b2f_math_set_wake_resolution(HsPtr context, HsDouble shed_hz, HsDouble lifespan);
extern HsInt32 hs_b2f_math_set_strip_resolution(HsPtr context, HsInt32 n);
extern HsInt32 hs_b2f_math_set_aero_detail(HsPtr context, HsInt32 detail);
extern HsInt32 hs_b2f_math_set_wake_model(HsPtr context, HsInt32 model);
extern HsInt32 hs_b2f_math_get_strip_count(HsPtr context);
B2F_EXPORT HsInt32 b2f_math_set_wing_camber_bias(HsPtr context, HsDouble left, HsDouble right) {
    return hs_b2f_math_set_wing_camber_bias(context, left, right);
}
B2F_EXPORT HsInt32 b2f_math_set_mass_frame(HsPtr context, HsDouble cg_x, HsDouble iy, HsDouble iz) {
    return hs_b2f_math_set_mass_frame(context, cg_x, iy, iz);
}
B2F_EXPORT HsInt32 b2f_math_set_solver_quality(HsPtr context, HsDouble tolerance, HsInt32 max_iterations) {
    return hs_b2f_math_set_solver_quality(context, tolerance, max_iterations);
}
B2F_EXPORT HsInt32 b2f_math_set_wake_resolution(HsPtr context, HsDouble shed_hz, HsDouble lifespan) {
    return hs_b2f_math_set_wake_resolution(context, shed_hz, lifespan);
}
B2F_EXPORT HsInt32 b2f_math_set_strip_resolution(HsPtr context, HsInt32 n) {
    return hs_b2f_math_set_strip_resolution(context, n);
}
B2F_EXPORT HsInt32 b2f_math_set_aero_detail(HsPtr context, HsInt32 detail) {
    return hs_b2f_math_set_aero_detail(context, detail);
}
B2F_EXPORT HsInt32 b2f_math_set_wake_model(HsPtr context, HsInt32 model) {
    return hs_b2f_math_set_wake_model(context, model);
}
B2F_EXPORT HsInt32 b2f_math_get_strip_count(HsPtr context) {
    return hs_b2f_math_get_strip_count(context);
}
B2F_EXPORT HsInt32 b2f_math_get_external_force(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_external_force(context, output);
}
B2F_EXPORT HsInt32 b2f_math_get_tail_fields(HsPtr context, HsWord32 capacity, HsPtr output) {
    return hs_b2f_math_get_tail_fields(context, capacity, output);
}
B2F_EXPORT HsInt32 b2f_math_get_body_fields(HsPtr context, HsWord32 capacity, HsPtr output) {
    return hs_b2f_math_get_body_fields(context, capacity, output);
}
B2F_EXPORT HsInt32 b2f_math_get_tail_incidence(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_tail_incidence(context, output);
}

/* Propulsion axis + gearbox elevon telemetry (ABI v23/v24). The FFI layer
 * (Born2Flap.Math.FFI) exports the hs_-prefixed symbols; these wrappers are the
 * C names the Unreal bridge loads. Missing wrappers here leave the hooks null
 * and silently keep a gearbox bird on the servo drive. */
extern HsInt32 hs_b2f_math_set_propulsion(HsPtr context, HsWord32 propulsion_type, HsPtr motor, HsDouble amp_deg, HsDouble dihedral_deg, HsDouble elevon_v_deg);
B2F_EXPORT HsInt32 b2f_math_set_propulsion(HsPtr context, HsWord32 propulsion_type, HsPtr motor, HsDouble amp_deg, HsDouble dihedral_deg, HsDouble elevon_v_deg) {
    return hs_b2f_math_set_propulsion(context, propulsion_type, motor, amp_deg, dihedral_deg, elevon_v_deg);
}

extern HsInt32 hs_b2f_math_get_gearbox_elevons(HsPtr context, HsPtr output);
B2F_EXPORT HsInt32 b2f_math_get_gearbox_elevons(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_gearbox_elevons(context, output);
}

extern HsInt32 hs_b2f_math_set_vtail_mix(HsPtr context, HsDouble aileron_mix, HsDouble elevator_mix, HsDouble rudder_mix);
B2F_EXPORT HsInt32 b2f_math_set_vtail_mix(HsPtr context, HsDouble aileron_mix, HsDouble elevator_mix, HsDouble rudder_mix) {
    return hs_b2f_math_set_vtail_mix(context, aileron_mix, elevator_mix, rudder_mix);
}

extern HsInt32 hs_b2f_math_set_articulation(HsPtr context, HsWord32 enabled, HsDouble spring_k, HsDouble max_fold_deg, HsDouble engage_deg);
B2F_EXPORT HsInt32 b2f_math_set_articulation(HsPtr context, HsWord32 enabled, HsDouble spring_k, HsDouble max_fold_deg, HsDouble engage_deg) {
    return hs_b2f_math_set_articulation(context, enabled, spring_k, max_fold_deg, engage_deg);
}

extern HsInt32 hs_b2f_math_get_articulation(HsPtr context, HsPtr output);
B2F_EXPORT HsInt32 b2f_math_get_articulation(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_articulation(context, output);
}

extern HsInt32 hs_b2f_math_get_model_solvers(HsWord32 model_id, HsPtr buffer, HsWord32 buffer_size);
B2F_EXPORT HsInt32 b2f_math_get_model_solvers(HsWord32 model_id, char* buffer, HsWord32 buffer_size) {
    return hs_b2f_math_get_model_solvers(model_id, (HsPtr)buffer, buffer_size);
}

extern HsInt32 hs_b2f_math_get_tail_bend(HsPtr context, HsPtr output);
extern HsInt32 hs_b2f_math_get_tail_bend_shape(HsPtr context, HsPtr stations, HsPtr shape);
B2F_EXPORT HsInt32 b2f_math_get_tail_bend(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_tail_bend(context, output);
}
B2F_EXPORT HsInt32 b2f_math_get_tail_bend_shape(HsPtr context, HsPtr stations, HsPtr shape) {
    return hs_b2f_math_get_tail_bend_shape(context, stations, shape);
}
extern HsInt32 hs_b2f_math_get_hang_state(HsPtr context, HsPtr output);
B2F_EXPORT HsInt32 b2f_math_get_hang_state(HsPtr context, HsPtr output) {
    return hs_b2f_math_get_hang_state(context, output);
}
B2F_EXPORT HsInt32 b2f_math_transport_airfields(HsPtr context, HsPtr rotation) {
    return hs_b2f_math_transport_airfields(context, rotation);
}