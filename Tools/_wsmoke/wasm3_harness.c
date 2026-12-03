// Host smoke harness: load born2flap_math.wasm via the vendored wasm3 and
// print the EXACT parse/load/init error (or success). Compiles with gcc in WSL.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "wasm3.h"
#include "m3_env.h"
#include "m3_api_wasi.h"

static uint8_t* read_file(const char* path, uint32_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* buf = (uint8_t*)malloc((size_t)n);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    fclose(f);
    *out_len = (uint32_t)n;
    return buf;
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "born2flap_math.wasm";
    uint32_t len = 0;
    uint8_t* bytes = read_file(path, &len);
    if (!bytes) return 2;
    fprintf(stderr, "read %u bytes from %s\n", len, path);

    IM3Environment env = m3_NewEnvironment();
    if (!env) { fprintf(stderr, "no env\n"); return 3; }
    IM3Runtime rt = m3_NewRuntime(env, 256 * 1024, NULL);
    if (!rt) { fprintf(stderr, "no runtime\n"); return 3; }

    IM3Module mod = NULL;
    M3Result r = m3_ParseModule(env, &mod, bytes, len);
    fprintf(stderr, "m3_ParseModule: %s\n", r ? r : "OK");
    if (r) return 4;

    r = m3_LoadModule(rt, mod);
    fprintf(stderr, "m3_LoadModule: %s\n", r ? r : "OK");
    if (r) return 5;

    m3_LinkWASI(mod);
    fprintf(stderr, "m3_LinkWASI done\n");

    IM3Function f = NULL;
    r = m3_FindFunction(&f, rt, "_initialize");
    fprintf(stderr, "find _initialize: %s\n", r ? "NOT FOUND" : "found");
    if (!r) { r = m3_CallV(f); fprintf(stderr, "_initialize call: %s\n", r ? r : "OK"); }

    r = m3_FindFunction(&f, rt, "b2f_math_runtime_init");
    fprintf(stderr, "find b2f_math_runtime_init: %s\n", r ? "NOT FOUND" : "found");
    if (!r) {
        int32_t init = 0;
        m3_GetResultsV(f, &init);
        r = m3_CallV(f);
        fprintf(stderr, "runtime_init: ret=%d err=%s\n", init, r ? r : "OK");
    }

    r = m3_FindFunction(&f, rt, "b2f_math_abi_version");
    fprintf(stderr, "find abi_version: %s\n", r ? "NOT FOUND" : "found");
    if (!r) {
        uint32_t abi = 0;
        m3_GetResultsV(f, &abi);
        r = m3_CallV(f);
        fprintf(stderr, "abi_version: %u err=%s\n", abi, r ? r : "OK");
    }

    fprintf(stderr, "SMOKE OK\n");
    return 0;
}
