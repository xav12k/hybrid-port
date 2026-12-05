#!/usr/bin/env bash
# Build the tiny Windows test programs with clang + lld-link (no Windows SDK needed).
# The import library is made from tests/k32_exports.txt (one function name per line).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/testpe && cd build/testpe
T=x86_64-pc-windows-msvc
EXPORTS=""
{ while read -r n; do [ -n "$n" ] && echo "void $n(void){}"; done < ../../tests/k32_exports.txt; } > k32_stub.c
while read -r n; do [ -n "$n" ] && EXPORTS="$EXPORTS /export:$n"; done < ../../tests/k32_exports.txt
clang --target=$T -ffreestanding -fno-stack-protector -c k32_stub.c -o k32_stub.obj
lld-link /dll /noentry /machine:x64 /out:KERNEL32.dll /implib:kernel32.lib $EXPORTS k32_stub.obj
# a tiny game dll (imports the layer, exports functions)
clang --target=$T -ffreestanding -fno-stack-protector -c ../../tests/test_dll.c -o test_dll.obj
lld-link /dll /entry:DllMain /nodefaultlib /machine:x64 /out:hybrid_test.dll test_dll.obj kernel32.lib
# the exception runtime (runs inside the program)
clang --target=$T -ffreestanding -fno-builtin -fno-stack-protector -fasynchronous-unwind-tables -O1 -c ../../runtime/hybridrt.c -o hybridrt.obj
clang --target=$T -c ../../runtime/hybridrt_asm.s -o hybridrt_asm.obj
lld-link /dll /noentry /nodefaultlib /machine:x64 /out:hybridrt.dll hybridrt.obj hybridrt_asm.obj /export:rt_init /export:RaiseException /export:RtlUnwindEx /export:RtlVirtualUnwind /export:RtlLookupFunctionEntry /export:RtlCaptureContext /export:RtlRestoreContext /export:__C_specific_handler
python3 ../../tools/gen_dxbc.py > ../../tests/shaders.h
for p in hello_pe hello_win hello_thr hello_dll hello_teb hello_crt hello_seh hello_d3d hello_d3d11 hello_d3d11_clear hello_d3d11_present hello_d3d11_draw; do
  EXTRA=""; [ "$p" = hello_seh ] && EXTRA="-fms-extensions -fasynchronous-unwind-tables"
  clang --target=$T -ffreestanding -fno-stack-protector $EXTRA -I../../tests -c ../../tests/$p.c -o $p.obj
  lld-link /subsystem:console /entry:start /nodefaultlib /machine:x64 /out:$p.exe $p.obj kernel32.lib
done
ls -la hybridrt.dll hello_seh.exe hello_pe.exe hello_win.exe hello_thr.exe hello_dll.exe hello_crt.exe hello_d3d.exe hello_d3d11.exe hybrid_test.dll
