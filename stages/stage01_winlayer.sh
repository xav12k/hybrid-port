#!/usr/bin/env bash
# Stage 1: build the Windows layer on the PC/Codespace and run its test.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S winlayer -B build/winlayer -DCMAKE_BUILD_TYPE=Release
cmake --build build/winlayer -j
./build/winlayer/test_winlayer
echo "STAGE 1 OK"
