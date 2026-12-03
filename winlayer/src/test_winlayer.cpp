#include "winlayer.h"
#include <cstdio>
#include <cstdint>
typedef uint64_t (*TickFn)();
int main() {
    auto f = (TickFn)wl_resolve("KERNEL32.dll", "GetTickCount64");
    if (!f) { puts("FAIL: GetTickCount64 missing"); return 1; }
    uint64_t a = f(); uint64_t b = f();
    if (b < a) { puts("FAIL: time went backwards"); return 1; }
    if (wl_resolve("KERNEL32.dll", "CreateFileW")) { puts("FAIL: should be missing"); return 1; }
    if (wl_missing_count() != 1) { puts("FAIL: missing list wrong"); return 1; }
    puts("PASS");
    return 0;
}
