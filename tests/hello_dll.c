/* Loads hybrid_test.dll from the game folder, calls it. Exit 0 = good. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) H LoadLibraryA(const char*);
__declspec(dllimport) void* GetProcAddress(H, const char*);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) U32 lstrlenA(const char*);
__declspec(dllimport) void ExitProcess(U32);
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, lstrlenA(s), &w, 0); }
void start(void) {
    H d = LoadLibraryA("hybrid_test.dll"); if (!d) ExitProcess(1);
    int (*add)(int, int) = (int (*)(int, int))GetProcAddress(d, "AddNumbers"); if (!add) ExitProcess(2);
    if (add(2, 3) != 5) ExitProcess(3);
    int (*cnt)(void) = (int (*)(void))GetProcAddress(d, "GetAttachCount"); if (!cnt || cnt() != 1) ExitProcess(4);
    int (*ck)(void) = (int (*)(void))GetProcAddress(d, "CallsKernel"); if (!ck || ck() != 1) ExitProcess(5);
    if (LoadLibraryA("hybrid_test.dll") != d) ExitProcess(6);      /* loading twice gives the same module */
    if (cnt() != 1) ExitProcess(7);                                 /* DllMain ran only once */
    if (LoadLibraryA("no_such_file.dll") != 0) ExitProcess(8);
    say("DLL loading checks passed\n");
    ExitProcess(0);
}
