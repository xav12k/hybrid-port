/* Exception runtime that runs INSIDE the program (as a tiny Windows dll, hybridrt.dll).
 * It gives programs the Windows x64 exception system: RaiseException, RtlVirtualUnwind, RtlLookupFunctionEntry,
 * RtlUnwindEx, RtlRestoreContext, RtlCaptureContext (asm file) and __C_specific_handler.
 * Compilers (MSVC, mingw/gcc for C++ exceptions) rely on exactly these. Written from the public Windows x64 ABI docs.
 * Built with clang for x86_64-pc-windows-msvc, no C library, no imports. */
typedef unsigned long long u64; typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8;

/* the compiler may turn big struct copies into memcpy/memset calls; we have no C library here */
void* memcpy(void* d, const void* s, u64 n) { void* r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }
void* memset(void* d, int c, u64 n) { void* r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }

typedef struct { u32 lo[4]; } M128;
typedef struct __attribute__((aligned(16))) {
    u64 Home[6]; u32 ContextFlags, MxCsr; u16 Seg[6]; u32 EFlags; u64 Dr[6];
    u64 Gpr[16]; u64 Rip;                 /* Rax Rcx Rdx Rbx Rsp Rbp Rsi Rdi R8..R15 : same numbers the unwind codes use */
    u8 Flt[512]; M128 Vec[26]; u64 Tail[6];
} CTX;   /* 0x4d0 bytes */
typedef struct { u32 Begin, End, Unwind; } RF;
typedef struct { u32 Code, Flags; void* Record; void* Address; u32 NumberParameters, pad; u64 Info[15]; } EXREC;
typedef struct { u64 ControlPc, ImageBase; RF* FunctionEntry; u64 EstablisherFrame, TargetIp; CTX* ContextRecord; void* LanguageHandler; void* HandlerData; void* HistoryTable; u32 ScopeIndex, Fill0; } DISPATCH;
typedef struct { EXREC* ExceptionRecord; CTX* ContextRecord; } EXPTRS;
typedef int (*EHANDLER)(EXREC*, void*, CTX*, DISPATCH*);

#define EH_NONCONTINUABLE 1
#define EH_UNWINDING 2
#define EH_EXIT_UNWIND 4
#define EH_TARGET_UNWIND 0x20
#define EH_COLLIDED_UNWIND 0x40
#define XMM(c, i) ((M128*)((c)->Flt + 0xA0 + 16 * (i)))

typedef u64 (*LOOKUP)(u64 pc, u64* base, u64 hist);
typedef void (*UNHANDLED)(u64 code, u64 rip);
static LOOKUP g_lookup; static UNHANDLED g_unhandled;

void rt_init(LOOKUP l, UNHANDLED u) { g_lookup = l; g_unhandled = u; }

RF* RtlLookupFunctionEntry(u64 pc, u64* base, void* hist) {
    u64 b = 0; RF* f = g_lookup ? (RF*)g_lookup(pc, &b, 0) : 0;
    if (base) *base = f ? b : 0;
    return f;
}

typedef struct { u8 vf, prolog, count, frame; u16 codes[1]; } UINFO;

