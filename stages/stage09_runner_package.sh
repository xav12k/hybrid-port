#!/usr/bin/env bash
# Stage 9: build our own runner (HybridRunner) on FEXCore for Android, with the Windows test program,
# and package everything for a one-command phone test.
set -euo pipefail
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-}}"
[ -d build/fex-android ] || { echo "run stage 5 first"; exit 1; }
# Put our runner into the FEX source tree and register it.
T=third_party/FEX/Source/Tools
rm -rf $T/HybridRunner && mkdir -p $T/HybridRunner
cp runner/CMakeLists.txt runner/HybridRunner.cpp loader/pe.h winlayer/src/winlayer.h winlayer/src/winlayer.cpp winlayer/src/wl_crt.cpp $T/HybridRunner/
grep -q "HybridRunner" $T/CMakeLists.txt || sed -i 's#^  add_subdirectory(LinuxEmulation/)#  add_subdirectory(LinuxEmulation/)\n  add_subdirectory(HybridRunner/)#' $T/CMakeLists.txt
grep -q "HybridRunner" $T/CMakeLists.txt || { echo "could not register HybridRunner"; exit 1; }
cmake -S third_party/FEX -B build/fex-android > build/probe/reconfigure.log 2>&1 || { tail -30 build/probe/reconfigure.log; exit 1; }
cmake --build build/fex-android --target HybridRunner -j"$(nproc)" 2>&1 | tail -40
RUN=$(find build/fex-android -name HybridRunner -type f | head -1)
[ -n "$RUN" ] || { echo "HybridRunner was not built"; exit 1; }
./stages/build_test_pe.sh
OUT=build/pkg/hybrid-test
rm -rf "$OUT" && mkdir -p "$OUT"
"$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o "$OUT/HybridRunner" "$RUN"
cp build/testpe/hello_pe.exe build/testpe/hello_win.exe build/testpe/hello_thr.exe build/testpe/hello_dll.exe build/testpe/hello_teb.exe build/testpe/hello_crt.exe build/testpe/hybrid_test.dll "$OUT"/
cat > "$OUT/run.sh" <<'EOS'
#!/data/data/com.termux/files/usr/bin/sh
cd "$(dirname "$0")"
chmod +x HybridRunner
echo "== Hybrid test: a Windows program runs through FEX + our Windows layer =="
./HybridRunner hello_pe.exe; r1=$?
echo "--- test 1 exit code: $r1 (0 = good)"
echo "== Test 2: memory, heap, files, locks, TLS =="
./HybridRunner hello_win.exe; r2=$?
echo "--- test 2 exit code: $r2 (0 = good)"
echo "== Test 3: threads, events, text, GetProcAddress =="
./HybridRunner hello_thr.exe; r3=$?
echo "--- test 3 exit code: $r3 (0 = good)"
echo "== Test 4: loading a game dll =="
./HybridRunner hello_dll.exe; r4=$?
echo "--- test 4 exit code: $r4 (0 = good)"
echo "== Test 5: Windows thread info block =="
./HybridRunner hello_teb.exe; r5=$?
echo "--- test 5 exit code: $r5 (0 = good)"
echo "== Test 6: C runtime (printf, strings, startup code) =="
./HybridRunner hello_crt.exe; r6=$?
echo "--- test 6 exit code: $r6 (0 = good)"
rm -f hybrid_test.tmp
EOS
(cd build/pkg && rm -f hybrid-test.zip && python3 -c "import shutil;shutil.make_archive('hybrid-test','zip','hybrid-test')")
ls -la "$OUT" build/pkg/hybrid-test.zip
