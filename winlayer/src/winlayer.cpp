#include "winlayer.h"
#include <string>
#include <unordered_map>
#include <vector>
#include <ctime>
#include <cstring>
#include <mutex>

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))   // Windows programs call with the Windows convention
#else
#define WL_API
#endif

namespace {

// ---- Stage 1 functions: time and simple info (easy, no Android calls) ----
WL_API uint64_t wl_GetTickCount64() {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + ts.tv_nsec / 1000000ull;
}
WL_API int wl_QueryPerformanceCounter(int64_t* out) {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    *out = (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
    return 1;
}
WL_API int wl_QueryPerformanceFrequency(int64_t* out) { *out = 1000000000ll; return 1; }

std::unordered_map<std::string, void*>& table() {
    static std::unordered_map<std::string, void*> t = {
        {"kernel32.dll!gettickcount64",           (void*)&wl_GetTickCount64},
        {"kernel32.dll!queryperformancecounter",  (void*)&wl_QueryPerformanceCounter},
        {"kernel32.dll!queryperformancefrequency",(void*)&wl_QueryPerformanceFrequency},
    };
    return t;
}

std::mutex g_mu;
std::vector<std::string> g_missing;

std::string key(const char* dll, const char* name) {
    std::string k = std::string(dll) + "!" + name;
    for (auto& c : k) c = (char)tolower((unsigned char)c);
    return k;
}
} // namespace

extern "C" void* wl_resolve(const char* dll, const char* name) {
    std::string k = key(dll, name);
    auto it = table().find(k);
    if (it != table().end()) return it->second;
    std::lock_guard<std::mutex> lk(g_mu);
    g_missing.push_back(std::string(dll) + "!" + name);
    return nullptr;
}
extern "C" size_t wl_missing_count(void) { std::lock_guard<std::mutex> lk(g_mu); return g_missing.size(); }
extern "C" const char* wl_missing_at(size_t i) { std::lock_guard<std::mutex> lk(g_mu); return i < g_missing.size() ? g_missing[i].c_str() : nullptr; }
