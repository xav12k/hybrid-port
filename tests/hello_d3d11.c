/* Asks DXVK's d3d11.dll for a real Direct3D 11 device (needs a good Vulkan driver). Exit 0 = device created. */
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
void start(void) {
    H d3 = LoadLibraryA("d3d11.dll"); if (!d3) ExitProcess(1);
    int (*create)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**) =
        (int (*)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**))GetProcAddress(d3, "D3D11CreateDevice");
    if (!create) ExitProcess(2);
    static const U32 levels[] = {0xb100, 0xb000};   /* 11_1, 11_0 */
    void* dev = 0; void* ctx = 0; U32 got = 0;
    int hr = create(0, 1 /*hardware*/, 0, 0, levels, 2, 7, &dev, &got, &ctx);
    hex("D3D11CreateDevice result: ", (U64)(U32)hr);
    hex("device: ", (U64)dev);
    hex("feature level: ", got);
    if (hr != 0 || !dev) ExitProcess(3);
    say("Direct3D 11 device created by DXVK on the phone's GPU\n");
    ExitProcess(0);
}
