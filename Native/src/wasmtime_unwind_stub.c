// Stub libgcc unwind-registration symbols for Android static linking.
//
// The NDK (r27+) no longer ships libgcc.a (it moved to libunwind +
// compiler-rt), but wasmtime's Cranelift JIT references __register_frame /
// __deregister_frame to register the FDEs of its JIT'd code with the system
// unwinder. These are only consulted when unwinding THROUGH a JIT'd frame
// during a panic; the physics core never panics (wasm traps are caught by
// wasmtime directly and surfaced as wasmtime_error_t), so a no-op stub is safe
// and keeps the static link self-contained on Android.

void __register_frame(const void* fde) { (void)fde; }
void __deregister_frame(const void* fde) { (void)fde; }
