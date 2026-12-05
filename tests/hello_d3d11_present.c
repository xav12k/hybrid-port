/* Direct3D 11 through DXVK: make a swapchain on the app's window and show changing colours for about 30 seconds. Exit 0 = good. */
int _fltused = 1;
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) H LoadLibraryA(const char*);
__declspec(dllimport) void* GetProcAddress(H, const char*);
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) void ExitProcess(U32);
__declspec(dllimport) H CreateWindowExW(U32, const unsigned short*, const unsigned short*, U32, int, int, int, int, H, H, H, void*);
static U32 slen(const char* s) { U32 n = 0; while (s[n]) n++; return n; }
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, slen(s), &w, 0); }
static void hex(const char* label, U64 v) {
    char b[48]; int n = 0; const char* d = "0123456789abcdef";
    while (label[n]) { b[n] = label[n]; n++; }
    b[n++] = '0'; b[n++] = 'x';
    for (int i = 60; i >= 0; i -= 4) { if (i < 32 || (v >> 32)) b[n++] = d[(v >> i) & 15]; }
    b[n++] = '\n'; b[n] = 0; say(b);
}
typedef struct { U32 d1; unsigned short d2, d3; unsigned char d4[8]; } GUID_;
static const GUID_ IID_DXGIDevice = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static const GUID_ IID_DXGIFactory = {0x7b7166ec, 0x21c7, 0x44ae, {0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69}};
static const GUID_ IID_Tex2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};
typedef struct { U32 w, h, num, den, format, so, scaling; U32 sc, sq; U32 usage, count; H window; U32 windowed, effect, flags; } SCDESC;
#define VT(o) (*(void***)(o))
#define CALL(o, idx, type) ((type)VT(o)[idx])
void start(void) {
    H d3 = LoadLibraryA("d3d11.dll"); if (!d3) ExitProcess(1);
    int (*create)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**) = (int (*)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**))GetProcAddress(d3, "D3D11CreateDevice");
    static const U32 levels[] = {0xb100, 0xb000};
    void* dev = 0; void* ctx = 0; U32 got = 0;
    if (create(0, 1, 0, 0, levels, 2, 7, &dev, &got, &ctx) != 0) ExitProcess(2);
    say("device ok\n");
    static const unsigned short cls[] = {'S', 't', 'a', 't', 'i', 'c', 0};
    H win = CreateWindowExW(0, cls, cls, 0x10000000, 0, 0, 1280, 720, 0, 0, 0, 0);
    hex("window handle: ", (U64)win);
    void *dxdev = 0, *adapter = 0, *factory = 0, *sc = 0, *buf = 0, *view = 0;
    int hr = CALL(dev, 0, int (*)(void*, const GUID_*, void**))(dev, &IID_DXGIDevice, &dxdev); if (hr || !dxdev) { hex("QueryInterface(IDXGIDevice) failed: ", (U64)(U32)hr); ExitProcess(3); }
    hr = CALL(dxdev, 7, int (*)(void*, void**))(dxdev, &adapter); if (hr || !adapter) { hex("GetAdapter failed: ", (U64)(U32)hr); ExitProcess(4); }
    hr = CALL(adapter, 6, int (*)(void*, const GUID_*, void**))(adapter, &IID_DXGIFactory, &factory); if (hr || !factory) { hex("GetParent(factory) failed: ", (U64)(U32)hr); ExitProcess(5); }
    say("factory ok\n");
    SCDESC d = {1280, 720, 60, 1, 28, 0, 0, 1, 0, 0x20 /*render target output*/, 2, win, 1, 0 /*discard*/, 0};
    hr = CALL(factory, 10, int (*)(void*, void*, SCDESC*, void**))(factory, dev, &d, &sc); if (hr || !sc) { hex("CreateSwapChain failed: ", (U64)(U32)hr); ExitProcess(6); }
    say("swapchain ok\n");
    hr = CALL(sc, 9, int (*)(void*, U32, const GUID_*, void**))(sc, 0, &IID_Tex2D, &buf); if (hr || !buf) { hex("GetBuffer failed: ", (U64)(U32)hr); ExitProcess(7); }
    hr = CALL(dev, 9, int (*)(void*, void*, const void*, void**))(dev, buf, 0, &view); if (hr || !view) { hex("CreateRenderTargetView failed: ", (U64)(U32)hr); ExitProcess(8); }
    say("showing colours now\n");
    for (U32 i = 0; i < 1800; i++) {
        U32 a = i % 120; float t = (a < 60 ? a : 120 - a) / 60.0f;
        float c[4] = {t, 0.3f, 1.0f - t, 1.0f};
        CALL(ctx, 50, void (*)(void*, void*, const float*))(ctx, view, c);
        hr = CALL(sc, 8, int (*)(void*, U32, U32))(sc, 1, 0);
        if (hr < 0) { hex("Present failed: ", (U64)(U32)hr); ExitProcess(9); }
        if (i == 0) say("first Present worked\n");
        if (i % 60 == 59) hex("frames presented: ", (U64)(i + 1));
    }
    say("Presented 1800 frames\n");
    ExitProcess(0);
}
