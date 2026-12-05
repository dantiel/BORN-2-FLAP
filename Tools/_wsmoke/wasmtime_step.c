// Local wasmtime harness: reproduce the Android 2nd-step crash.
// Loads the GHC WASI reactor, runs runtime_init, create_firmware_vehicle,
// then step_firmware_vehicle TWICE with zeroed/minimal inputs.
// Build (in WSL):
//   gcc -O0 wasmtime_step.c -I<wasmtime>/crates/c-api/include -I<wasmtime>/crates/c-api/include \
//       <wasmtime>/target/release/libwasmtime.a -lpthread -ldl -lm -o wasmtime_step
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wasmtime.h"
#include "wasi.h"

static void log_vec(const wasm_byte_vec_t* v, const char* prefix) {
    if (!v || !v->data) return;
    size_t len = v->size;
    char* s = malloc(len + 1);
    memcpy(s, v->data, len); s[len] = 0;
    fprintf(stderr, "%s%s\n", prefix, s);
    free(s);
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <wasm>\n", argv[0]); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror("open"); return 2; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* bytes = malloc(sz);
    fread(bytes, 1, sz, f); fclose(f);
    fprintf(stderr, "loaded %ld bytes\n", sz);

    wasm_engine_t* engine = wasm_engine_new();
    wasmtime_store_t* store = wasmtime_store_new(engine, NULL, NULL);
    wasmtime_context_t* ctx = wasmtime_store_context(store);

    wasmtime_module_t* module = NULL;
    wasmtime_error_t* err = wasmtime_module_new(engine, bytes, sz, &module);
    if (err) { log_vec(&((wasmtime_error_t){0})[0].message, "module err"); }

    wasmtime_linker_t* linker = wasmtime_linker_new(engine);
    err = wasmtime_linker_define_wasi(linker);
    if (err) { fprintf(stderr, "define_wasi err\n"); return 2; }

    wasi_config_t* wasi = wasi_config_new();
    // Inherit stderr so GHC's barf is visible on the host terminal.
    wasi_config_inherit_stderr(wasi);
    wasi_config_inherit_stdout(wasi);
    err = wasmtime_context_set_wasi(ctx, wasi);
    if (err) { fprintf(stderr, "set_wasi err\n"); return 2; }

    err = wasmtime_linker_module(linker, ctx, "", 0, module);
    if (err) { fprintf(stderr, "linker_module err\n"); return 2; }

    wasmtime_extern_t mext;
    wasmtime_memory_t mem;
    if (wasmtime_linker_get(linker, ctx, "", 0, "memory", 6, &mext) && mext.kind == WASMTIME_EXTERN_MEMORY)
        mem = mext.of.memory;

    wasmtime_func_t fn_malloc = {0}, fn_free = {0}, fn_ri = {0}, fn_cfv = {0}, fn_sfv = {0};
    #define RESOLVE(name, out) do { wasmtime_extern_t e; if (wasmtime_linker_get(linker, ctx, "", 0, name, strlen(name), &e) && e.kind == WASMTIME_EXTERN_FUNC) out = e.of.func; } while(0)
    RESOLVE("malloc", fn_malloc);
    RESOLVE("free", fn_free);
    RESOLVE("b2f_math_runtime_init", fn_ri);
    RESOLVE("b2f_math_create_firmware_vehicle", fn_cfv);
    RESOLVE("b2f_math_step_firmware_vehicle", fn_sfv);
    #undef RESOLVE

    // runtime_init
    {
        wasmtime_val_t r; r.kind = WASMTIME_I32; wasm_trap_t* trap = NULL;
        err = wasmtime_func_call(ctx, &fn_ri, NULL, 0, &r, 1, &trap);
        fprintf(stderr, "runtime_init -> err=%p trap=%p r=%d\n", (void*)err, (void*)trap, err ? -1 : r.of.i32);
    }

    // helper: allocate + write bytes into linear memory
    uint8_t* mdata = wasmtime_memory_data(ctx, &mem);
    size_t msize = wasmtime_memory_data_size(ctx, &mem);
    #define CALL_I32(fn, args, nargs) ({ wasmtime_val_t _r; _r.kind = WASMTIME_I32; wasm_trap_t* _t = NULL; wasmtime_error_t* _e = wasmtime_func_call(ctx, &fn, args, nargs, &_r, 1, &_t); if(_e){fprintf(stderr,"err in call\n");} if(_t){wasm_message_t _m; wasm_trap_message(_t,&_m); log_vec(&_m,"TRAP");} _r.of.i32; })
    #define WRITE_DOUBLE(ptr, off, val) do { double _v = (val); memcpy(mdata + (ptr) + (off)*8, &_v, 8); } while(0)

    uint32_t cfg_ptr = CALL_I32(fn_malloc, (wasmtime_val_t[]){{.kind=WASMTIME_I32,.of.i32=48}}, 1);
    memset(mdata + cfg_ptr, 0, 48);
    fprintf(stderr, "cfg_ptr=%u (mem %zu)\n", cfg_ptr, msize);

    uint32_t ctxv = CALL_I32(fn_cfv, (wasmtime_val_t[]){{.kind=WASMTIME_I32,.of.i32=(int32_t)cfg_ptr}}, 1);
    fprintf(stderr, "create_fv -> ctx=%u\n", ctxv);

    // pilot: 6 doubles, body: 12 doubles, output: 20 doubles
    uint32_t pilot_ptr = CALL_I32(fn_malloc, (wasmtime_val_t[]){{.kind=WASMTIME_I32,.of.i32=64}}, 1);
    uint32_t body_ptr  = CALL_I32(fn_malloc, (wasmtime_val_t[]){{.kind=WASMTIME_I32,.of.i32=128}}, 1);
    uint32_t out_ptr   = CALL_I32(fn_malloc, (wasmtime_val_t[]){{.kind=WASMTIME_I32,.of.i32=160}}, 1);
    memset(mdata + pilot_ptr, 0, 64);
    memset(mdata + body_ptr, 0, 128);
    memset(mdata + out_ptr, 0, 160);
    // body: delta_time_s = 0.016 (offset 0), roll_inertia_kg_m2 = 0.008 (offset 8)
    WRITE_DOUBLE(body_ptr, 0, 0.016);
    WRITE_DOUBLE(body_ptr, 8, 0.008);
    // pilot throttle small
    WRITE_DOUBLE(pilot_ptr, 0, 0.3);

    for (int step = 0; step < 5; step++) {
        wasmtime_val_t args[4] = {
            {.kind=WASMTIME_I32,.of.i32=(int32_t)ctxv},
            {.kind=WASMTIME_I32,.of.i32=(int32_t)pilot_ptr},
            {.kind=WASMTIME_I32,.of.i32=(int32_t)body_ptr},
            {.kind=WASMTIME_I32,.of.i32=(int32_t)out_ptr},
        };
        wasmtime_val_t r; r.kind = WASMTIME_I32; wasm_trap_t* trap = NULL;
        fprintf(stderr, "step %d entering (mem %zu)...\n", step, wasmtime_memory_data_size(ctx, &mem));
        err = wasmtime_func_call(ctx, &fn_sfv, args, 4, &r, 1, &trap);
        if (err) { log_vec(&err->message, "step err"); break; }
        if (trap) { wasm_message_t m; wasm_trap_message(trap, &m); log_vec(&m, "step TRAP"); wasm_trap_delete(trap); break; }
        fprintf(stderr, "step %d -> r=%d (mem %zu)\n", step, r.of.i32, wasmtime_memory_data_size(ctx, &mem));
    }

    fprintf(stderr, "DONE\n");
    return 0;
}
