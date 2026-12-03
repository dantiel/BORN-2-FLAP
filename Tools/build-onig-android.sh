#!/usr/bin/env bash
# Cross-compile Onigmo 6.2.0 (the regex engine behind mruby-onig-regexp) to a
# static arm64-linux-android archive for the in-process Ruby Brain. Mirrors
# Tools/build-onig-ios.sh but for Android (NDK clang) and WITHOUT autotools —
# this Windows host has no configure/make, so we hand-write config.h (LP64
# Linux defines) and drive the NDK clang directly.
#
# Produces ThirdParty/oniguruma-android/dist/lib/libonig.a +
# dist/include/onigmo.h + dist/include/oniguruma.h (compat shim).
#
# Usage: Tools/build-onig-android.sh
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NDK="${ANDROID_NDK_HOME:-V:/SHARED/AndroidSDK/ndk/27.2.12479018}"
API="${ANDROID_API_LEVEL:-26}"
GEM_SRC="$REPO_ROOT/ThirdParty/mruby-onig-regexp"
TARBALL="$GEM_SRC/onigmo-6.2.0.tar.gz"
WORK="$REPO_ROOT/ThirdParty/.androidbrain-work"
SRC="$WORK/onigmo-6.2.0"
DIST="$REPO_ROOT/ThirdParty/oniguruma-android/dist"

CLANG="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android${API}-clang"
AR="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-ar"
if [ ! -x "$CLANG" ]; then
    echo "NDK clang not found: $CLANG" >&2
    exit 1
fi
if [ ! -f "$TARBALL" ]; then
    echo "Missing onigmo tarball: $TARBALL" >&2
    exit 1
fi

# 1. Extract (idempotent).
if [ ! -f "$SRC/regcomp.c" ]; then
    mkdir -p "$WORK"
    tar xzf "$TARBALL" -C "$WORK"
fi

# 2. Hand-written config.h: standard Linux LP64, Windows-only workarounds
#    removed (no sys/utime.h, no finite/_chsize/_setjmp, no uid_t redefine,
#    SIZEOF_LONG/OFF_T/VOIDP = 8 for aarch64).
cat > "$SRC/config.h" <<'EOF'
#ifndef B2F_ONIGMO_CONFIG_H
#define B2F_ONIGMO_CONFIG_H

#define STDC_HEADERS 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_MEMORY_H 1
#define HAVE_FLOAT_H 1
#define HAVE_LIMITS_H 1
#define HAVE_FCNTL_H 1
#define HAVE_UNISTD_H 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_OFF_T 1

#define SIZEOF_INT 4
#define SIZEOF_SHORT 2
#define SIZEOF_LONG 8
#define SIZEOF_LONG_LONG 8
#define SIZEOF___INT64 8
#define SIZEOF_OFF_T 8
#define SIZEOF_VOIDP 8
#define SIZEOF_FLOAT 4
#define SIZEOF_DOUBLE 8

#define TOKEN_PASTE(x,y) x##y
#ifndef NORETURN
# define NORETURN(x) x
#endif

#define HAVE_STRUCT_STAT_ST_RDEV 1
#define HAVE_ST_RDEV 1
#define GETGROUPS_T int
#define RETSIGTYPE void
#define HAVE_ALLOCA 1

#define HAVE_DUP2 1
#define HAVE_MEMCMP 1
#define HAVE_MEMMOVE 1
#define HAVE_MKDIR 1
#define HAVE_STRERROR 1
#define HAVE_STRFTIME 1
#define HAVE_STRCHR 1
#define HAVE_STRSTR 1
#define HAVE_STRTOD 1
#define HAVE_STRTOL 1
#define HAVE_STRTOUL 1
#define HAVE_FLOCK 1
#define HAVE_VSNPRINTF 1
#define HAVE_FMOD 1
#define HAVE_FREXP 1
#define HAVE_HYPOT 1
#define HAVE_MODF 1
#define HAVE_WAITPID 1
#define HAVE_MKTIME 1
#define HAVE_COSH 1
#define HAVE_SINH 1
#define HAVE_TANH 1
#define SETPGRP_VOID 1

#endif
EOF

# 3. Compile core + encodings.
CFLAGS=(-O2 -fPIC -DHAVE_CONFIG_H -I"$SRC" -I"$SRC/enc/unicode")
OBJS=()
CORE=(regerror regparse regext regcomp regexec regenc regsyntax regtrav regversion reggnu st regposix regposerr)
for f in "${CORE[@]}"; do
    "$CLANG" "${CFLAGS[@]}" -c "$SRC/$f.c" -o "$WORK/$f.o"
    OBJS+=("$WORK/$f.o")
done
for f in "$SRC"/enc/*.c; do
    base="$(basename "$f" .c)"
    [ "$base" = "mktable" ] && continue
    "$CLANG" "${CFLAGS[@]}" -c "$f" -o "$WORK/enc_$base.o"
    OBJS+=("$WORK/enc_$base.o")
done

# 4. Archive + install headers.
mkdir -p "$DIST/lib" "$DIST/include"
rm -f "$DIST/lib/libonig.a"
"$AR" rcs "$DIST/lib/libonig.a" "${OBJS[@]}"
cp "$SRC/onigmo.h" "$DIST/include/onigmo.h"
cat > "$DIST/include/oniguruma.h" <<'EOF'
/* oniguruma.h — compat shim: onigmo is API-compatible with oniguruma; the
   mruby-onig-regexp gem builds with HAVE_ONIGURUMA_H against this header. */
#include "onigmo.h"
EOF

echo "== Done: $DIST =="
ls -la "$DIST/lib/libonig.a" "$DIST/include/onigmo.h" "$DIST/include/oniguruma.h"