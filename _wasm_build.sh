#!/usr/bin/env bash
cd '/mnt/v/BORN 2 FLAP'
WSL_UTF8=1 bash Tools/build-math-wasm.sh > /mnt/v/BORN 2 FLAP/_wasm_build.log 2>&1
echo "EXIT=$?" >> /mnt/v/BORN 2 FLAP/_wasm_build.log
