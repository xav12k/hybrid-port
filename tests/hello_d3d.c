/* Loads DXVK's dxgi.dll and d3d11.dll (real third-party dlls) and asks for a DXGI factory.
   Prints the results; exit 0 only if the factory was created. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) H LoadLibraryA(const char*);
__declspec(dllimport) void* GetProcAddress(H, const char*);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) void ExitProcess(U32);
static U32 slen(const char* s) { U32 n = 0; while (s[n]) n++; return n; }
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, slen(s), &w, 0); }
static void hex(const char* label, U64 v) {
    char b[48]; int n = 0; const char* d = "0123456789abcdef";
    while (label[n]) { b[n] = label[n]; n++; }
    b[n++] = '0'; b[n++] = 'x';
    for (int i = 60; i >= 0; i -= 4) { if (i < 32 || (v >> 32)) b[n++] = d[(v >> i) & 15]; }
    b[n++] = '\n'; b[n] = 0; say(b);
}
typedef struct { U32 a; unsigned short b, c; unsigned char d[8]; } GUID;
void start(void) {
    H dx = LoadLibraryA("dxgi.dll"); hex("dxgi.dll handle: ", (U64)dx); if (!dx) ExitProcess(1);
    H d3 = LoadLibraryA("d3d11.dll"); hex("d3d11.dll handle: ", (U64)d3); if (!d3) ExitProcess(2);
    int (*create)(const GUID*, void**) = (int (*)(const GUID*, void**))GetProcAddress(dx, "CreateDXGIFactory1");
    if (!create) ExitProcess(3);
    static const GUID iid = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
    void* factory = 0;
    int hr = create(&iid, &factory);
    hex("CreateDXGIFactory1 result: ", (U64)(U32)hr);
    hex("factory: ", (U64)factory);
    if (hr != 0 || !factory) ExitProcess(4);
    say("DXGI factory created by DXVK\n");
    ExitProcess(0);
}
