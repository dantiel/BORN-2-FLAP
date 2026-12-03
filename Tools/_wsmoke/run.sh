#!/usr/bin/env bash
# Host smoke test: build the vendored wasm3 + harness and run it against the
# freshly built born2flap_math.wasm. Prints the exact parse/load error.
set -euo pipefail
REPO="/mnt/v/BORN 2 FLAP"
WASM3="$REPO/Native/ThirdParty/wasm3/source"
OUT="$REPO/Tools/_wsmoke"
cd "$OUT"

SRCS=(
  "$WASM3/m3_api_libc.c"
  "$WASM3/m3_api_meta_wasi.c"
  "$WASM3/m3_api_wasi.c"
  "$WASM3/m3_bind.c"
  "$WASM3/m3_code.c"
  "$WASM3/m3_compile.c"
  "$WASM3/m3_core.c"
  "$WASM3/m3_env.c"
  "$WASM3/m3_exec.c"
  "$WASM3/m3_function.c"
  "$WASM3/m3_info.c"
  "$WASM3/m3_module.c"
  "$WASM3/m3_parse.c"
  "$WASM3/m3_validate.c"
)

gcc -O2 -fno-strict-aliasing -fno-omit-frame-pointer \
    -Dd_m3VerboseErrorMessages=1 \
    -Dd_m3HasWASI=1 \
    -I"$WASM3" \
    -include "$REPO/Native/include/getentropy_shim.h" \
    wasm3_harness.c "${SRCS[@]}" -o wasm3_harness -lm

./wasm3_harness "$REPO/MathCore/dist-newstyle/born2flap_math.wasm"
