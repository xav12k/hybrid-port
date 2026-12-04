%ifdef CONFIG
{
  "Match": "All",
  "RegData": {
    "RAX": "0x7A314",
    "RCX": "0x0"
  }
}
%endif

; Human-readable copy of tests/fex/sum.bin (the bytes are hand-assembled):
;   xor eax, eax
;   mov ecx, 1000
; loop:
;   add eax, ecx
;   dec ecx
;   jnz loop
;   hlt
; Expected: EAX = 1 + 2 + ... + 1000 = 500500 = 0x7A314
