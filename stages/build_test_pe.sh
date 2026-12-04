#!/usr/bin/env bash
# Build the tiny Windows test program with clang + lld-link (no Windows SDK needed).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/testpe && cd build/testpe
T=x86_64-pc-windows-msvc
clang --target=$T -ffreestanding -fno-stack-protector -c ../../tests/k32_stub.c -o k32_stub.obj
lld-link /dll /noentry /machine:x64 /out:KERNEL32.dll /implib:kernel32.lib \
  /export:GetTickCount64 /export:QueryPerformanceCounter /export:QueryPerformanceFrequency k32_stub.obj
clang --target=$T -ffreestanding -fno-stack-protector -c ../../tests/hello_pe.c -o hello_pe.obj
lld-link /subsystem:console /entry:start /nodefaultlib /machine:x64 /out:hello_pe.exe hello_pe.obj kernel32.lib
ls -la hello_pe.exe
