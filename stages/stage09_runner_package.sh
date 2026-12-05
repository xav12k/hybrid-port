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
cp runner/jni_entry.cpp runner/CMakeLists.txt runner/HybridRunner.cpp runner/VkBridge.cpp loader/pe.h winlayer/src/winlayer.h winlayer/src/winlayer.cpp winlayer/src/wl_crt.cpp $T/HybridRunner/
# libadrenotools (custom Adreno drivers through Android's own Vulkan loader)
rm -rf build/libadrenotools && git clone --depth 1 --recurse-submodules https://github.com/bylaws/libadrenotools build/libadrenotools
rm -rf $T/HybridRunner/adrenotools && cp -r build/libadrenotools $T/HybridRunner/adrenotools && rm -rf $T/HybridRunner/adrenotools/.git $T/HybridRunner/adrenotools/lib/linkernsbypass/.git
sed -i 's/if(NOT ${CMAKE_ANDROID_ARCH_ABI} STREQUAL arm64-v8a)/if(FALSE)/' $T/HybridRunner/adrenotools/CMakeLists.txt $T/HybridRunner/adrenotools/lib/linkernsbypass/CMakeLists.txt
# Vulkan function signatures, made from the NDK's own Vulkan header
VKH=$(find "$NDK" -name vulkan_core.h | head -1)
[ -n "$VKH" ] || { echo "vulkan_core.h not found in the NDK"; exit 1; }
python3 -I tools/gen_vk_sigs.py "$VKH" > $T/HybridRunner/vk_sigs.inc
grep -q "HybridRunner" $T/CMakeLists.txt || sed -i 's#^  add_subdirectory(LinuxEmulation/)#  add_subdirectory(LinuxEmulation/)\n  add_subdirectory(HybridRunner/)#' $T/CMakeLists.txt
grep -q "HybridRunner" $T/CMakeLists.txt || { echo "could not register HybridRunner"; exit 1; }
cmake -S third_party/FEX -B build/fex-android > build/probe/reconfigure.log 2>&1 || { tail -30 build/probe/reconfigure.log; exit 1; }
cmake --build build/fex-android --target HybridRunner -j"$(nproc)" 2>&1 | tail -40
cmake --build build/fex-android --target hook_impl main_hook file_redirect_hook gsl_alloc_hook -j"$(nproc)" 2>&1 | tail -5
RUN=$(find build/fex-android -name HybridRunner -type f | head -1)
[ -n "$RUN" ] || { echo "HybridRunner was not built"; exit 1; }
./stages/build_test_pe.sh
OUT=build/pkg/hybrid-test
rm -rf "$OUT" && mkdir -p "$OUT"
"$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o "$OUT/HybridRunner" "$RUN"
# the adrenotools hook libraries (loaded by the loader hook; must sit next to each other)
mkdir -p "$OUT/hooks"
for f in libhook_impl.so libmain_hook.so libgsl_alloc_hook.so libfile_redirect_hook.so; do
  P=$(find build/fex-android -name "$f" -type f | head -1); [ -n "$P" ] || { echo "missing $f"; exit 1; }
  "$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o "$OUT/hooks/$f" "$P"
done
# DXVK (ready-made Windows dlls from the official release; zlib license)
V="${DXVK_VERSION:-2.6.2}"
mkdir -p build/dxvk && curl -fL -o build/dxvk/dxvk.tar.gz "https://github.com/doitsujin/dxvk/releases/download/v$V/dxvk-$V.tar.gz" && tar xzf build/dxvk/dxvk.tar.gz -C build/dxvk
cp "build/dxvk/dxvk-$V/x64/d3d11.dll" "build/dxvk/dxvk-$V/x64/dxgi.dll" "$OUT"/ || true
cp "build/dxvk/dxvk-$V/LICENSE" "$OUT/DXVK_LICENSE.txt" 2>/dev/null || true
# A Turnip (Mesa, open source) Vulkan driver build for Adreno GPUs: the stock phone driver is too old for DXVK.
mkdir -p build/turnip "$OUT/turnip"
python3 -I - <<'PY' || echo "TURNIP: could not look up the release list"
import json, re, os, time, urllib.request
def get(url):
    h = {"User-Agent": "hybrid-port"}
    if os.environ.get("GH_TOKEN"): h["Authorization"] = "Bearer " + os.environ["GH_TOKEN"]
    last = None
    for i in range(4):
        try: return urllib.request.urlopen(urllib.request.Request(url, headers=h), timeout=60).read()
        except Exception as e: last = e; print("TURNIP: retry", i, e); time.sleep(5)
    raise last
rel = json.loads(get("https://api.github.com/repos/K11MCH1/AdrenoToolsDrivers/releases?per_page=8"))
for r in rel:
    names = [a["name"] for a in r["assets"]]
    print("TURNIP: release", r["name"], names)
pick = None
for r in rel:
    for a in r["assets"]:
        if re.match(r"(?i)turnip.*\.zip$", a["name"]) and "a8xx" not in a["name"].lower() and "gmem" not in a["name"].lower() and "sysmem" not in a["name"].lower() and "autotuner" not in a["name"].lower():
            pick = a; break
    if pick: break
