#!/usr/bin/env python3
"""List every Windows function a PE (exe/dll) imports.
Usage: python3 -I tools/dump_imports.py game.exe > docs/imports.txt
Output lines look like: KERNEL32.dll!CreateFileW"""
import struct, sys

def main(path):
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    opt = pe + 24
    so = opt + struct.unpack_from('<H', d, pe + 20)[0]
    secs = [struct.unpack_from('<IIII', d, so + 40 * i + 8) for i in range(nsec)]

    def off(rva):
        for vs, va, rs, rp in secs:
            if va <= rva < va + max(vs, rs):
                return rp + rva - va
        raise ValueError(hex(rva))

    imp_rva = struct.unpack_from('<I', d, opt + 112 + 8)[0]
    o = off(imp_rva)
    while True:
        ot, _, _, nm, ft = struct.unpack_from('<IIIII', d, o)
        o += 20
        if not nm:
            break
        dll = d[off(nm):].split(b'\0')[0].decode()
        t = off(ot or ft)
        while True:
            v = struct.unpack_from('<Q', d, t)[0]
            t += 8
            if not v:
                break
            if v >> 63:
                print(f'{dll}!#{v & 0xffff}')
            else:
                print(f'{dll}!' + d[off(v & 0x7fffffff) + 2:].split(b'\0')[0].decode())

main(sys.argv[1])
