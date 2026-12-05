/* Structured exception test: __try/__except, __finally, nested frames, registers survive. Exit 0 = good. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) U32 lstrlenA(const char*);
__declspec(dllimport) void ExitProcess(U32);
__declspec(dllimport) void RaiseException(U32, U32, U32, const U64*);
typedef struct { U32 ExceptionCode, ExceptionFlags; void* Rec; void* Addr; U32 NumberParameters, pad; U64 ExceptionInformation[15]; } EXREC;
typedef struct { EXREC* ExceptionRecord; void* ContextRecord; } EXPTRS;
#define GetExceptionCode __exception_code
#define GetExceptionInformation() ((EXPTRS*)__exception_info())
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, lstrlenA(s), &w, 0); }
static volatile int fin_count;

static int thrower(int depth) {
    volatile int keep = depth * 3;
    if (depth == 0) { static const U64 args[2] = {7, 9}; RaiseException(0xE0001234, 0, 2, args); return -1; }
    int r = thrower(depth - 1);
    return r + keep;
}
static int t_except(void) {   /* catch an exception thrown several frames down */
    int hit = 0;
    __try { thrower(4); hit = -5; }
    __except (GetExceptionCode() == 0xE0001234 ? 1 : 0) { hit = 1; }
    return hit;
}
static int t_finally(void) {  /* __finally runs while unwinding */
    int hit = 0;
    __try {
        __try { thrower(2); }
        __finally { fin_count++; }
    } __except (1) { hit = 2; }
    return hit;
}
static int t_filter_skips(void) {   /* a filter that says no passes it to the outer handler */
    int hit = 0;
    __try {
        __try { thrower(1); }
        __except (0) { hit = -1; }
    } __except (1) { hit = 3; }
    return hit;
}
static int t_params(void) {   /* exception record parameters arrive */
    U64 got = 0;
    __try { thrower(0); }
    __except (got = GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1], 1) { }
    return got == 9;
}
static int t_registers(void) {   /* callee-saved registers keep their values after catching, many times */
    int a = 11, b = 22, c = 33, sum = 0;
    for (int i = 0; i < 300; i++) {
        __try { thrower(3); } __except (1) { sum += a + b + c; }
    }
    return sum == 300 * 66;
}
void start(void) {
    if (t_except() != 1) ExitProcess(1);
    say("except ok\n");
    if (t_finally() != 2 || fin_count != 1) ExitProcess(2);
    say("finally ok\n");
    if (t_filter_skips() != 3) ExitProcess(3);
    say("filter ok\n");
    if (!t_params()) ExitProcess(4);
    say("parameters ok\n");
    if (!t_registers()) ExitProcess(5);
    say("registers ok\n");
    say("exception checks passed\n");
    ExitProcess(0);
}
