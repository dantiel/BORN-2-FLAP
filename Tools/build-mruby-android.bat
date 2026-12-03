@echo off
rem Build the in-process Ruby Brain runtime (mruby 3.2.0) for Android arm64.
rem Mirrors Tools/build-mruby-ios.sh but for the Windows/NDK toolchain:
rem   - host mrbc  -> MSVC (cl.exe via vcvars64)
rem   - cross lib  -> NDK clang (aarch64-linux-android26-clang)
rem
rem Produces ThirdParty/mruby/build-android/android-arm64/lib/libmruby.a.
rem Prereq: Tools/build-onig-android.sh (arm64 libonig + headers).
setlocal

echo == mruby cross-compile -^> android-arm64 (NDK clang) ==

call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 ( echo vcvars64 failed & exit /b 1 )

set "ANDROID_NDK_HOME=V:/SHARED/AndroidSDK/ndk/27.2.12479018"
set "B2F_MIN_ANDROID=26"
set "MRUBY_CONFIG=V:/BORN 2 FLAP/ThirdParty/build_config_android.rb"
rem Space-free build dir: mruby-require's MRBGEMS_ROOT define embeds this path
rem in a -D flag with POSIX-style quoting that cmd.exe mangles when the path
rem contains spaces (\"BORN 2 FLAP\" splits into multiple argv tokens).
set "MRUBY_BUILD_DIR=V:/b2f-android/mruby-build"

cd /d "V:\BORN 2 FLAP\ThirdParty\mruby"
if errorlevel 1 ( echo cd to mruby failed & exit /b 1 )

echo   MRUBY_CONFIG: %MRUBY_CONFIG%
echo   MRUBY_BUILD_DIR: %MRUBY_BUILD_DIR%

rmdir /s /q "%MRUBY_BUILD_DIR%" 2>nul

rake
if errorlevel 1 ( echo == mruby build FAILED == & exit /b 1 )

echo == Done ==
dir "%MRUBY_BUILD_DIR%\android-arm64\lib\libmruby.a"