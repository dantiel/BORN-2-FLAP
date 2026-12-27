#!/usr/bin/env bash
# Build the in-process Ruby Brain runtime (mruby) as a static arm64-apple-macos
# library for packaged macOS builds. Mirrors Tools/build-mruby-ios.sh, but
# targets the macOS SDK (see ThirdParty/build_config_macos.rb).
#
# Produces ThirdParty/mruby/build-macos/arm64/lib/libmruby.a — a self-contained
# arm64 archive bundling mruby core + stdlib + the three external gems the Brain
# needs (mruby-json, mruby-onig-regexp, mruby-require). The regexp engine is
# the arm64 macOS oniguruma from Tools/build-onig-macos.sh.
#
# LINK REQUIREMENT: Born2Flap.Build.cs also links
# ThirdParty/oniguruma/dist-macos/lib/libonig.a and adds its include path.
#
# Isolated into build-macos/ so it never clobbers the x86_64 host PoC build
# (build/host) or the iOS cross build (build-ios).
#
# Usage:
#   Tools/build-mruby-macos.sh
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# 1. arm64 macOS oniguruma (idempotent — no-op if already built).
"$REPO_ROOT/Tools/build-onig-macos.sh"

# 2. mruby build.
cd "$REPO_ROOT/ThirdParty/mruby"

# Clean environment: the TextMate shell sets RUBYOPT=-rbundler/setup and a
# TextMate GEM_HOME which silently break mruby's rake (bundler hijacks it).
# Use the rvm ruby 3.1.7 rake directly with a pristine env.
export PATH="/Users/d/.rvm/rubies/ruby-3.1.7/bin:/usr/local/bin:/usr/bin:/usr/sbin:/bin"
unset RUBYOPT RUBYLIB BUNDLE_GEMFILE BUNDLE_PATH 2>/dev/null || true
export GEM_HOME="/Users/d/.rvm/gems/ruby-3.1.7"
export GEM_PATH="/Users/d/.rvm/gems/ruby-3.1.7:/Users/d/.rvm/gems/ruby-3.1.7@global"

export MRUBY_CONFIG="$REPO_ROOT/ThirdParty/build_config_macos.rb"
export MRUBY_BUILD_DIR="$REPO_ROOT/ThirdParty/mruby/build-macos"
export B2F_MIN_MAC="${B2F_MIN_MAC:-11.0}"

RAKE="/Users/d/.rvm/rubies/ruby-3.1.7/bin/rake"

echo "== mruby compile -> arm64-apple-macos =="
echo "   MRUBY_CONFIG: $MRUBY_CONFIG"
echo "   MRUBY_BUILD_DIR: $MRUBY_BUILD_DIR"

# Clean slate: a stale gem_init.c silently drops gems.
rm -rf "$MRUBY_BUILD_DIR"

"$RAKE" -j"$(sysctl -n hw.ncpu)"

echo "== Done =="
ls -la "$MRUBY_BUILD_DIR/arm64/lib/libmruby.a"
lipo -info "$MRUBY_BUILD_DIR/arm64/lib/libmruby.a"
