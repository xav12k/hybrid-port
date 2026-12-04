/* Phase 3 test: uses the new Windows-layer functions. No CRT. Exit code 0 = all good, otherwise the number of the failed check. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) int ReadFile(H, void*, U32, U32*, void*);
__declspec(dllimport) H CreateFileA(const char*, U32, U32, void*, U32, U32, H);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) int GetFileSizeEx(H, long long*);
__declspec(dllimport) void* VirtualAlloc(void*, U64, U32, U32);
__declspec(dllimport) int VirtualFree(void*, U64, U32);
__declspec(dllimport) H GetProcessHeap(void);
__declspec(dllimport) void* HeapAlloc(H, U32, U64);
__declspec(dllimport) int HeapFree(H, U32, void*);
__declspec(dllimport) U32 TlsAlloc(void);
__declspec(dllimport) void* TlsGetValue(U32);
__declspec(dllimport) int TlsSetValue(U32, void*);
__declspec(dllimport) U32 GetLastError(void);
__declspec(dllimport) void SetLastError(U32);
__declspec(dllimport) void InitializeCriticalSection(void*);
__declspec(dllimport) void EnterCriticalSection(void*);
__declspec(dllimport) void LeaveCriticalSection(void*);
__declspec(dllimport) void DeleteCriticalSection(void*);
__declspec(dllimport) U32 lstrlenA(const char*);
__declspec(dllimport) void GetSystemInfo(void*);
__declspec(dllimport) void ExitProcess(U32);

static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, lstrlenA(s), &w, 0); }

void start(void) {
    say("Hello from Windows code running on Android\n");
    /* memory */
    char* v = (char*)VirtualAlloc(0, 8192, 0x3000, 4); if (!v) ExitProcess(1);
    for (int i = 0; i < 8192; i++) v[i] = (char)i;
    if (v[5000] != (char)5000) ExitProcess(2);
    if (!VirtualFree(v, 0, 0x8000)) ExitProcess(3);
    /* heap */
    int* hp = (int*)HeapAlloc(GetProcessHeap(), 8, 400); if (!hp) ExitProcess(4);
    if (hp[99] != 0) ExitProcess(5);
    hp[99] = 77; if (!HeapFree(GetProcessHeap(), 0, hp)) ExitProcess(6);
    /* TLS */
    U32 t = TlsAlloc(); if (t == 0xFFFFFFFFu) ExitProcess(7);
    TlsSetValue(t, (void*)1234); if (TlsGetValue(t) != (void*)1234) ExitProcess(8);
    /* error codes */
    SetLastError(1234); if (GetLastError() != 1234) ExitProcess(9);
    /* locks */
    char cs[64]; for (int i = 0; i < 64; i++) cs[i] = 0;
    InitializeCriticalSection(cs); EnterCriticalSection(cs); EnterCriticalSection(cs);
    LeaveCriticalSection(cs); LeaveCriticalSection(cs); DeleteCriticalSection(cs);
    /* files: write, read back, size */
    H f = CreateFileA("hybrid_test.tmp", 0x40000000, 0, 0, 2, 0x80, 0);
    if (f == (H)-1) ExitProcess(10);
    U32 w = 0; if (!WriteFile(f, "abcdefghij", 10, &w, 0) || w != 10) ExitProcess(11);
    CloseHandle(f);
    f = CreateFileA("hybrid_test.tmp", 0x80000000, 1, 0, 3, 0x80, 0);
    if (f == (H)-1) ExitProcess(12);
    long long sz = 0; if (!GetFileSizeEx(f, &sz) || sz != 10) ExitProcess(13);
    char buf[16]; U32 r = 0; if (!ReadFile(f, buf, 10, &r, 0) || r != 10 || buf[3] != 'd') ExitProcess(14);
    CloseHandle(f);
    f = CreateFileA("does_not_exist.xyz", 0x80000000, 1, 0, 3, 0x80, 0);
    if (f != (H)-1 || GetLastError() != 2) ExitProcess(15);
    /* system info */
    unsigned char si[48]; for (int i = 0; i < 48; i++) si[i] = 0; GetSystemInfo(si);
    if (*(U32*)(si + 4) != 4096) ExitProcess(16);
    say("All Windows-layer checks passed\n");
    ExitProcess(0);
}
