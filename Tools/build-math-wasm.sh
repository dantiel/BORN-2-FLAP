#!/usr/bin/env bash
# Build the Haskell MathCore as a WebAssembly module for the iOS/Android ports.
#
# The wasm32-wasi-ghc backend (GHC 9.6.7) compiles the *same* Haskell sources
# into a single born2flap_math.wasm. The `foreign export ccall` declarations in
# MathCore/src/Born2Flap/Math/FFI.hs become WASM exports. The host (wasm3, a
# no-JIT interpreter — required on iOS) calls those exports directly.
#
# Prerequisites (one-time):
#   git clone https://gitlab.haskell.org/ghc/ghc-wasm-meta ~/ghc-wasm-meta
#   cd ~/ghc-wasm-meta && ./setup.sh      # installs wasi-sdk + wasm32-wasi-ghc
#
# Usage:
#   Tools/build-math-wasm.sh [--out=path]
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO_ROOT/MathCore"

OUT="$REPO_ROOT/MathCore/dist-newstyle/born2flap_math.wasm"
while [ $# -gt 0 ]; do
    case "$1" in
        --out=*) OUT="${1#*=}" ;;
        *) echo "usage: $0 [--out=path]" >&2; exit 2 ;;
    esac
    shift
done

# Load the ghc-wasm cross-toolchain environment (wasm32-wasi-ghc, wasi-sdk,
# wasm-ld, llvm-ar, wasmtime, binaryen, …) installed by ghc-wasm-meta/setup.sh.
if [ -f "$HOME/.ghc-wasm/env" ]; then
    # shellcheck disable=SC1091
    . "$HOME/.ghc-wasm/env"
fi
export PATH="$HOME/.ghcup/bin:$PATH"

WASM_GHC="$(command -v wasm32-wasi-ghc || true)"
if [ -z "$WASM_GHC" ]; then
    echo "wasm32-wasi-ghc not found. Install the ghc-wasm toolchain first:" >&2
    echo "  git clone https://gitlab.haskell.org/ghc/ghc-wasm-meta ~/ghc-wasm-meta" >&2
    echo "  cd ~/ghc-wasm-meta && ./setup.sh" >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT")"
echo "== Building MathCore WASM (wasm32-wasi) =="
# -no-hs-main: library, no `main`. -optl-mexec-model=reactor: WASI reactor,
# the RTS stays resident between exported calls (the simulation holds state
# behind StablePtr across Step() invocations).
# GHC's wasm backend does NOT auto-export `foreign export ccall` symbols;
# each must be listed with an explicit --export linker flag (see the
# ghc-wasm-meta README "Compiling to WASI reactor module"). The host (wasm3)
# looks up the b2f_math_* C bridge wrappers from bridge.c by name, plus
# malloc/free for linear-memory struct marshalling and hs_init for RTS init.
EXPORTS=(
    hs_init malloc free
    b2f_math_abi_version b2f_math_runtime_init b2f_math_runtime_shutdown
    b2f_math_create_default_vehicle b2f_math_destroy_vehicle b2f_math_step_vehicle
    b2f_math_create_firmware_vehicle b2f_math_destroy_firmware_vehicle
    b2f_math_step_firmware_vehicle b2f_math_set_stabilization
    b2f_math_set_wind_phase_noise b2f_math_reconfigure_firmware_vehicle
    b2f_math_set_wing_model b2f_math_get_model_mass_kg
    b2f_math_get_wing_shape b2f_math_get_wing_forces b2f_math_get_wing_fields b2f_math_get_back_wing_fields
    b2f_math_get_wing_membrane
    b2f_math_set_strip_wind b2f_math_transport_airfields
    b2f_math_get_tail_incidence b2f_math_get_tail_fields
    b2f_math_get_body_fields b2f_math_get_tail_bend b2f_math_get_tail_bend_shape
    b2f_math_set_propulsion b2f_math_get_gearbox_elevons
    b2f_math_set_articulation b2f_math_get_articulation b2f_math_get_model_solvers
    b2f_math_get_external_force b2f_math_set_mass_frame
    b2f_math_set_wing_camber_bias b2f_math_set_solver_quality
    b2f_math_set_wake_resolution b2f_math_set_strip_resolution
    b2f_math_set_aero_detail b2f_math_set_wake_model b2f_math_get_strip_count
    b2f_math_get_wing_loads b2f_math_get_mass_properties
    b2f_math_get_wake_loops b2f_math_get_wake_field
    b2f_math_load_model b2f_math_set_wing_model_by_name
    b2f_math_get_model_count b2f_math_get_model_name
    b2f_math_get_roll_balance b2f_math_get_hang_state
)
EXPORT_FLAGS=()
for name in "${EXPORTS[@]}"; do
    EXPORT_FLAGS+=("-optl-Wl,--export=$name")
done

wasm32-wasi-ghc -isrc -icbits -O2 -no-hs-main \
    -optl-mexec-model=reactor \
    "${EXPORT_FLAGS[@]}" \
    src/Born2Flap/Math/FFI.hs cbits/bridge.c cbits/wake_batch.c \
    -o "$OUT"

echo "== Done: $OUT =="
echo "== Verify exports (should list hs_b2f_math_* / b2f_math_*): =="
command -v wasm-objdump >/dev/null && wasm-objdump -x "$OUT" | grep -i b2f || true

# Emit a C header embedding the module bytes for the wasm3 adapter.
INC="${OUT%.wasm}_wasm.inc"
echo "== Embedding as $INC =="
xxd -i -n born2flap_math_wasm "$OUT" > "$INC"
echo "== (run a wasmtime smoke test before wiring into the app) =="