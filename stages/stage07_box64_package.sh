#!/usr/bin/env bash
# Stage 7: make a small phone test package: box64 (Android) + a tiny x86-64 test program + run script.
set -euo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
BOX=build/box64-android/box64
[ -f "$BOX" ] || { echo "box64 not built. Run stage 6 first."; exit 1; }
rm -rf build/pkg && mkdir -p build/pkg/box64-test
"$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o build/pkg/box64-test/box64 "$BOX"
clang --target=x86_64-linux-gnu -static -nostdlib -fno-stack-protector -O1 -o build/pkg/box64-test/hello_x64 tests/hello_x64.c
build/pkg/box64-test/hello_x64    # runs natively on the build machine too, as a sanity check
cat > build/pkg/box64-test/run.sh <<'EOS'
#!/data/data/com.termux/files/usr/bin/sh
# Run from inside this folder in Termux:  sh run.sh
cd "$(dirname "$0")"
chmod +x box64 hello_x64
echo "== Box64 version =="
./box64 -v 2>&1 | head -3
echo "== Running the x86-64 test program =="
./box64 ./hello_x64
echo "exit code: $?"
EOS
cd build/pkg && zip -qr box64-test.zip box64-test && ls -la box64-test.zip box64-test/
