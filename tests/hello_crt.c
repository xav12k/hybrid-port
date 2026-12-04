/* C runtime test: memory, strings, printf engine, _initterm (code that runs inside the program). Exit 0 = good. */
typedef unsigned long long U64; typedef unsigned int U32; typedef unsigned short U16; typedef void* H;
__declspec(dllimport) void* memcpy(void*, const void*, U64);
__declspec(dllimport) void* memset(void*, int, U64);
__declspec(dllimport) int memcmp(const void*, const void*, U64);
__declspec(dllimport) U64 strlen(const char*);
__declspec(dllimport) int strcmp(const char*, const char*);
__declspec(dllimport) void* malloc(U64);
__declspec(dllimport) void free(void*);
__declspec(dllimport) void* _aligned_malloc(U64, U64);
__declspec(dllimport) void _aligned_free(void*);
__declspec(dllimport) int __stdio_common_vsprintf(U64, char*, U64, const char*, void*, const U64*);
__declspec(dllimport) void _initterm(void (**)(void), void (**)(void));
__declspec(dllimport) U32 towupper(U32);
__declspec(dllimport) int mbrtowc(U16*, const char*, U64, void*);
__declspec(dllimport) char* getenv(const char*);
__declspec(dllimport) float powf(float, float);
__declspec(dllimport) unsigned long strtoul(const char*, char**, int);
__declspec(dllimport) U64 wcslen(const U16*);
__declspec(dllimport) int rand_s(U32*);
__declspec(dllimport) int _wcsicmp(const U16*, const U16*);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) void ExitProcess(U32);

int _fltused = 0;
static int g_init = 0;
static void init_a(void) { g_init += 1; }
static void init_b(void) { g_init += 10; }
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, (U32)strlen(s), &w, 0); }
static double one_point_five = 1.5;

void start(void) {
    char* p = (char*)malloc(64); if (!p) ExitProcess(1);
    memset(p, 'x', 63); p[63] = 0; if (strlen(p) != 63) ExitProcess(2);
    char q[8]; memcpy(q, "hello", 6); if (strcmp(q, "hello") != 0 || memcmp(q, "hellp", 5) >= 0) ExitProcess(3);
    free(p);
    void* a = _aligned_malloc(100, 64); if (!a || ((U64)a & 63)) ExitProcess(4);
    _aligned_free(a);
    /* printf engine: arguments are passed as an array of 8-byte slots */
    U64 args[8]; U64 d; __builtin_memcpy(&d, &one_point_five, 8);
    args[0] = (U64)(long long)-42; args[1] = (U64)"abc"; args[2] = d; args[3] = 12345678901ull;
    static const U16 wide[] = {'w', 'i', 'd', 'e', 0};
    args[4] = (U64)wide; args[5] = 'Z'; args[6] = 0xBEEF;
    char out[128];
    int n = __stdio_common_vsprintf(0, out, 128, "%d|%s|%5.2f|%llu|%ls|%c|%X|%%", 0, args);
    if (strcmp(out, "-42|abc| 1.50|12345678901|wide|Z|BEEF|%") != 0) { say(out); say("\n"); ExitProcess(5); }
    if (n != (int)strlen(out)) ExitProcess(6);
    /* _initterm runs program-side code */
    void (*table[3])(void); table[0] = init_a; table[1] = 0; table[2] = init_b;
    _initterm(table, table + 3);
    if (g_init != 11) ExitProcess(7);
    if (towupper('a') != 'A') ExitProcess(8);
    U16 wc = 0; if (mbrtowc(&wc, "\xC3\xA9", 2, 0) != 2 || wc != 0xE9) ExitProcess(9);
    if (getenv("HYBRID_NO_SUCH_VAR_XYZ") != 0) ExitProcess(10);
    if (powf(2.0f, 10.0f) != 1024.0f) ExitProcess(11);
    if (strtoul("ff", 0, 16) != 255) ExitProcess(12);
    static const U16 w1[] = {'A', 'b', 0}, w2[] = {'a', 'B', 0};
    if (wcslen(w1) != 2 || _wcsicmp(w1, w2) != 0) ExitProcess(13);
    U32 r1 = 0, r2 = 0; if (rand_s(&r1) || rand_s(&r2)) ExitProcess(14);
    say("C runtime checks passed\n");
    ExitProcess(0);
}
