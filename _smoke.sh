#!/usr/bin/env bash
set -u
# Local wasmtime smoke test for the GHC WASI reactor.
# Goal: reproduce the silent proc_exit / trap at instantiation that the
# Android adapter hits (wasmtime_linker_module auto-runs _initialize).
cd "/mnt/v/BORN 2 FLAP/MathCore" || exit 2
if [ -f "$HOME/.ghc-wasm/env" ]; then . "$HOME/.ghc-wasm/env"; fi
export PATH="$HOME/.ghcup/bin:$PATH"

W="dist-newstyle/born2flap_math.wasm"
echo "=== file ==="
ls -la "$W"

echo "=== wasmtime version ==="
wasmtime --version 2>&1

echo "=== module exports (memory / hs_init / _initialize / b2f_abi) ==="
wasm-objdump -x "$W" 2>/dev/null | grep -iE "^\s*(memory|table|func.*export|export).*(memory|hs_init|_initialize|b2f_math_abi|b2f_math_runtime_init)" | head -40

echo "=== invoke b2f_math_abi_version (reactor _initialize runs first) ==="
timeout 60 wasmtime run --invoke b2f_math_abi_version "$W" 2>&1
echo "EXIT_CODE=$?"
