#!/usr/bin/env bash
# Build Oniguruma (regex engine behind mruby-onig-regexp) as a static
# arm64-apple-macos library for the in-process Ruby Brain on packaged macOS
# builds. Mirrors Tools/build-onig-ios.sh, but targets the macOS SDK.
#
# Produces ThirdParty/oniguruma/dist-macos/lib/libonig.a +
# dist-macos/include/oniguruma.h (kept separate from dist/, which is the
# arm64-apple-ios build produced by Tools/build-onig-ios.sh).
#
# Version pinned to 6.9.10 to match the iOS + host builds.
#
# Usage:
#   Tools/build-onig-macos.sh
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$REPO_ROOT/ThirdParty/oniguruma"
OUT="$SRC/dist-macos"
ONIG_VER="6.9.10"
TARBALL="$REPO_ROOT/ThirdParty/onig-$ONIG_VER.tar.gz"

if [ ! -d "$SRC" ] || [ ! -f "$SRC/configure" ]; then
    echo "== Fetching oniguruma $ONIG_VER =="
    curl -sL -o "$TARBALL" \
        "https://github.com/kkos/oniguruma/releases/download/v$ONIG_VER/onig-$ONIG_VER.tar.gz"
    rm -rf "$SRC"
    tar xzf "$TARBALL" -C "$REPO_ROOT/ThirdParty"
    mv "$REPO_ROOT/ThirdParty/onig-$ONIG_VER" "$SRC"
fi

SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
MIN_MAC="${B2F_MIN_MAC:-11.0}"

export CC="xcrun -sdk macosx clang -arch arm64"
export CFLAGS="-isysroot $SDKROOT -mmacosx-version-min=$MIN_MAC -O2"
export CPP="xcrun -sdk macosx clang -E"

echo "== Compiling oniguruma $ONIG_VER -> arm64-apple-macos =="
echo "   SDK: $SDKROOT"

cd "$SRC"
make distclean >/dev/null 2>&1 || true
./configure \
    --build="$(uname -m)-apple-darwin" \
    --host=arm64-apple-darwin \
    --disable-shared \
    --enable-static \
    --prefix="$OUT" \
    >/dev/null

make -j"$(sysctl -n hw.ncpu)" >/dev/null
make install >/dev/null

echo "== Done: $OUT =="
ls -la "$OUT/lib/libonig.a" "$OUT/include/oniguruma.h"
xcrun --sdk macosx nm -gU "$OUT/lib/libonig.a" 2>/dev/null | grep -c "onig_" | xargs echo "   exported onig_ symbols:"
