/* A tiny DLL, to test loading game dlls. */
__declspec(dllimport) unsigned long long GetTickCount64(void);
static int g_attached = 0;
__declspec(dllexport) int AddNumbers(int a, int b) { return a + b; }
__declspec(dllexport) int GetAttachCount(void) { return g_attached; }
__declspec(dllexport) int CallsKernel(void) { return GetTickCount64() != 0; }
int __stdcall DllMain(void* h, unsigned reason, void* r) { (void)h; (void)r; if (reason == 1) g_attached++; return 1; }