/* Undo one stack frame. Returns the language handler of the frame when it has one of the wanted kind (type: 1 = exception, 2 = unwind). */
void* RtlVirtualUnwind(u32 type, u64 base, u64 pc, RF* f, CTX* c, void** hdata, u64* frameout, void* ptrs) {
    (void)ptrs;
    u64 off = pc - (base + f->Begin);
    int first = 1; u64 frame = c->Gpr[4]; UINFO* ui = 0; RF* cur = f;
    for (;;) {
        ui = (UINFO*)(base + cur->Unwind);
        if (first) { if (ui->frame & 15) frame = c->Gpr[ui->frame & 15] - (u64)(ui->frame >> 4) * 16; if (frameout) *frameout = frame; }
        for (u32 i = 0; i < ui->count;) {
            u16 code = ui->codes[i]; u8 co = (u8)code, op = (code >> 8) & 15, inf = code >> 12;
            int skip = first && off < ui->prolog && co > off;   /* inside the prologue: this step has not run yet */
            u32 slots = 1; u64 v;
            switch (op) {
            case 0: if (!skip) { c->Gpr[inf] = *(u64*)c->Gpr[4]; c->Gpr[4] += 8; } break;                    /* push nonvolatile */
            case 1: if (inf == 0) { v = (u64)ui->codes[i + 1] * 8; slots = 2; } else { v = ui->codes[i + 1] | ((u64)ui->codes[i + 2] << 16); slots = 3; }
                    if (!skip) c->Gpr[4] += v; break;                                                           /* big alloc */
            case 2: if (!skip) c->Gpr[4] += (u64)inf * 8 + 8; break;                                          /* small alloc */
            case 3: if (!skip) c->Gpr[4] = frame; break;                                                      /* frame pointer register */
            case 4: slots = 2; if (!skip) c->Gpr[inf] = *(u64*)(frame + (u64)ui->codes[i + 1] * 8); break;    /* save nonvolatile */
            case 5: slots = 3; if (!skip) c->Gpr[inf] = *(u64*)(frame + (ui->codes[i + 1] | ((u64)ui->codes[i + 2] << 16))); break;
            case 6: slots = 2; break;
            case 7: slots = 3; break;
            case 8: slots = 2; if (!skip) *XMM(c, inf) = *(M128*)(frame + (u64)ui->codes[i + 1] * 16); break;   /* save xmm */
            case 9: slots = 3; if (!skip) *XMM(c, inf) = *(M128*)(frame + (ui->codes[i + 1] | ((u64)ui->codes[i + 2] << 16)) * 16); break;
            case 10: if (!skip) {                                                                             /* machine frame (interrupt) */
                        u64* sp = (u64*)c->Gpr[4]; if (inf) sp++;
                        c->Rip = sp[0]; c->Gpr[4] = sp[3]; goto done_codes; } break;
            default: break;
            }
            i += slots;
        }
        if (ui->vf >> 3 & 4) { cur = (RF*)(ui->codes + ((ui->count + 1) & ~1)); first = 0; continue; }   /* chained info */
        break;
    }
    c->Rip = *(u64*)c->Gpr[4]; c->Gpr[4] += 8;
done_codes:;
    u32 flags = ui->vf >> 3;
    if (flags & type) {
        u32* h = (u32*)(ui->codes + ((ui->count + 1) & ~1));
        if (hdata) *hdata = h + 1;
        return (void*)(base + h[0]);
    }
    return 0;
}

void RtlRestoreContext(CTX* ctx, EXREC* rec);

static void unhandled(u64 code, u64 rip) { if (g_unhandled) g_unhandled(code, rip); for (;;) {} }

/* Called by the RaiseException asm stub with the caller's context. First pass: ask each frame's handler. */
void rt_raise(u32 code, u32 flags, u32 n, const u64* args, CTX* c0) {
    EXREC rec; memset(&rec, 0, sizeof rec);
    rec.Code = code; rec.Flags = flags; rec.Address = (void*)c0->Rip; rec.NumberParameters = n > 15 ? 15 : n;
    for (u32 i = 0; i < rec.NumberParameters; i++) rec.Info[i] = args[i];
    CTX ctx = *c0; int leaf = 0;
    for (int i = 0; i < 8192; i++) {
        u64 base = 0; RF* f = RtlLookupFunctionEntry(ctx.Rip, &base, 0);
        CTX u = ctx; u64 frame = ctx.Gpr[4]; void* hd = 0; void* h = 0;
        if (!f) { if (++leaf > 16) break; u.Rip = *(u64*)u.Gpr[4]; u.Gpr[4] += 8; }
        else { leaf = 0; h = RtlVirtualUnwind(1, base, ctx.Rip, f, &u, &hd, &frame, 0); }
        if (h) {
            DISPATCH dc; memset(&dc, 0, sizeof dc);
            dc.ControlPc = ctx.Rip; dc.ImageBase = base; dc.FunctionEntry = f; dc.EstablisherFrame = frame; dc.ContextRecord = &ctx; dc.LanguageHandler = h; dc.HandlerData = hd;
            int d = ((EHANDLER)h)(&rec, (void*)frame, &ctx, &dc);
            if (d == 0) { if (flags & EH_NONCONTINUABLE) break; RtlRestoreContext(c0, &rec); }
        }
        ctx = u;
        if (!ctx.Rip) break;
    }
    unhandled(code, c0->Rip);
}

