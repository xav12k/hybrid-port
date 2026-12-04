#!/usr/bin/env bash
# Stage 8: package FEX's test runner + a tiny x86-64 program for a phone test in Termux.
set -euo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
RUN=$(find build/fex-android -name TestHarnessRunner -type f | head -1)
[ -n "$RUN" ] || { echo "TestHarnessRunner not found. Run stage 5 first."; exit 1; }
OUT=build/pkg/fex-test
rm -rf "$OUT" && mkdir -p "$OUT"
"$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o "$OUT/TestHarnessRunner" "$RUN"
cp tests/fex/sum.bin "$OUT"/
# FEX reads a binary config, made from the CONFIG block of the .asm file by its own script.
python3 third_party/FEX/Scripts/json_asm_config_parse.py tests/fex/sum.asm "$OUT/sum.config.bin"
[ -s "$OUT/sum.config.bin" ] || { echo "config was not made"; exit 1; }
cat > "$OUT/run.sh" <<'EOS'
#!/data/data/com.termux/files/usr/bin/sh
# Run from inside this folder in Termux:  sh run.sh
cd "$(dirname "$0")"
chmod +x TestHarnessRunner
echo "== FEXCore test: add up 1 to 1000 in x86-64 code (answer must be 500500) =="
./TestHarnessRunner sum.bin sum.config.bin
echo "exit code: $?   (0 means the answer was right)"
EOS
ls -la "$OUT"
