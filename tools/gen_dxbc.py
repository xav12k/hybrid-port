#!/usr/bin/env python3
"""Tiny DXBC (Shader Model 4.0) assembler for the two test shaders: vertex passthrough (position + colour) and pixel colour output.
Writes a C header with the byte arrays. DXVK does not check the container checksum."""
import struct, sys

def sig_chunk(elems):
    # elems: (name, index, sysval, comptype, reg, mask, rwmask)
    n = len(elems)
    names = b""; offs = []
    base = 8 + 24 * n
    for e in elems:
        offs.append(base + len(names)); names += e[0].encode() + b"\0"
    body = struct.pack("<II", n, 8)
    for e, o in zip(elems, offs):
        body += struct.pack("<IIIIIBBH", o, e[1], e[2], e[3], e[4], e[5], e[6], 0)
    body += names
    while len(body) % 4: body += b"\0"
    return body

def container(chunks):
    n = len(chunks)
    head = 4 + 16 + 4 + 4 + 4 + 4 * n
    offs = []; pos = head
    for _, d in chunks:
        offs.append(pos); pos += 8 + len(d)
    out = b"DXBC" + b"\0" * 16 + struct.pack("<III", 1, pos, n) + b"".join(struct.pack("<I", o) for o in offs)
    for fc, d in chunks:
        out += fc + struct.pack("<I", len(d)) + d
    return out

def shdr(version, tokens):
    t = [version, 0] + tokens
    t[1] = len(t)
    return struct.pack("<%dI" % len(t), *t)

OUT_XYZW = 0x001020F2   # output register, 4 components, write mask xyzw, 1D index
IN_XYZW = 0x001010F2
SRC_IN = 0x00101E46     # input register, swizzle xyzw

vs_tokens = [
    0x0300005F, IN_XYZW, 0,          # dcl_input v0.xyzw
    0x0300005F, IN_XYZW, 1,          # dcl_input v1.xyzw
    0x04000067, OUT_XYZW, 0, 1,      # dcl_output_siv o0.xyzw, position
    0x03000065, OUT_XYZW, 1,         # dcl_output o1.xyzw
    0x05000036, OUT_XYZW, 0, SRC_IN, 0,   # mov o0.xyzw, v0.xyzw
    0x05000036, OUT_XYZW, 1, SRC_IN, 1,   # mov o1.xyzw, v1.xyzw
    0x0100003E,                      # ret
]
ps_tokens = [
    0x03001062, 0x001010F2, 1,       # dcl_input_ps linear v1.xyzw
    0x03000065, OUT_XYZW, 0,         # dcl_output o0.xyzw
    0x05000036, OUT_XYZW, 0, SRC_IN, 1,   # mov o0.xyzw, v1.xyzw
    0x0100003E,
]
F = 3  # float component type
vs = container([
    (b"ISGN", sig_chunk([("POSITION", 0, 0, F, 0, 0xF, 0xF), ("COLOR", 0, 0, F, 1, 0xF, 0xF)])),
    (b"OSGN", sig_chunk([("SV_Position", 0, 1, F, 0, 0xF, 0), ("COLOR", 0, 0, F, 1, 0xF, 0)])),
    (b"SHDR", shdr(0x00010040, vs_tokens)),
])
ps = container([
    (b"ISGN", sig_chunk([("SV_Position", 0, 1, F, 0, 0xF, 0), ("COLOR", 0, 0, F, 1, 0xF, 0xF)])),
    (b"OSGN", sig_chunk([("SV_Target", 0, 0, F, 0, 0xF, 0)])),
    (b"SHDR", shdr(0x00000040, ps_tokens)),
])
def arr(name, b):
    return "static const unsigned char %s[] = {%s};\n" % (name, ",".join(str(x) for x in b))
sys.stdout.write(arr("g_vs", vs) + arr("g_ps", ps))
