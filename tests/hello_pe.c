/* Tiny free Windows x64 test program. No CRT. Returns 0 if the layer works. */
__declspec(dllimport) unsigned long long GetTickCount64(void);
__declspec(dllimport) int QueryPerformanceCounter(long long* p);
__declspec(dllimport) int QueryPerformanceFrequency(long long* p);

int start(void) {
    long long f = 0, a = 0, b = 0;
    if (!QueryPerformanceFrequency(&f) || f <= 0) return 1;
    if (!QueryPerformanceCounter(&a)) return 2;
    unsigned long long t1 = GetTickCount64();
    unsigned long long t2 = GetTickCount64();
    if (t2 < t1) return 3;
    if (!QueryPerformanceCounter(&b)) return 4;
    if (b < a) return 5;
    return 0;
}
