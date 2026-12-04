#!/usr/bin/env bash
# Stage 6 probe: try to build Box64 for Android (arm64) with the NDK.
# Never fails the job. Prints where it stopped so we know what to fix next.
set -uo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
[ -n "$NDK" ] && [ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "PROBE: NDK not found"; exit 0; }
[ -d third_party/box64 ] || { echo "PROBE: run stage 2 first"; exit 0; }
mkdir -p build/probe
echo "PROBE: NDK = $NDK"
grep -n -i "android" third_party/box64/CMakeLists.txt | head -12
cmake -S third_party/box64 -B build/box64-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
  -DANDROID=ON -DARM_DYNAREC=ON -DCMAKE_BUILD_TYPE=Release \
  > build/probe/box64_configure.log 2>&1
rc=$?
echo "PROBE: configure exit code $rc"
if [ $rc -ne 0 ]; then echo "---- last 40 lines of configure ----"; tail -40 build/probe/box64_configure.log; exit 0; fi
cmake --build build/box64-android -j"$(nproc)" > build/probe/box64_build.log 2>&1
rc=$?
echo "PROBE: build exit code $rc"
if [ $rc -ne 0 ]; then echo "---- first errors ----"; grep -n -m 15 -E "error|Error" build/probe/box64_build.log; echo "---- last 25 lines ----"; tail -25 build/probe/box64_build.log; else ls -la build/box64-android/box64* | head; fi
exit 0
