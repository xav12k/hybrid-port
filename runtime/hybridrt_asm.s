# Assembly pieces of the exception runtime (Intel syntax). Windows x64 convention.
.intel_syntax noprefix
.text

.globl RtlCaptureContext
.def RtlCaptureContext; .scl 2; .type 32; .endef
RtlCaptureContext:
    mov [rcx+0x78], rax
    mov [rcx+0x80], rcx
    mov [rcx+0x88], rdx
    mov [rcx+0x90], rbx
    lea rax, [rsp+8]
    mov [rcx+0x98], rax
    mov [rcx+0xA0], rbp
    mov [rcx+0xA8], rsi
    mov [rcx+0xB0], rdi
    mov [rcx+0xB8], r8
    mov [rcx+0xC0], r9
    mov [rcx+0xC8], r10
    mov [rcx+0xD0], r11
    mov [rcx+0xD8], r12
    mov [rcx+0xE0], r13
    mov [rcx+0xE8], r14
    mov [rcx+0xF0], r15
    mov rax, [rsp]
    mov [rcx+0xF8], rax
    movups [rcx+0x1A0], xmm0
    movups [rcx+0x1B0], xmm1
    movups [rcx+0x1C0], xmm2
    movups [rcx+0x1D0], xmm3
    movups [rcx+0x1E0], xmm4
    movups [rcx+0x1F0], xmm5
    movups [rcx+0x200], xmm6
    movups [rcx+0x210], xmm7
    movups [rcx+0x220], xmm8
    movups [rcx+0x230], xmm9
    movups [rcx+0x240], xmm10
    movups [rcx+0x250], xmm11
    movups [rcx+0x260], xmm12
    movups [rcx+0x270], xmm13
    movups [rcx+0x280], xmm14
    movups [rcx+0x290], xmm15
    pushfq
    pop rax
    mov [rcx+0x44], eax
    mov dword ptr [rcx+0x30], 0x10000B
    ret

# void RtlRestoreContext(CONTEXT* ctx, EXCEPTION_RECORD* rec): load every register, switch stack, jump to ctx->Rip
.globl RtlRestoreContext
.def RtlRestoreContext; .scl 2; .type 32; .endef
RtlRestoreContext:
    movups xmm0, [rcx+0x1A0]
    movups xmm1, [rcx+0x1B0]
    movups xmm2, [rcx+0x1C0]
    movups xmm3, [rcx+0x1D0]
    movups xmm4, [rcx+0x1E0]
    movups xmm5, [rcx+0x1F0]
    movups xmm6, [rcx+0x200]
    movups xmm7, [rcx+0x210]
    movups xmm8, [rcx+0x220]
    movups xmm9, [rcx+0x230]
    movups xmm10, [rcx+0x240]
    movups xmm11, [rcx+0x250]
    movups xmm12, [rcx+0x260]
    movups xmm13, [rcx+0x270]
    movups xmm14, [rcx+0x280]
    movups xmm15, [rcx+0x290]
    mov rbx, [rcx+0x90]
    mov rbp, [rcx+0xA0]
    mov rsi, [rcx+0xA8]
    mov rdi, [rcx+0xB0]
    mov r8,  [rcx+0xB8]
    mov r9,  [rcx+0xC0]
    mov r12, [rcx+0xD8]
    mov r13, [rcx+0xE0]
    mov r14, [rcx+0xE8]
    mov r15, [rcx+0xF0]
    mov rdx, [rcx+0x88]
    mov rax, [rcx+0x78]
    mov r10, [rcx+0xF8]
    mov r11, [rcx+0x98]
    sub r11, 8
    mov rcx, [rcx+0x80]
    mov [r11], r10
    mov rsp, r11
    ret

# void RaiseException(code, flags, nargs, args): capture the caller's context, then run the first pass.
.globl RaiseException
.def RaiseException; .scl 2; .type 32; .endef
.seh_proc RaiseException
RaiseException:
    mov [rsp+8], rcx
    mov [rsp+16], rdx
    mov [rsp+24], r8
    mov [rsp+32], r9
    sub rsp, 0x508
    .seh_stackalloc 0x508
    .seh_endprologue
    lea rcx, [rsp+0x30]
    call RtlCaptureContext
    lea rax, [rsp+0x508]
    mov rdx, [rax]
    mov [rsp+0x30+0xF8], rdx
    lea rdx, [rax+8]
    mov [rsp+0x30+0x98], rdx
    mov rcx, [rax+8]
    mov rdx, [rax+16]
    mov r8,  [rax+24]
    mov r9,  [rax+32]
    lea rax, [rsp+0x30]
    mov [rsp+0x20], rax
    call rt_raise
    add rsp, 0x508
    ret
.seh_endproc

# void RtlUnwindEx(target, ip, rec, retval, ctx, hist): capture the caller's context, then run the second pass.
.globl RtlUnwindEx
.def RtlUnwindEx; .scl 2; .type 32; .endef
.seh_proc RtlUnwindEx
RtlUnwindEx:
    mov [rsp+8], rcx
    mov [rsp+16], rdx
    mov [rsp+24], r8
    mov [rsp+32], r9
    sub rsp, 0x518
    .seh_stackalloc 0x518
    .seh_endprologue
    lea rcx, [rsp+0x40]
    call RtlCaptureContext
    lea rax, [rsp+0x518]
    mov rdx, [rax]
    mov [rsp+0x40+0xF8], rdx
    lea rdx, [rax+8]
    mov [rsp+0x40+0x98], rdx
    mov rcx, [rax+8]
    mov rdx, [rax+16]
    mov r8,  [rax+24]
    mov r9,  [rax+32]
    mov r10, [rax+0x28]
    mov [rsp+0x20], r10
    mov r10, [rax+0x30]
    mov [rsp+0x28], r10
    lea r10, [rsp+0x40]
    mov [rsp+0x30], r10
    call rt_unwind
    add rsp, 0x518
    ret
.seh_endproc
