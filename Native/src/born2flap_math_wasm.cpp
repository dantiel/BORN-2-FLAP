// Born2FlapMathWasmBackend - static b2f_math_* backend over wasmtime.
#include "born2flap_math.h"
#if defined(__wasm__) || defined(B2F_WASM_BACKEND_ENABLED)
#include "wasmtime.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstddef>
#if defined(__ANDROID__)
#include <android/log.h>
#endif
static const uint8_t* const kBorn2FlapMathWasm = born2flap_math_wasm;
static const uint32_t kBorn2FlapMathWasmLen = born2flap_math_wasm_len;
namespace {
wasm_engine_t* GEngine = nullptr;
wasmtime_store_t* GStore = nullptr;
wasmtime_module_t* GModule = nullptr;
wasmtime_linker_t* GLinker = nullptr;
wasmtime_context_t* GContext = nullptr;
wasmtime_memory_t GMemory{};
wasmtime_func_t FnMalloc{}; wasmtime_func_t FnFree{};
wasmtime_func_t FnRuntimeInit{}; wasmtime_func_t FnRuntimeShutdown{};
wasmtime_func_t FnAbiVersion{}; wasmtime_func_t FnCreateDefaultVehicle{};
wasmtime_func_t FnDestroyVehicle{}; wasmtime_func_t FnStepVehicle{};
wasmtime_func_t FnCreateFirmwareVehicle{}; wasmtime_func_t FnDestroyFirmwareVehicle{};
wasmtime_func_t FnStepFirmwareVehicle{}; wasmtime_func_t FnSetStabilization{};
wasmtime_func_t FnSetWindPhaseNoise{}; wasmtime_func_t FnReconfigureFirmwareVehicle{};
wasmtime_func_t FnSetWingModel{}; wasmtime_func_t FnGetModelMassKg{};
wasmtime_func_t FnGetWingShape{}; wasmtime_func_t FnGetWingForces{};
wasmtime_func_t FnGetWingMembrane{};
wasmtime_func_t FnGetWingFields{}; wasmtime_func_t FnGetBackWingFields{}; wasmtime_func_t FnGetWingLoads{};
wasmtime_func_t FnSetStripWind{}; wasmtime_func_t FnTransportAirfields{};
wasmtime_func_t FnGetTailIncidence{}; wasmtime_func_t FnGetTailFields{};
wasmtime_func_t FnGetExternalForce{}; wasmtime_func_t FnSetMassFrame{};
wasmtime_func_t FnSetWingCamberBias{}; wasmtime_func_t FnSetSolverQuality{};
wasmtime_func_t FnSetWakeResolution{};
wasmtime_func_t FnSetStripResolution{}; wasmtime_func_t FnSetAeroDetail{};
wasmtime_func_t FnSetWakeModel{};
wasmtime_func_t FnGetStripCount{};
wasmtime_func_t FnGetMassProperties{}; wasmtime_func_t FnGetWakeLoops{};
wasmtime_func_t FnGetWakeField{}; wasmtime_func_t FnGetBodyFields{};
wasmtime_func_t FnGetTailBend{}; wasmtime_func_t FnGetTailBendShape{};
wasmtime_func_t FnSetPropulsion{}; wasmtime_func_t FnGetModelSolvers{};
wasmtime_func_t FnGetGearboxElevons{}; wasmtime_func_t FnSetArticulation{};
wasmtime_func_t FnGetArticulation{}; wasmtime_func_t FnSetVtailMix{};
inline bool IsValid(const wasmtime_func_t& fn) { return fn.store_id != 0; }
void Resolve(const char* name, wasmtime_func_t* out) {
    wasmtime_extern_t ext{};
    if (wasmtime_linker_get(GLinker, GContext, "", 0, name, std::strlen(name), &ext) &&
        ext.kind == WASMTIME_EXTERN_FUNC) *out = ext.of.func;
}
using WasmPtr = uint32_t;
uint8_t* WasmMemory(size_t* outSize) {
    if (!GMemory.store_id) { if (outSize) *outSize = 0; return nullptr; }
    if (outSize) *outSize = wasmtime_memory_data_size(GContext, &GMemory);
    return wasmtime_memory_data(GContext, &GMemory);
}
static wasmtime_val_t VI32(int32_t v) { wasmtime_val_t r{}; r.kind = WASMTIME_I32; r.of.i32 = v; return r; }
static wasmtime_val_t VF64(double v) { wasmtime_val_t r{}; r.kind = WASMTIME_F64; r.of.f64 = v; return r; }
static void B2FLog(const char* msg) {
    if (!msg) return;
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_ERROR, "B2FMathWasm", "%s", msg);
#else
    std::fprintf(stderr, "[B2FMathWasm] %s\n", msg);
#endif
}
static void B2FLogVec(const wasm_byte_vec_t* v, const char* prefix) {
    if (!v || !v->data) return;
    char buf[1024];
    size_t len = v->size < sizeof(buf) - 1 ? v->size : sizeof(buf) - 1;
    std::memcpy(buf, v->data, len);
    buf[len] = 0;
    char full[1150];
    std::snprintf(full, sizeof(full), "%s%s", prefix, buf);
    B2FLog(full);
}
static void B2FLogErr(const wasmtime_error_t* err) {
    wasm_name_t m{};
    wasmtime_error_message(err, &m);
    B2FLogVec(&m, "wasmtime error: ");
    wasm_byte_vec_delete(&m);
}
static void B2FLogTrap(const wasm_trap_t* trap) {
    wasm_message_t m{};
    wasm_trap_message(trap, &m);
    B2FLogVec(&m, "wasm trap: ");
    wasm_byte_vec_delete(&m);
}
static std::ptrdiff_t B2FWasiStderr(void*, const unsigned char* data, size_t len) {
    if (!data || !len) return 0;
    char buf[1024];
    size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
    std::memcpy(buf, data, n);
    buf[n] = 0;
    B2FLog(buf);
    return static_cast<std::ptrdiff_t>(len);
}
static int32_t CallI32(const wasmtime_func_t& fn, const wasmtime_val_t* a, size_t n) {
    wasmtime_val_t r{}; r.kind = WASMTIME_I32; wasm_trap_t* trap = nullptr;
    wasmtime_error_t* err = wasmtime_func_call(GContext, &fn, a, n, &r, 1, &trap);
    if (err) { B2FLogErr(err); wasmtime_error_delete(err); return 0; }
    if (trap) { B2FLogTrap(trap); wasm_trap_delete(trap); return 0; }
    return r.of.i32;
}
static double CallF64(const wasmtime_func_t& fn, const wasmtime_val_t* a, size_t n) {
    wasmtime_val_t r{}; r.kind = WASMTIME_F64; wasm_trap_t* trap = nullptr;
    wasmtime_error_t* err = wasmtime_func_call(GContext, &fn, a, n, &r, 1, &trap);
    if (err) { B2FLogErr(err); wasmtime_error_delete(err); return 0.0; }
    if (trap) { B2FLogTrap(trap); wasm_trap_delete(trap); return 0.0; }
    return r.of.f64;
}
static WasmPtr CallPtr(const wasmtime_func_t& fn, const wasmtime_val_t* a, size_t n) {
    return static_cast<WasmPtr>(static_cast<uint32_t>(CallI32(fn, a, n)));
}
static void CallVoid(const wasmtime_func_t& fn, const wasmtime_val_t* a, size_t n) {
    wasm_trap_t* trap = nullptr;
    wasmtime_error_t* err = wasmtime_func_call(GContext, &fn, a, n, nullptr, 0, &trap);
    if (err) { B2FLogErr(err); wasmtime_error_delete(err); }
    if (trap) { B2FLogTrap(trap); wasm_trap_delete(trap); }
}
WasmPtr AllocWasm(size_t bytes) {
    if (!IsValid(FnMalloc) || bytes == 0) return 0;
    wasmtime_val_t a[1] = { VI32(static_cast<int32_t>(bytes)) };
    return CallPtr(FnMalloc, a, 1);
}
void Free(WasmPtr p) {
    if (!IsValid(FnFree) || !p) return;
    wasmtime_val_t a[1] = { VI32(static_cast<int32_t>(p)) };
    CallVoid(FnFree, a, 1);
}
template <typename T> WasmPtr Push(const T& value) {
    WasmPtr p = AllocWasm(sizeof(T)); if (!p) return 0;
    size_t size = 0; uint8_t* mem = WasmMemory(&size);
    if (!mem || p + sizeof(T) > size) { Free(p); return 0; }
    std::memcpy(mem + p, &value, sizeof(T)); return p;
}
WasmPtr PushBytes(const void* data, size_t bytes) {
    WasmPtr p = AllocWasm(bytes); if (!p || !data || bytes == 0) return p;
    size_t size = 0; uint8_t* mem = WasmMemory(&size);
    if (!mem || p + bytes > size) return 0;
    std::memcpy(mem + p, data, bytes); return p;
}
template <typename T> void Pull(WasmPtr p, T& out) {
    size_t size = 0; uint8_t* mem = WasmMemory(&size);
    if (p && mem && p + sizeof(T) <= size) std::memcpy(&out, mem + p, sizeof(T));
}
void PullBytes(WasmPtr p, void* out, size_t bytes) {
    size_t size = 0; uint8_t* mem = WasmMemory(&size);
    if (p && mem && out && p + bytes <= size) std::memcpy(out, mem + p, bytes);
}
bool LoadWasm() {
    if (GEngine || kBorn2FlapMathWasmLen == 0) return false;
    wasm_config_t* config = wasm_config_new(); if (!config) return false;
    // Cranelift opt-level SPEED_AND_SIZE (2) applies the most JIT optimization
    // (GVN, loop transforms, etc.) vs the SPEED (1) default. The GHC-wasm
    // wake/vortex solver is compute-bound, so this is a measurable win. Compile
    // happens once at load; the 3.7 MB module still compiles in a few seconds.
    wasmtime_config_cranelift_opt_level_set(config, WASMTIME_OPT_LEVEL_SPEED_AND_SIZE);
    GEngine = wasm_engine_new_with_config(config); if (!GEngine) return false;
    GStore = wasmtime_store_new(GEngine, nullptr, nullptr); if (!GStore) return false;
    GContext = wasmtime_store_context(GStore);
    wasmtime_error_t* err = wasmtime_module_new(GEngine, kBorn2FlapMathWasm, kBorn2FlapMathWasmLen, &GModule);
    if (err) { wasmtime_error_delete(err); return false; }
    GLinker = wasmtime_linker_new(GEngine); if (!GLinker) return false;
    err = wasmtime_linker_define_wasi(GLinker);
    if (err) { wasmtime_error_delete(err); return false; }
    // wasmtime_linker_define_wasi registers host functions whose closures
    // expect a WASI context on the store (ctx.wasi). Without one, the first
    // WASI syscall made by the GHC reactor's `_initialize` panics
    // ("wasi context must be populated") and, because the panic crosses the
    // extern "C" boundary, aborts the process. Populate it before instantiation
    // so the auto-run `_initialize` (libc ctors) succeeds on Android.
    {
        wasi_config_t* wasi = wasi_config_new();
        if (!wasi) return false;
        // Route GHC's RTS diagnostics (barf/errorBelch -> WASI stderr) to logcat
        // so heap/stack exhaustion and unhandled exceptions are visible on-device
        // instead of dying silently via WASI proc_exit.
        wasi_config_set_stderr_custom(wasi, B2FWasiStderr, nullptr, nullptr);
        // NOTE: RTS options (-A32m/-M1g) are NOT set via the GHCRTS env var
        // here — this reactor is built -no-hs-main and bridge.c's
        // b2f_math_runtime_init() calls hs_init_with_rtsopts(), which is what
        // actually enables RtsOptsAll. Registering GHCRTS here would instead be
        // rejected by the RTS ("Most RTS options are disabled. Use
        // hs_init_with_rtsopts() to enable them.") because plain hs_init() runs
        // with RtsOptsSafeOnly. The flags live in bridge.c.
        // wasmtime_context_set_wasi takes ownership of `wasi` (even on error).
        err = wasmtime_context_set_wasi(GContext, wasi);
        if (err) { wasmtime_error_delete(err); return false; }
    }
    err = wasmtime_linker_module(GLinker, GContext, "", 0, GModule);
    if (err) { wasmtime_error_delete(err); return false; }
    wasmtime_extern_t mext{};
    if (wasmtime_linker_get(GLinker, GContext, "", 0, "memory", 6, &mext) &&
        mext.kind == WASMTIME_EXTERN_MEMORY) GMemory = mext.of.memory;
    Resolve("malloc", &FnMalloc); Resolve("free", &FnFree);
    Resolve("b2f_math_runtime_init", &FnRuntimeInit);
    Resolve("b2f_math_runtime_shutdown", &FnRuntimeShutdown);
    Resolve("b2f_math_abi_version", &FnAbiVersion);
    Resolve("b2f_math_create_default_vehicle", &FnCreateDefaultVehicle);
    Resolve("b2f_math_destroy_vehicle", &FnDestroyVehicle);
    Resolve("b2f_math_step_vehicle", &FnStepVehicle);
    Resolve("b2f_math_create_firmware_vehicle", &FnCreateFirmwareVehicle);
    Resolve("b2f_math_destroy_firmware_vehicle", &FnDestroyFirmwareVehicle);
    Resolve("b2f_math_step_firmware_vehicle", &FnStepFirmwareVehicle);
    Resolve("b2f_math_set_stabilization", &FnSetStabilization);
    Resolve("b2f_math_set_wind_phase_noise", &FnSetWindPhaseNoise);
    Resolve("b2f_math_reconfigure_firmware_vehicle", &FnReconfigureFirmwareVehicle);
    Resolve("b2f_math_set_wing_model", &FnSetWingModel);
    Resolve("b2f_math_get_model_mass_kg", &FnGetModelMassKg);
    Resolve("b2f_math_get_wing_shape", &FnGetWingShape);
    Resolve("b2f_math_get_wing_forces", &FnGetWingForces);
    Resolve("b2f_math_get_wing_fields", &FnGetWingFields);
    Resolve("b2f_math_get_back_wing_fields", &FnGetBackWingFields);
    Resolve("b2f_math_get_wing_loads", &FnGetWingLoads);
    Resolve("b2f_math_set_strip_wind", &FnSetStripWind);
    Resolve("b2f_math_transport_airfields", &FnTransportAirfields);
    Resolve("b2f_math_get_tail_incidence", &FnGetTailIncidence);
    Resolve("b2f_math_get_tail_fields", &FnGetTailFields);
    Resolve("b2f_math_get_external_force", &FnGetExternalForce);
    Resolve("b2f_math_set_mass_frame", &FnSetMassFrame);
    Resolve("b2f_math_set_wing_camber_bias", &FnSetWingCamberBias);
    Resolve("b2f_math_set_solver_quality", &FnSetSolverQuality);
    Resolve("b2f_math_set_wake_resolution", &FnSetWakeResolution);
    Resolve("b2f_math_set_strip_resolution", &FnSetStripResolution);
    Resolve("b2f_math_set_aero_detail", &FnSetAeroDetail);
    Resolve("b2f_math_set_wake_model", &FnSetWakeModel);
    Resolve("b2f_math_get_strip_count", &FnGetStripCount);
    Resolve("b2f_math_get_mass_properties", &FnGetMassProperties);
    Resolve("b2f_math_get_wake_loops", &FnGetWakeLoops);
    Resolve("b2f_math_get_wake_field", &FnGetWakeField);
    Resolve("b2f_math_get_body_fields", &FnGetBodyFields);
    Resolve("b2f_math_get_wing_membrane", &FnGetWingMembrane);
    Resolve("b2f_math_get_tail_bend", &FnGetTailBend);
    Resolve("b2f_math_get_tail_bend_shape", &FnGetTailBendShape);
    Resolve("b2f_math_set_propulsion", &FnSetPropulsion);
    Resolve("b2f_math_get_model_solvers", &FnGetModelSolvers);
    Resolve("b2f_math_get_gearbox_elevons", &FnGetGearboxElevons);
    Resolve("b2f_math_set_vtail_mix", &FnSetVtailMix);
    Resolve("b2f_math_set_articulation", &FnSetArticulation);
    Resolve("b2f_math_get_articulation", &FnGetArticulation);
    bool ok = IsValid(FnMalloc) && IsValid(FnFree) && IsValid(FnRuntimeInit);
    B2FLog(ok ? "LoadWasm: success" : "LoadWasm: missing core symbols");
    return ok;
}
} // namespace
extern "C" {
static WasmPtr CtxPtr(B2F_MathContext* c) {
    return static_cast<WasmPtr>(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(c)));
}
B2F_API uint32_t b2f_math_abi_version() {
    if (!IsValid(FnAbiVersion)) return B2F_MATH_ABI_VERSION;
    return static_cast<uint32_t>(CallI32(FnAbiVersion, nullptr, 0));
}
B2F_API int32_t b2f_math_runtime_init() {
    if (!GEngine && !LoadWasm()) { B2FLog("runtime_init: LoadWasm failed"); return 0; }
    if (!IsValid(FnRuntimeInit)) { B2FLog("runtime_init: FnRuntimeInit unresolved"); return 1; }
    B2FLog("runtime_init: calling wasm hs_init...");
    int32_t r = CallI32(FnRuntimeInit, nullptr, 0);
    char dbg[64]; std::snprintf(dbg, sizeof(dbg), "runtime_init: returned %d", (int)r);
    B2FLog(dbg);
    return r;
}
B2F_API void b2f_math_runtime_shutdown() {
    if (IsValid(FnRuntimeShutdown)) CallVoid(FnRuntimeShutdown, nullptr, 0);
}
B2F_API B2F_MathContext* b2f_math_create_default_vehicle() {
    if (!GEngine && !LoadWasm()) return nullptr;
    if (!IsValid(FnCreateDefaultVehicle)) return nullptr;
    WasmPtr ctx = CallPtr(FnCreateDefaultVehicle, nullptr, 0);
    return reinterpret_cast<B2F_MathContext*>(static_cast<uintptr_t>(ctx));
}
B2F_API void b2f_math_destroy_vehicle(B2F_MathContext* context) {
    if (IsValid(FnDestroyVehicle) && context) {
        wasmtime_val_t a[1] = { VI32(static_cast<int32_t>(CtxPtr(context))) };
        CallVoid(FnDestroyVehicle, a, 1);
    }
}
B2F_API int32_t b2f_math_step_vehicle(B2F_MathContext* context,
    const B2F_VehicleInput* input, B2F_VehicleOutput* output) {
    if (!context || !IsValid(FnStepVehicle) || !input || !output) return 0;
    WasmPtr in = Push(*input); B2F_VehicleOutput out{}; WasmPtr o = Push(out);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)in), VI32((int32_t)o) };
    int32_t r = CallI32(FnStepVehicle, a, 3);
    Pull(o, *output); Free(in); Free(o); return r;
}
B2F_API B2F_MathContext* b2f_math_create_firmware_vehicle(const B2F_FirmwareConfig* config) {
    if (!GEngine && !LoadWasm()) { B2FLog("create_fv: LoadWasm failed"); return nullptr; }
    if (!IsValid(FnCreateFirmwareVehicle)) return nullptr;
    B2FLog("create_fv: calling wasm...");
    WasmPtr cfg = config ? Push(*config) : 0;
    if (config && !cfg) return nullptr;
    wasmtime_val_t a[1] = { VI32((int32_t)cfg) };
    WasmPtr ctx = CallPtr(FnCreateFirmwareVehicle, a, 1);
    Free(cfg);
    char dbg[64]; std::snprintf(dbg, sizeof(dbg), "create_fv: returned ctx=%u", (unsigned)ctx);
    B2FLog(dbg);
    return reinterpret_cast<B2F_MathContext*>(static_cast<uintptr_t>(ctx));
}
B2F_API void b2f_math_destroy_firmware_vehicle(B2F_MathContext* context) {
    if (IsValid(FnDestroyFirmwareVehicle) && context) {
        wasmtime_val_t a[1] = { VI32((int32_t)CtxPtr(context)) };
        CallVoid(FnDestroyFirmwareVehicle, a, 1);
    }
}
B2F_API int32_t b2f_math_step_firmware_vehicle(B2F_MathContext* context,
    const B2F_PilotInput* pilot, const B2F_BodyState* body, B2F_FirmwareOutput* output) {
    if (!context || !IsValid(FnStepFirmwareVehicle) || !pilot || !body || !output) return 0;
    struct StepBuffers {
        B2F_PilotInput pilot;
        B2F_BodyState body;
        B2F_FirmwareOutput output;
    };
    const WasmPtr base = Push(StepBuffers{*pilot, *body, {}});
    if (!base) return 0;
    const WasmPtr out = base + offsetof(StepBuffers, output);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32(base),
        VI32(base + offsetof(StepBuffers, body)), VI32(out) };
    int32_t r = CallI32(FnStepFirmwareVehicle, a, 4);
    Pull(out, *output);
    Free(base);
    return r;
}
B2F_API int32_t b2f_math_set_stabilization(B2F_MathContext* context, uint32_t enabled) {
    if (!context || !IsValid(FnSetStabilization)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)enabled) };
    return CallI32(FnSetStabilization, a, 2);
}
B2F_API int32_t b2f_math_set_wind_phase_noise(B2F_MathContext* context, double noiseRadS) {
    if (!context || !IsValid(FnSetWindPhaseNoise)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VF64(noiseRadS) };
    return CallI32(FnSetWindPhaseNoise, a, 2);
}
B2F_API int32_t b2f_math_reconfigure_firmware_vehicle(B2F_MathContext* context, const B2F_TuningConfig* tuning) {
    if (!context || !IsValid(FnReconfigureFirmwareVehicle) || !tuning) return 0;
    WasmPtr t = Push(*tuning);
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)t) };
    int32_t r = CallI32(FnReconfigureFirmwareVehicle, a, 2);
    Free(t); return r;
}
B2F_API int32_t b2f_math_set_wing_model(B2F_MathContext* context, uint32_t model_id) {
    if (!context || !IsValid(FnSetWingModel)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)model_id) };
    return CallI32(FnSetWingModel, a, 2);
}
B2F_API double b2f_math_get_model_mass_kg(uint32_t model_id) {
    if (!IsValid(FnGetModelMassKg)) return 0.0;
    wasmtime_val_t a[1] = { VI32((int32_t)model_id) };
    return CallF64(FnGetModelMassKg, a, 1);
}
B2F_API int32_t b2f_math_get_wing_shape(B2F_MathContext* context, uint32_t capacity,
    B2F_WingSection* left, B2F_WingSection* right) {
    if (!context || !IsValid(FnGetWingShape) || !left || !right) return 0;
    if (capacity > B2F_WING_STATIONS) capacity = B2F_WING_STATIONS;
    size_t bytes = (size_t)capacity * sizeof(B2F_WingSection);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t n = CallI32(FnGetWingShape, a, 4);
    if (n > 0) { size_t nb = (size_t)n * sizeof(B2F_WingSection); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r); return n;
}
B2F_API int32_t b2f_math_get_wing_forces(B2F_MathContext* context, uint32_t capacity,
    double* left, double* right) {
    if (!context || !IsValid(FnGetWingForces) || !left || !right) return 0;
    if (capacity > B2F_WING_STATIONS) capacity = B2F_WING_STATIONS;
    size_t bytes = (size_t)capacity * sizeof(double);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t n = CallI32(FnGetWingForces, a, 4);
    if (n > 0) { size_t nb = (size_t)n * sizeof(double); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r); return n;
}
B2F_API int32_t b2f_math_get_wing_membrane(B2F_MathContext* context, uint32_t capacity,
    double* left, double* right, const double* left_reflex_m, const double* right_reflex_m) {
    if (!context || !IsValid(FnGetWingMembrane) || !left || !right) return 0;
    // capacity is the caller's output capacity in DOUBLES (n*B2F_MEMBRANE_CHORD),
    // not a station count. Clamp to the max grid for the fixed station count.
    const uint32_t maxGrid = B2F_MEMBRANE_CHORD * B2F_WING_STATIONS;
    if (capacity > maxGrid) capacity = maxGrid;
    size_t bytes = (size_t)capacity * sizeof(double);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    // Reflex inputs are B2F_WING_STATIONS doubles per wing (nullable -> wasm 0).
    WasmPtr lr = left_reflex_m ? PushBytes(left_reflex_m, B2F_WING_STATIONS * sizeof(double)) : 0;
    WasmPtr rr = right_reflex_m ? PushBytes(right_reflex_m, B2F_WING_STATIONS * sizeof(double)) : 0;
    wasmtime_val_t a[6] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity),
                            VI32((int32_t)l), VI32((int32_t)r), VI32((int32_t)lr), VI32((int32_t)rr) };
    int32_t n = CallI32(FnGetWingMembrane, a, 6);
    if (n > 0) { size_t nb = (size_t)n * B2F_MEMBRANE_CHORD * sizeof(double); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r);
    if (lr) Free(lr);
    if (rr) Free(rr);
    return n;
}
B2F_API int32_t b2f_math_get_wing_fields(B2F_MathContext* context, uint32_t capacity,
    B2F_WingField* left, B2F_WingField* right) {
    if (!context || !IsValid(FnGetWingFields) || !left || !right) return 0;
    if (capacity > B2F_WING_STATIONS) capacity = B2F_WING_STATIONS;
    size_t bytes = (size_t)capacity * sizeof(B2F_WingField);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t n = CallI32(FnGetWingFields, a, 4);
    if (n > 0) { size_t nb = (size_t)n * sizeof(B2F_WingField); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r); return n;
}
B2F_API int32_t b2f_math_get_back_wing_fields(B2F_MathContext* context, uint32_t capacity,
    B2F_WingField* left, B2F_WingField* right) {
    if (!context || !IsValid(FnGetBackWingFields) || !left || !right) return 0;
    if (capacity > B2F_WING_STATIONS) capacity = B2F_WING_STATIONS;
    size_t bytes = (size_t)capacity * sizeof(B2F_WingField);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t n = CallI32(FnGetBackWingFields, a, 4);
    if (n > 0) { size_t nb = (size_t)n * sizeof(B2F_WingField); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r); return n;
}
B2F_API int32_t b2f_math_get_wing_loads(B2F_MathContext* context, uint32_t capacity,
    B2F_WingLoads* left, B2F_WingLoads* right) {
    if (!context || !IsValid(FnGetWingLoads) || !left || !right) return 0;
    if (capacity > B2F_WING_STATIONS) capacity = B2F_WING_STATIONS;
    size_t bytes = (size_t)capacity * sizeof(B2F_WingLoads);
    WasmPtr l = AllocWasm(bytes); WasmPtr r = AllocWasm(bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t n = CallI32(FnGetWingLoads, a, 4);
    if (n > 0) { size_t nb = (size_t)n * sizeof(B2F_WingLoads); PullBytes(l, left, nb); PullBytes(r, right, nb); }
    Free(l); Free(r); return n;
}
B2F_API int32_t b2f_math_set_strip_wind(B2F_MathContext* context, uint32_t count,
    const double* left_xyz, const double* right_xyz) {
    if (!context || !IsValid(FnSetStripWind) || !left_xyz || !right_xyz) return 0;
    if (count > B2F_WING_STATIONS) count = B2F_WING_STATIONS;
    size_t bytes = (size_t)count * 3 * sizeof(double);
    WasmPtr l = PushBytes(left_xyz, bytes); WasmPtr r = PushBytes(right_xyz, bytes);
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)count), VI32((int32_t)l), VI32((int32_t)r) };
    int32_t rc = CallI32(FnSetStripWind, a, 4);
    Free(l); Free(r); return rc;
}
B2F_API int32_t b2f_math_transport_airfields(B2F_MathContext* context, const double rotation[3]) {
    if (!context || !IsValid(FnTransportAirfields) || !rotation) return 0;
    WasmPtr rot = PushBytes(rotation, 3 * sizeof(double));
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)rot) };
    int32_t rc = CallI32(FnTransportAirfields, a, 2);
    Free(rot); return rc;
}
B2F_API int32_t b2f_math_get_tail_incidence(B2F_MathContext* context, double* degrees) {
    if (!context || !IsValid(FnGetTailIncidence) || !degrees) return 0;
    double d = 0.0; WasmPtr p = Push(d);
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetTailIncidence, a, 2);
    Pull(p, *degrees); Free(p); return rc;
}
B2F_API int32_t b2f_math_get_tail_fields(B2F_MathContext* context, uint32_t capacity, B2F_TailField* output) {
    if (!context || !IsValid(FnGetTailFields) || !output) return 0;
    if (capacity > B2F_TAIL_PATCHES) capacity = B2F_TAIL_PATCHES;
    size_t bytes = (size_t)capacity * sizeof(B2F_TailField);
    WasmPtr o = AllocWasm(bytes);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)o) };
    int32_t n = CallI32(FnGetTailFields, a, 3);
    if (n > 0) PullBytes(o, output, (size_t)n * sizeof(B2F_TailField));
    Free(o); return n;
}
B2F_API int32_t b2f_math_get_external_force(B2F_MathContext* context, double* force_n) {
    if (!context || !IsValid(FnGetExternalForce) || !force_n) return 0;
    double f[3] = {0.0, 0.0, 0.0}; WasmPtr p = PushBytes(f, sizeof(f));
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetExternalForce, a, 2);
    PullBytes(p, force_n, sizeof(f)); Free(p); return rc;
}
B2F_API int32_t b2f_math_set_mass_frame(B2F_MathContext* context, double cg_x_m,
    double pitch_inertia_kg_m2, double yaw_inertia_kg_m2) {
    if (!context || !IsValid(FnSetMassFrame)) return 0;
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)), VF64(cg_x_m), VF64(pitch_inertia_kg_m2), VF64(yaw_inertia_kg_m2) };
    return CallI32(FnSetMassFrame, a, 4);
}
B2F_API int32_t b2f_math_set_wing_camber_bias(B2F_MathContext* context, double lf, double rf) {
    if (!context || !IsValid(FnSetWingCamberBias)) return 0;
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VF64(lf), VF64(rf) };
    return CallI32(FnSetWingCamberBias, a, 3);
}
B2F_API int32_t b2f_math_set_solver_quality(B2F_MathContext* context, double tolerance, int32_t max_iterations) {
    if (!context || !IsValid(FnSetSolverQuality)) return 0;
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VF64(tolerance), VI32(max_iterations) };
    return CallI32(FnSetSolverQuality, a, 3);
}
B2F_API int32_t b2f_math_set_wake_resolution(B2F_MathContext* context, double shed_hz, double lifespan) {
    if (!context || !IsValid(FnSetWakeResolution)) return 0;
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VF64(shed_hz), VF64(lifespan) };
    return CallI32(FnSetWakeResolution, a, 3);
}
B2F_API int32_t b2f_math_set_strip_resolution(B2F_MathContext* context, int32_t n) {
    if (!context || !IsValid(FnSetStripResolution)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32(n) };
    return CallI32(FnSetStripResolution, a, 2);
}
B2F_API int32_t b2f_math_set_aero_detail(B2F_MathContext* context, int32_t detail) {
    if (!context || !IsValid(FnSetAeroDetail)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32(detail) };
    return CallI32(FnSetAeroDetail, a, 2);
}
B2F_API int32_t b2f_math_set_wake_model(B2F_MathContext* context, int32_t model) {
    if (!context || !IsValid(FnSetWakeModel)) return 0;
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32(model) };
    return CallI32(FnSetWakeModel, a, 2);
}
B2F_API int32_t b2f_math_get_strip_count(B2F_MathContext* context) {
    if (!context || !IsValid(FnGetStripCount)) return 0;
    wasmtime_val_t a[1] = { VI32((int32_t)CtxPtr(context)) };
    return CallI32(FnGetStripCount, a, 1);
}
B2F_API int32_t b2f_math_get_mass_properties(B2F_MathContext* context, double cg_x_m, B2F_MassProperties* output) {
    if (!context || !IsValid(FnGetMassProperties) || !output) return 0;
    B2F_MassProperties mp{}; WasmPtr p = Push(mp);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VF64(cg_x_m), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetMassProperties, a, 3);
    Pull(p, *output); Free(p); return rc;
}
B2F_API int32_t b2f_math_get_wake_loops(B2F_MathContext* context, uint32_t capacity, double* loops) {
    if (!context || !IsValid(FnGetWakeLoops) || !loops || capacity == 0) return 0;
    size_t bytes = (size_t)capacity * B2F_WAKE_LOOP_DOUBLES * sizeof(double);
    WasmPtr p = AllocWasm(bytes);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)p) };
    int32_t n = CallI32(FnGetWakeLoops, a, 3);
    if (n > 0) PullBytes(p, loops, (size_t)n * B2F_WAKE_LOOP_DOUBLES * sizeof(double));
    Free(p); return n;
}
B2F_API int32_t b2f_math_get_wake_field(B2F_MathContext* context, uint32_t nx, uint32_t ny, uint32_t nz,
    const double* origin, const double* spacing, double* field) {
    if (!context || !IsValid(FnGetWakeField) || !origin || !spacing || !field) return 0;
    const uint32_t count = nx * ny * nz; if (count == 0) return 0;
    size_t bytes = (size_t)count * 3 * sizeof(double);
    WasmPtr o = PushBytes(origin, 3 * sizeof(double));
    WasmPtr s = PushBytes(spacing, 3 * sizeof(double));
    WasmPtr f = AllocWasm(bytes);
    wasmtime_val_t a[7] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)nx), VI32((int32_t)ny), VI32((int32_t)nz),
        VI32((int32_t)o), VI32((int32_t)s), VI32((int32_t)f) };
    int32_t n = CallI32(FnGetWakeField, a, 7);
    if (n > 0) PullBytes(f, field, (size_t)n * 3 * sizeof(double));
    Free(o); Free(s); Free(f); return n;
}
B2F_API int32_t b2f_math_get_body_fields(B2F_MathContext* context, uint32_t capacity, B2F_TailField* output) {
    if (!context || !IsValid(FnGetBodyFields) || !output) return 0;
    if (capacity > B2F_BODY_PATCHES) capacity = B2F_BODY_PATCHES;
    size_t bytes = (size_t)capacity * sizeof(B2F_TailField);
    WasmPtr o = AllocWasm(bytes);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)capacity), VI32((int32_t)o) };
    int32_t n = CallI32(FnGetBodyFields, a, 3);
    if (n > 0) PullBytes(o, output, (size_t)n * sizeof(B2F_TailField));
    Free(o); return n;
}
B2F_API int32_t b2f_math_get_tail_bend(B2F_MathContext* context, double* q_v) {
    if (!context || !IsValid(FnGetTailBend) || !q_v) return 0;
    double qv[2] = {0.0, 0.0}; WasmPtr p = PushBytes(qv, sizeof(qv));
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetTailBend, a, 2);
    PullBytes(p, q_v, sizeof(qv)); Free(p); return rc;
}
B2F_API int32_t b2f_math_get_tail_bend_shape(B2F_MathContext* context, double* stations_m, double* shape) {
    if (!context || !IsValid(FnGetTailBendShape) || !stations_m || !shape) return 0;
    const size_t bytes = B2F_TAIL_BEND_STATIONS * sizeof(double);
    WasmPtr s = AllocWasm(bytes); WasmPtr sh = AllocWasm(bytes);
    wasmtime_val_t a[3] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)s), VI32((int32_t)sh) };
    int32_t rc = CallI32(FnGetTailBendShape, a, 3);
    if (rc > 0) { PullBytes(s, stations_m, bytes); PullBytes(sh, shape, bytes); }
    Free(s); Free(sh); return rc;
}
B2F_API int32_t b2f_math_set_propulsion(B2F_MathContext* context, uint32_t propulsion_type,
    const double* motor_config, double gearbox_amplitude_deg, double gearbox_dihedral_deg, double gearbox_elevon_v_deg) {
    if (!context || !IsValid(FnSetPropulsion)) return 0;
    WasmPtr mc = motor_config ? PushBytes(motor_config, 6 * sizeof(double)) : 0;
    wasmtime_val_t a[6] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)propulsion_type), VI32((int32_t)mc),
        VF64(gearbox_amplitude_deg), VF64(gearbox_dihedral_deg), VF64(gearbox_elevon_v_deg) };
    int32_t rc = CallI32(FnSetPropulsion, a, 6);
    Free(mc); return rc;
}
B2F_API int32_t b2f_math_get_model_solvers(uint32_t index, char* buffer, uint32_t buffer_size) {
    if (!IsValid(FnGetModelSolvers) || !buffer || buffer_size == 0) return 0;
    WasmPtr b = AllocWasm(buffer_size);
    wasmtime_val_t a[3] = { VI32((int32_t)index), VI32((int32_t)b), VI32((int32_t)buffer_size) };
    int32_t rc = CallI32(FnGetModelSolvers, a, 3);
    if (rc > 0) PullBytes(b, buffer, buffer_size);
    Free(b); return rc;
}
B2F_API int32_t b2f_math_get_gearbox_elevons(B2F_MathContext* context, double* out2) {
    if (!context || !IsValid(FnGetGearboxElevons) || !out2) return 0;
    double o[2] = {0.0, 0.0}; WasmPtr p = PushBytes(o, sizeof(o));
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetGearboxElevons, a, 2);
    PullBytes(p, out2, sizeof(o)); Free(p); return rc;
}
B2F_API int32_t b2f_math_set_vtail_mix(B2F_MathContext* context, double aileron_mix,
    double elevator_mix, double rudder_mix) {
    if (!context || !IsValid(FnSetVtailMix)) return 0;
    wasmtime_val_t a[4] = { VI32((int32_t)CtxPtr(context)),
        VF64(aileron_mix), VF64(elevator_mix), VF64(rudder_mix) };
    return CallI32(FnSetVtailMix, a, 4);
}
B2F_API int32_t b2f_math_set_articulation(B2F_MathContext* context, uint32_t enabled,
    double spring_k, double max_fold_deg, double engage_deg) {
    if (!context || !IsValid(FnSetArticulation)) return 0;
    wasmtime_val_t a[5] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)enabled),
        VF64(spring_k), VF64(max_fold_deg), VF64(engage_deg) };
    return CallI32(FnSetArticulation, a, 5);
}
B2F_API int32_t b2f_math_get_articulation(B2F_MathContext* context, double* out2) {
    if (!context || !IsValid(FnGetArticulation) || !out2) return 0;
    double o[2] = {0.0, 0.0}; WasmPtr p = PushBytes(o, sizeof(o));
    wasmtime_val_t a[2] = { VI32((int32_t)CtxPtr(context)), VI32((int32_t)p) };
    int32_t rc = CallI32(FnGetArticulation, a, 2);
    PullBytes(p, out2, sizeof(o)); Free(p); return rc;
}
} // extern "C"
#endif // defined(__wasm__) || B2F_WASM_BACKEND_ENABLED