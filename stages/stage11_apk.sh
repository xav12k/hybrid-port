#!/usr/bin/env bash
# Stage 11: build the shared runner library, put it, the hook libraries and the test package into the app, build the APK.
set -euo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
T=third_party/FEX/Source/Tools
cp runner/jni_entry.cpp runner/CMakeLists.txt runner/HybridRunner.cpp runner/VkBridge.cpp $T/HybridRunner/
cmake -S third_party/FEX -B build/fex-android > build/probe/reconfigure2.log 2>&1 || { tail -30 build/probe/reconfigure2.log; exit 1; }
cmake --build build/fex-android --target hybridrunner -j"$(nproc)" 2>&1 | tail -40
L=$(find build/fex-android -name libhybridrunner.so -type f | head -1); [ -n "$L" ] || { echo "libhybridrunner.so was not built"; exit 1; }
J=app/src/main/jniLibs/arm64-v8a; rm -rf $J app/src/main/assets; mkdir -p $J app/src/main/assets
"$STRIP" -o $J/libhybridrunner.so "$L"
for f in libhook_impl.so libmain_hook.so libgsl_alloc_hook.so libfile_redirect_hook.so; do
  P=$(find build/fex-android -name "$f" -type f | head -1); [ -n "$P" ] || { echo "missing $f"; exit 1; }
  "$STRIP" -o $J/$f "$P"
done
# test package without the command-line runner and the hooks (they live in the app's library folder)
rm -rf build/apkpkg && cp -r build/pkg/hybrid-test build/apkpkg && rm -rf build/apkpkg/hooks build/apkpkg/HybridRunner build/apkpkg/run.sh
(cd build/apkpkg && python3 -c "import shutil;shutil.make_archive('../../app/src/main/assets/hybrid-test','zip','.')")
for i in 1 2 3 4; do gradle --no-daemon --refresh-dependencies assembleDebug && break; [ $i = 4 ] && exit 1; echo "gradle download failed, retrying in 90 s"; sleep 90; done
APK=$(find app/build/outputs/apk/debug -name '*.apk' | head -1); [ -n "$APK" ] || { echo "no APK"; exit 1; }
mkdir -p build/apk && cp "$APK" build/apk/hybrid-launcher.apk && ls -la build/apk
