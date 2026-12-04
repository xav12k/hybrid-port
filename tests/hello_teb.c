/* Thread info block test (phone/runner only: needs the Windows gs register). Exit 0 = good. */
typedef unsigned long long U64; typedef unsigned int U32; typedef void* H;
__declspec(dllimport) int WriteFile(H, const void*, U32, U32*, void*);
__declspec(dllimport) H GetStdHandle(U32);
__declspec(dllimport) U32 lstrlenA(const char*);
__declspec(dllimport) void ExitProcess(U32);
__declspec(dllimport) U64 GetModuleHandleA(const char*);
__declspec(dllimport) U32 GetCurrentThreadId(void);
static void say(const char* s) { U32 w; WriteFile(GetStdHandle((U32)-11), s, lstrlenA(s), &w, 0); }
void start(void) {
    unsigned long long teb, self, peb, image, top, low; unsigned int tid;
    __asm__ volatile("movq %%gs:0x30, %0" : "=r"(teb));
    __asm__ volatile("movq %%gs:0x00, %0" : "=r"(self));
    __asm__ volatile("movq %%gs:0x60, %0" : "=r"(peb));
    __asm__ volatile("movq %%gs:0x08, %0" : "=r"(top));
    __asm__ volatile("movq %%gs:0x10, %0" : "=r"(low));
    __asm__ volatile("movl %%gs:0x48, %0" : "=r"(tid));
    if (teb == 0) ExitProcess(1);
    (void)self;
    if (!peb) ExitProcess(2);
    image = *(unsigned long long*)(peb + 0x10);
    if (image != GetModuleHandleA(0)) ExitProcess(3);
    int local = 0; if ((unsigned long long)&local >= top || (unsigned long long)&local < low) ExitProcess(4);   /* our stack is inside the stack range */
    if (tid != GetCurrentThreadId()) ExitProcess(5);
    say("Thread info block checks passed\n");
    ExitProcess(0);
}