/* Called by the RtlUnwindEx asm stub (cap = context of the caller of RtlUnwindEx). Second pass. */
void rt_unwind(u64 target, u64 ip, EXREC* rec, u64 retval, CTX* orig, void* hist, CTX* cap) {
    EXREC local;
    if (!rec) { rec = &local; memset(rec, 0, sizeof local); rec->Code = 0xC0000027; }
    rec->Flags |= EH_UNWINDING | (target ? 0 : EH_EXIT_UNWIND);
    CTX ctx = *cap; int leaf = 0;
    for (int i = 0; i < 8192; i++) {
        u64 base = 0; RF* f = RtlLookupFunctionEntry(ctx.Rip, &base, 0);
        CTX u = ctx; u64 frame = ctx.Gpr[4]; void* hd = 0; void* h = 0;
        if (!f) { if (++leaf > 16) break; u.Rip = *(u64*)u.Gpr[4]; u.Gpr[4] += 8; }
        else { leaf = 0; h = RtlVirtualUnwind(2, base, ctx.Rip, f, &u, &hd, &frame, 0); }
        if (h) {
            DISPATCH dc; memset(&dc, 0, sizeof dc);
            dc.ControlPc = ctx.Rip; dc.ImageBase = base; dc.FunctionEntry = f; dc.EstablisherFrame = frame; dc.TargetIp = ip; dc.ContextRecord = &ctx; dc.LanguageHandler = h; dc.HandlerData = hd; dc.HistoryTable = hist;
            if (target && frame == target) rec->Flags |= EH_TARGET_UNWIND;
            ((EHANDLER)h)(rec, (void*)frame, &ctx, &dc);
            rec->Flags &= ~(EH_TARGET_UNWIND | EH_COLLIDED_UNWIND);
        }
        if (target && frame == target) goto arrived;
        if (target && frame > target) break;
        ctx = u;
    }
    unhandled(rec->Code, cap->Rip);
arrived:
    ctx.Gpr[0] = retval ? retval : (orig ? orig->Gpr[0] : 0);
    if (orig) ctx.Gpr[2] = orig->Gpr[2];
    ctx.Rip = ip;
    RtlRestoreContext(&ctx, rec);
}

/* MSVC-style structured exceptions (__try / __except / __finally). */
typedef struct { u32 Begin, End, Handler, Jump; } SCOPE;
int __C_specific_handler(EXREC* rec, void* frame, CTX* ctx, DISPATCH* dc) {
    u32* tbl = (u32*)dc->HandlerData; u32 count = tbl[0]; SCOPE* sc = (SCOPE*)(tbl + 1);
    u64 base = dc->ImageBase; u32 pc = (u32)(dc->ControlPc - base);
    for (u32 i = 0; i < count; i++) {
        if (pc < sc[i].Begin || pc >= sc[i].End) continue;
        if (!(rec->Flags & (EH_UNWINDING | EH_EXIT_UNWIND))) {                  /* looking for a handler */
            if (!sc[i].Jump) continue;
            int r = 1;
            if (sc[i].Handler != 1) { EXPTRS ep = {rec, ctx}; r = ((int (*)(EXPTRS*, void*))(base + sc[i].Handler))(&ep, frame); }
            if (r < 0) return 0;                                                /* continue execution */
            if (r > 0) { extern void RtlUnwindEx(void*, void*, EXREC*, void*, CTX*, void*); RtlUnwindEx(frame, (void*)(base + sc[i].Jump), rec, (void*)(u64)rec->Code, ctx, dc->HistoryTable); }
        } else {                                                                /* unwinding: run __finally blocks */
            if (sc[i].Jump) { if (dc->TargetIp == base + sc[i].Jump) return 1; continue; }
            ((void (*)(int, void*))(base + sc[i].Handler))(1, frame);
        }
    }
    return 1;
}