if not pick:
    for r in rel:
        for a in r["assets"]:
            if re.match(r"(?i)turnip.*\.zip$", a["name"]): pick = a; break
        if pick: break
print("TURNIP: chosen", pick and pick["name"])
if pick: open("build/turnip/driver.zip","wb").write(get(pick["browser_download_url"]))
pick8 = None
for r in rel:
    for a in r["assets"]:
        if re.match(r"(?i)turnip.*\.zip$", a["name"]) and "a8xx" in a["name"].lower() and "gmem" not in a["name"].lower() and "sysmem" not in a["name"].lower() and "autotuner" not in a["name"].lower():
            pick8 = a; break
    if pick8: break
print("TURNIP8: chosen", pick8 and pick8["name"])
os.makedirs("build/turnip8", exist_ok=True)
if pick8: open("build/turnip8/driver.zip","wb").write(get(pick8["browser_download_url"]))
PY
# Keep our own copy of the driver zip in a release of this repo (the other site rate-limits CI now and then).
if [ -f build/turnip/driver.zip ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
  (gh release view deps --repo "$GITHUB_REPOSITORY" >/dev/null 2>&1 || gh release create deps --repo "$GITHUB_REPOSITORY" --prerelease --title "Cached dependencies" --notes "Cached copy of the Turnip driver used by the test package.") || true
  gh release upload deps build/turnip/driver.zip --clobber --repo "$GITHUB_REPOSITORY" || true
elif [ ! -f build/turnip/driver.zip ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
  echo "TURNIP: using cached copy"
  gh release download deps --pattern driver.zip --dir build/turnip --repo "$GITHUB_REPOSITORY" || true
fi
[ -f build/turnip/driver.zip ] || { echo "TURNIP: driver could not be fetched"; exit 1; }
# Adreno 8xx build (Snapdragon 8 Elite, 8s Gen 4): optional; cached in our own release like the other one
if [ -f build/turnip8/driver.zip ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
  cp build/turnip8/driver.zip build/turnip8/driver8.zip; gh release upload deps build/turnip8/driver8.zip --clobber --repo "$GITHUB_REPOSITORY" || true
elif [ ! -f build/turnip8/driver.zip ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
  gh release download deps --pattern driver8.zip --dir build/turnip8 --repo "$GITHUB_REPOSITORY" 2>/dev/null && mv build/turnip8/driver8.zip build/turnip8/driver.zip || true
fi
if [ -f build/turnip8/driver.zip ]; then
  mkdir -p "$OUT/turnip8"; (cd build/turnip8 && unzip -qo driver.zip && cat meta.json 2>/dev/null)
  cp build/turnip8/meta.json "$OUT/turnip8/" 2>/dev/null || true
  cp build/turnip8/*.so "$OUT/turnip8/" || true
else echo "TURNIP8: no Adreno 8xx driver found"; fi
if [ -f build/turnip/driver.zip ]; then
  (cd build/turnip && unzip -qo driver.zip && ls -la && cat meta.json 2>/dev/null)
  cp build/turnip/meta.json "$OUT/turnip/" 2>/dev/null || true
  cp build/turnip/*.so "$OUT/turnip/" || { echo "TURNIP: no .so in driver zip"; exit 1; }
  for so in build/turnip/*.so; do echo "TURNIP: symbols:"; "$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm -D --defined-only "$so" | head -40 || true; echo "TURNIP: needs:"; "$NDK"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf -d "$so" | grep NEEDED; done
fi
cp build/testpe/hello_pe.exe build/testpe/hello_win.exe build/testpe/hello_thr.exe build/testpe/hello_dll.exe build/testpe/hello_teb.exe build/testpe/hello_crt.exe build/testpe/hello_d3d.exe build/testpe/hello_d3d11.exe build/testpe/hello_seh.exe build/testpe/hello_d3d11_clear.exe build/testpe/hello_d3d11_present.exe build/testpe/hello_d3d11_draw.exe build/testpe/hybridrt.dll build/testpe/hybrid_test.dll "$OUT"/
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
echo "== Test 9: exceptions (try/except/finally, unwinding) =="
./HybridRunner hello_seh.exe; r9=$?
echo "--- test 9 exit code: $r9 (0 = good)"
echo "== Test 7: DXVK dlls load (graphics layer, first contact) =="
./HybridRunner hello_d3d.exe; r7=$?
echo "--- test 7 exit code: $r7 (0 = DXVK created a DXGI factory)"
echo "== Test 8: Direct3D 11 device on the phone's GPU =="
./HybridRunner hello_d3d11.exe; r8=$?
echo "--- test 8 exit code: $r8 (0 = device created)"
echo "== Test 10: clear a texture and read it back through DXVK =="
./HybridRunner hello_d3d11_clear.exe; r10=$?
echo "--- test 10 exit code: $r10 (0 = good)"
echo "== DXVK log (last lines) =="
tail -40 game_d3d11.log 2>/dev/null
rm -f hybrid_test.tmp
EOS
(cd build/pkg && rm -f hybrid-test.zip && python3 -c "import shutil;shutil.make_archive('hybrid-test','zip','hybrid-test')")
ls -la "$OUT" build/pkg/hybrid-test.zip
