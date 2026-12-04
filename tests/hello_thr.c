/* Phase 3 batch 2 test: threads, events, text conversion, GetProcAddress, time. Exit 0 = all good, else the failed check number. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) H CreateEventA(void*, int, int, const char*);
__declspec(dllimport) int SetEvent(H);
__declspec(dllimport) U32 WaitForSingleObject(H, U32);
__declspec(dllimport) U32 WaitForMultipleObjects(U32, const H*, int, U32);
__declspec(dllimport) H CreateThread(void*, U64, U32 (*)(void*), void*, U32, U32*);
__declspec(dllimport) int GetExitCodeThread(H, U32*);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) int MultiByteToWideChar(U32, U32, const char*, int, unsigned short*, int);
__declspec(dllimport) int WideCharToMultiByte(U32, U32, const unsigned short*, int, char*, int, const char*, int*);
__declspec(dllimport) H LoadLibraryA(const char*);
__declspec(dllimport) void* GetProcAddress(H, const char*);
__declspec(dllimport) void GetSystemTimeAsFileTime(U64*);
__declspec(dllimport) U32 GetEnvironmentVariableA(const char*, char*, U32);
__declspec(dllimport) U32 GetLastError(void);
__declspec(dllimport) U32 lstrlenA(const char*);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) void ExitProcess(U32);
__declspec(dllimport) void Sleep(U32);

static volatile int g_counter = 0;
static H g_ev;
static U32 worker(void* p) { Sleep(50); g_counter = (int)(U64)p; SetEvent(g_ev); return 42; }
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, lstrlenA(s), &w, 0); }

void start(void) {
    g_ev = CreateEventA(0, 1, 0, 0); if (!g_ev) ExitProcess(1);
    if (WaitForSingleObject(g_ev, 10) != 0x102) ExitProcess(2);           /* not set yet: must time out */
    U32 tid = 0; H t = CreateThread(0, 0, worker, (void*)7, 0, &tid); if (!t) ExitProcess(3);
    if (WaitForSingleObject(g_ev, 5000) != 0) ExitProcess(4);              /* thread sets the event */
    if (g_counter != 7) ExitProcess(5);
    if (WaitForSingleObject(t, 5000) != 0) ExitProcess(6);                 /* thread finished */
    U32 code = 0; if (!GetExitCodeThread(t, &code) || code != 42) ExitProcess(7);
    H both[2] = { g_ev, t }; if (WaitForMultipleObjects(2, both, 1, 1000) != 0) ExitProcess(8);
    CloseHandle(t); CloseHandle(g_ev);
    /* text */
    unsigned short w[16]; int n = MultiByteToWideChar(65001, 0, "Hi \xC3\xA9", -1, w, 16);
    if (n != 5 || w[0] != 'H' || w[3] != 0xE9 || w[4] != 0) ExitProcess(9);
    char back[16]; int m = WideCharToMultiByte(65001, 0, w, -1, back, 16, 0, 0);
    if (m != 6 || back[3] != (char)0xC3) ExitProcess(10);
    /* GetProcAddress: ask the layer for a function and call it */
    H k = LoadLibraryA("kernel32.dll"); if (!k) ExitProcess(11);
    U64 (*gt)(void) = (U64 (*)(void))GetProcAddress(k, "GetTickCount64"); if (!gt) ExitProcess(12);
    if (gt() == 0) ExitProcess(13);
    if (GetProcAddress(k, "ThisFunctionDoesNotExist") != 0 || GetLastError() != 127) ExitProcess(14);
    /* time + environment */
    U64 ft = 0; GetSystemTimeAsFileTime(&ft); if (ft < 130000000000000000ull) ExitProcess(15);
    char e[8]; if (GetEnvironmentVariableA("HYBRID_NO_SUCH_VAR", e, 8) != 0 || GetLastError() != 203) ExitProcess(16);
    say("Thread, event, text and GetProcAddress checks passed\n");
    ExitProcess(0);
}
