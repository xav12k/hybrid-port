#!/usr/bin/env bash
# Stage 3: build the loader and run the tiny test program through it.
set -euo pipefail
cd "$(dirname "$0")/.."
./stages/build_test_pe.sh
cmake -S . -B build/all -DCMAKE_BUILD_TYPE=Release
cmake --build build/all -j
./build/all/winlayer/test_winlayer
./build/all/loader build/testpe/hello_pe.exe
echo "STAGE 3 OK"
