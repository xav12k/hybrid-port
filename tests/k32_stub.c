/* Only used to make an import library for the test program. Never run. */
unsigned long long GetTickCount64(void) { return 0; }
int QueryPerformanceCounter(long long* p) { (void)p; return 0; }
int QueryPerformanceFrequency(long long* p) { (void)p; return 0; }
