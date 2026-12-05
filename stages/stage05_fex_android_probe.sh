#!/usr/bin/env bash
# Stage 5 probe: try to build FEXCore for Android (arm64) with the NDK.
# FEX is made for normal Linux, not Android, so the first tries are expected to show errors.
# This script never fails the job. It prints where it stopped, so we know what to fix next.
set -uo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
[ -n "$NDK" ] && [ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "PROBE: NDK not found"; exit 0; }
[ -d third_party/FEX ] || { echo "PROBE: run stage 2 first"; exit 0; }
mkdir -p build/probe
# Apply our Android patches to FEX (each one is a small file in patches/fex/).
for pf in patches/fex/*.patch; do
  if git -C third_party/FEX apply --check "../../$pf" 2>/dev/null; then
    git -C third_party/FEX apply "../../$pf" && echo "PROBE: applied $pf"
  else
    echo "PROBE: skipped $pf (already applied or does not fit)"
  fi
done
echo "PROBE: NDK = $NDK"
cmake -S third_party/FEX -B build/fex-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF -DENABLE_LTO=OFF \
  -DBUILD_FEXCONFIG=OFF -DENABLE_JEMALLOC_GLIBC_ALLOC=OFF -DENABLE_OFFLINE_TELEMETRY=OFF \
  -DENABLE_GDB_SYMBOLS=OFF -DENABLE_CCACHE=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  > build/probe/configure.log 2>&1
rc=$?
echo "PROBE: configure exit code $rc"
if [ $rc -ne 0 ]; then echo "---- last 40 lines of configure ----"; tail -40 build/probe/configure.log; exit 0; fi
ninja -C build/fex-android -t targets all 2>/dev/null | grep -E "^(FEXCore|FEXCore_Base|Common|LinuxEmulation|FEXInterpreter|TestHarnessRunner)[A-Za-z_]*:" | head -20
cmake --build build/fex-android --target TestHarnessRunner -j"$(nproc)" -- -k 0 > build/probe/build.log 2>&1
rc=$?
echo "PROBE: build exit code $rc"
if [ $rc -ne 0 ]; then echo "---- error summary ----"; grep -c "error:" build/probe/build.log; grep -E "error:" build/probe/build.log | sed -E "s#.*/third_party/FEX/##; s/:[0-9]+:[0-9]+:/ :/" | cut -c1-200 | sort | uniq -c | sort -rn | head -30; echo "---- last 25 lines ----"; tail -25 build/probe/build.log; fi

if false; then
  echo "PROBE: trying the whole FEX tree (keep going after errors)"
  cmake --build build/fex-android -j"$(nproc)" -- -k 0 > build/probe/full_build.log 2>&1
  echo "PROBE: full build exit code $?"
  echo "---- failed files ----"
  grep -E "^FAILED:" build/probe/full_build.log | sort | uniq | head -40
  echo "---- first 12 error lines ----"
  grep -m 12 -E "error:" build/probe/full_build.log
fi
exit 0
