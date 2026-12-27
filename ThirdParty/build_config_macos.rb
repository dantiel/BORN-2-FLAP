# Build config: macOS (arm64-apple-macos) static libmruby.a for the
# in-process Ruby Brain on packaged macOS builds. Mirrors build_config_ios.rb,
# but targets the macOS SDK (no -target arm64-apple-ios / miphoneos-version-min).
#
# The host PoC build in build/host/ is x86_64 (this Mac's shell runs under
# Rosetta) and cannot link into the native arm64 Unreal game. This config
# produces a separate arm64 archive under build-macos/.
#
# Two targets (same structure as build_config_ios.rb):
#   * 'host'     — native build, produces the mrbc bytecode compiler (runs on
#                  the Mac; the arm64 cross build uses it to compile mrblib
#                  .rb to bytecode during the build). Only mrbc is needed.
#   * 'arm64'    — the static libmruby.a (json + onig-regexp + require) linked
#                  into the packaged Unreal macOS app.
#
# Requires the arm64 macOS oniguruma from Tools/build-onig-macos.sh
# (dist-macos). Gem order is load-bearing: json + onig-regexp MUST precede
# mruby-require (its mrbgem.rake reject!s gems added after it, bundling them
# as .so).
#
# Run from the mruby tree:
#   cd ThirdParty/mruby && MRUBY_CONFIG=../build_config_macos.rb \
#       MRUBY_BUILD_DIR=build-macos rake
#
# Output:
#   ThirdParty/mruby/build-macos/arm64/lib/libmruby.a   (arm64-apple-macos)

# --- host: mrbc only ------------------------------------------------------
MRuby::Build.new('host') do |conf|
  toolchain :clang
  conf.build_mrbc_exec
  conf.disable_libmruby
  conf.disable_presym
end

# --- arm64 macOS static libmruby.a ----------------------------------------
MRuby::CrossBuild.new('arm64') do |conf|
  toolchain :clang

  # arm64 macOS oniguruma (Tools/build-onig-macos.sh). Takes precedence in
  # mruby-onig-regexp's mrbgem.rake so this build links arm64 libonig.
  ENV['B2F_ONIG_DIR'] = File.expand_path('../oniguruma/dist-macos', __FILE__)

  sdk = `xcrun --sdk macosx --show-sdk-path`.strip
  min_mac = ENV['B2F_MIN_MAC'] || '11.0'
  mac_flags = ['-arch arm64', "-isysroot #{sdk}", "-mmacosx-version-min=#{min_mac}"]

  [conf.cc, conf.objc, conf.asm].each do |cc|
    cc.command = 'xcrun -sdk macosx clang'
    cc.flags << mac_flags
  end
  conf.cxx.command = 'xcrun -sdk macosx clang++'
  conf.cxx.flags << mac_flags

  conf.linker.command = 'xcrun -sdk macosx clang'
  conf.linker.flags << mac_flags
  conf.archiver.command = 'xcrun -sdk macosx ar'

  # Same source set as the host + iOS builds.
  conf.gembox 'stdlib'
  conf.gembox 'stdlib-ext'
  conf.gembox 'stdlib-io'
  conf.gembox 'math'
  conf.gembox 'metaprog'

  # ORDER MATTERS: json + onig-regexp before require (see header note).
  conf.gem File.expand_path('../mruby-json', __FILE__)
  conf.gem File.expand_path('../mruby-onig-regexp', __FILE__)
  conf.gem File.expand_path('../mruby-require', __FILE__)

  conf.cc.flags << '-O2'
  conf.disable_presym
end
