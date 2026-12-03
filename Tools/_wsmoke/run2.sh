#!/usr/bin/env bash
set -euo pipefail
WASM3="/mnt/v/BORN 2 FLAP/Native/ThirdParty/wasm3/source"
OUT="/mnt/v/BORN 2 FLAP/Tools/_wsmoke"
cd "$OUT"
sed -i 's/\r$//' h2.c
gcc -O0 -Dd_m3VerboseErrorMessages=1 -Dd_m3HasWASI=1 -I"$WASM3" h2.c \
  "$WASM3/m3_api_libc.c" "$WASM3/m3_api_meta_wasi.c" "$WASM3/m3_api_wasi.c" \
  "$WASM3/m3_bind.c" "$WASM3/m3_code.c" "$WASM3/m3_compile.c" "$WASM3/m3_core.c" \
  "$WASM3/m3_env.c" "$WASM3/m3_exec.c" "$WASM3/m3_function.c" "$WASM3/m3_info.c" \
  "$WASM3/m3_module.c" "$WASM3/m3_parse.c" "$WASM3/m3_validate.c" \
  -include "/mnt/v/BORN 2 FLAP/Native/include/getentropy_shim.h" -o h2 -lm
./h2 "/mnt/v/BORN 2 FLAP/MathCore/dist-newstyle/born2flap_math.wasm"
