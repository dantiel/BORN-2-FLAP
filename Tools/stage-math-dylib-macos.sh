#!/usr/bin/env bash
# Make the GHC-built libborn2flap_math.dylib self-contained for distribution.
#
# The foreign library is built with `-dynamic` (shared GHC RTS), so it carries
# @rpath dependencies on the GHC runtime dylibs (libHSrts, libHSbase, ...).
# Those @rpath deps resolve against the *absolute* ~/.ghcup paths baked into
# the dylib's LC_RPATH. A sandboxed app (or any machine without that exact
# ghcup install) cannot reach them, so dlopen fails with:
#   "Haskell math backend missing: ..."
#
# Fix: (1) copy the GHC runtime dylibs next to the math dylib, and
#      (2) rewrite every @rpath reference to @loader_path so the whole set
#          resolves within the directory it is shipped in.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${1:-$REPO_ROOT/Unreal/Born2Flap/Binaries/ThirdParty}"

DYLIB="$OUT_DIR/libborn2flap_math.dylib"
[ -f "$DYLIB" ] || { echo "error: $DYLIB not found (build the math core first)" >&2; exit 1; }

# The dylib's own LC_RPATH already points at the GHC package DB dir on this
# machine; derive the exact directory so this works across GHC versions.
GHC_LIB_DIR="$(otool -l "$DYLIB" | awk '/LC_RPATH/{f=1; next} f && /path /{print $2; exit}')"
[ -d "$GHC_LIB_DIR" ] || { echo "error: cannot derive GHC lib dir from $DYLIB rpath" >&2; exit 1; }

# The set of GHC runtime dylibs the math dylib links against (direct deps).
mapfile -t RUNTIME_LIBS < <(otool -L "$DYLIB" | grep -oE '@rpath/libHS[a-zA-Z0-9._-]+' | sed 's|@rpath/||' | sort -u)
[ "${#RUNTIME_LIBS[@]}" -gt 0 ] || { echo "error: no libHS* dependencies found in $DYLIB" >&2; exit 1; }

echo "GHC lib dir : $GHC_LIB_DIR"
echo "Runtime libs: ${RUNTIME_LIBS[*]}"

# 1. Copy the GHC runtime dylibs next to the math dylib.
for lib in "${RUNTIME_LIBS[@]}"; do
    cp -f "$GHC_LIB_DIR/$lib" "$OUT_DIR/$lib"
done

# 2. Rewrite @rpath -> @loader_path on the math dylib and on every runtime
#    dylib (they reference each other transitively via @rpath too).
rewrite() {
    local f="$1"; shift
    local lib
    for lib in "$@"; do
        install_name_tool -change "@rpath/$lib" "@loader_path/$lib" "$f" 2>/dev/null || true
    done
}

rewrite "$DYLIB" "${RUNTIME_LIBS[@]}"
for lib in "${RUNTIME_LIBS[@]}"; do
    f="$OUT_DIR/$lib"
    install_name_tool -id "@loader_path/$lib" "$f" 2>/dev/null || true
    rewrite "$f" "${RUNTIME_LIBS[@]}"
done

echo "staged self-contained math dylib + GHC runtime into $OUT_DIR"
