/* Direct3D 11 through DXVK on the phone's GPU: clear a texture, copy it to a CPU-readable one, read a pixel back. Exit 0 = good. */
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
typedef struct { U32 w, h, mips, array, format, sc, sq, usage, bind, cpu, misc; } TEXDESC;
typedef struct { void* data; U32 rowpitch, depthpitch; } MAPPED;
#define VT(o) (*(void***)(o))
#define CALL(o, idx, type) ((type)VT(o)[idx])
void start(void) {
    H d3 = LoadLibraryA("d3d11.dll"); if (!d3) ExitProcess(1);
    int (*create)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**) = (int (*)(void*, U32, H, U32, const U32*, U32, U32, void**, U32*, void**))GetProcAddress(d3, "D3D11CreateDevice");
    static const U32 levels[] = {0xb100, 0xb000};
    void* dev = 0; void* ctx = 0; U32 got = 0;
    if (create(0, 1, 0, 0, levels, 2, 7, &dev, &got, &ctx) != 0) ExitProcess(2);
    say("device ok\n");
    TEXDESC rt = {64, 64, 1, 1, 28 /*R8G8B8A8_UNORM*/, 1, 0, 0 /*default*/, 0x20 /*render target*/, 0, 0};
    TEXDESC st = {64, 64, 1, 1, 28, 1, 0, 3 /*staging*/, 0, 0x20000 /*cpu read*/, 0};
    void *tex = 0, *stage = 0, *view = 0;
    int hr = CALL(dev, 5, int (*)(void*, const TEXDESC*, const void*, void**))(dev, &rt, 0, &tex); if (hr || !tex) { hex("CreateTexture2D(rt) failed: ", (U64)(U32)hr); ExitProcess(3); }
    hr = CALL(dev, 5, int (*)(void*, const TEXDESC*, const void*, void**))(dev, &st, 0, &stage); if (hr || !stage) { hex("CreateTexture2D(staging) failed: ", (U64)(U32)hr); ExitProcess(4); }
    hr = CALL(dev, 9, int (*)(void*, void*, const void*, void**))(dev, tex, 0, &view); if (hr || !view) { hex("CreateRenderTargetView failed: ", (U64)(U32)hr); ExitProcess(5); }
    say("resources ok\n");
    static const U32 color[4] = {0x3f800000, 0x3f000000, 0, 0x3f800000};   /* 1.0, 0.5, 0.0, 1.0 */
    CALL(ctx, 50, void (*)(void*, void*, const U32*))(ctx, view, color);          /* ClearRenderTargetView */
    CALL(ctx, 47, void (*)(void*, void*, void*))(ctx, stage, tex);                /* CopyResource */
    MAPPED m = {0, 0, 0};
    hr = CALL(ctx, 14, int (*)(void*, void*, U32, U32, U32, MAPPED*))(ctx, stage, 0, 1 /*read*/, 0, &m);   /* Map */
    if (hr || !m.data) { hex("Map failed: ", (U64)(U32)hr); ExitProcess(6); }
    unsigned char* p = (unsigned char*)m.data + 10 * m.rowpitch + 10 * 4;
    hex("pixel (r,g,b,a) packed: ", (U64)(p[0] | (p[1] << 8) | (p[2] << 16) | ((U32)p[3] << 24)));
    if (p[0] != 255 || p[1] < 126 || p[1] > 129 || p[2] != 0 || p[3] != 255) ExitProcess(7);
    say("Direct3D 11 clear and read-back worked on the phone's GPU\n");
    ExitProcess(0);
}
