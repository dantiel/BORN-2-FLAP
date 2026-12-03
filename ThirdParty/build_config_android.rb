# Build config: Android (arm64-linux-android) static libmruby.a for the
# in-process Ruby Brain. Mirrors build_config_ios.rb (and the Haskell
# libborn2flap_math_wasm.a pattern in Born2Flap.Build.cs) — dlopen is
# forbidden on Android, so mruby + oniguruma are statically linked into the
# app binary.
#
# Two targets:
#   * 'host'          — Windows build via MSVC (cl.exe), produces the mrbc
#                       bytecode compiler (runs on the dev machine; the cross
#                       build uses it to compile the gems' mrblib .rb to
#                       bytecode during the build). Only mrbc is needed.
#   * 'android-arm64' — the static libmruby.a (json + onig-regexp + require)
#                       linked into the Unreal Android app.
#
# Requires the cross-compiled onigmo from Tools/build-onig-android.sh
# (arm64 libonig in ThirdParty/oniguruma-android/dist). The gem order is
# load-bearing: json + onig-regexp MUST precede mruby-require (its
# mrbgem.rake reject!s any gem added after it, bundling them as .so).
#
# Run from the mruby tree (Tools/build-mruby-android.bat does this):
#   cd ThirdParty/mruby && MRUBY_CONFIG=../build_config_android.rb rake

# --- host: mrbc only (MSVC, since this dev machine has no MinGW/clang) ------
MRuby::Build.new('host') do |conf|
  toolchain :visualcpp
  conf.build_mrbc_exec
  conf.disable_libmruby
  conf.disable_presym
end

# --- cross: arm64-linux-android static libmruby.a --------------------------
MRuby::CrossBuild.new('android-arm64') do |conf|
  # POSIX conventions (.o objects, forward-slash paths) for the cross build;
  # we override the actual commands to the NDK clang below.
  toolchain :clang

  # Android onigmo (Tools/build-onig-android.sh). Takes precedence in
  # mruby-onig-regexp's mrbgem.rake so the cross build links arm64 libonig,
  # not a host oniguruma.
  ENV['B2F_ONIG_DIR'] = File.expand_path('../oniguruma-android/dist', __FILE__)

  ndk = ENV['ANDROID_NDK_HOME'] || 'V:/SHARED/AndroidSDK/ndk/27.2.12479018'
  api = ENV['B2F_MIN_ANDROID'] || '26'
  bin = "#{ndk}/toolchains/llvm/prebuilt/windows-x86_64/bin"
  clang = "#{bin}/aarch64-linux-android#{api}-clang"

  [conf.cc, conf.objc, conf.asm].each do |cc|
    cc.command = clang
    cc.flags << ['-fPIC', '-O2']
  end
  conf.cxx.command = "#{bin}/aarch64-linux-android#{api}-clang++"
  conf.cxx.flags << ['-fPIC', '-O2']

  conf.linker.command = clang
  conf.linker.flags << ['-fPIC']
  conf.archiver.command = "#{bin}/llvm-ar"

  # Same source set as the host build, minus the mruby-bin-* executables
  # (which would require a cross-link and can't run on-device anyway).
  conf.gembox 'stdlib'
  conf.gembox 'stdlib-ext'
  conf.gembox 'stdlib-io'
  conf.gembox 'math'
  conf.gembox 'metaprog'

  # ORDER MATTERS: json + onig-regexp before require (see header note).
  conf.gem File.expand_path('../mruby-json', __FILE__)
  conf.gem File.expand_path('../mruby-onig-regexp', __FILE__)
  conf.gem File.expand_path('../mruby-require', __FILE__)

  conf.disable_presym
end
