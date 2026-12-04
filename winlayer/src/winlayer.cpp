#include "winlayer.h"
#include <string>
#include <unordered_map>
#include <vector>
#include <ctime>
#include <cstring>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <malloc.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>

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


// ---- Stage 9+: basics every program needs (errors, console, files, memory, heap, TLS, locks) ----
thread_local uint32_t t_lasterr = 0;
uint64_t g_image_base = 0;
const uint32_t ERR_FILE_NOT_FOUND = 2, ERR_ACCESS = 5, ERR_INVALID_HANDLE = 6, ERR_NOMEM = 8, ERR_INVALID = 87;

WL_API uint32_t wl_GetLastError() { return t_lasterr; }
WL_API void wl_SetLastError(uint32_t e) { t_lasterr = e; }

// Handles: 0x100 + file descriptor. Standard handles map to fd 0/1/2.
inline int fd_of(uint64_t h) { return (h >= 0x100 && h < 0x100000) ? (int)(h - 0x100) : -1; }
WL_API uint64_t wl_GetStdHandle(uint32_t n) {
    switch (n) { case (uint32_t)-10: return 0x100; case (uint32_t)-11: return 0x101; case (uint32_t)-12: return 0x102; }
    t_lasterr = ERR_INVALID; return (uint64_t)-1;
}
WL_API int wl_WriteFile(uint64_t h, const void* buf, uint32_t n, uint32_t* written, void*) {
    int fd = fd_of(h); if (fd < 0) { t_lasterr = ERR_INVALID_HANDLE; return 0; }
    ssize_t r = write(fd, buf, n); if (r < 0) { t_lasterr = ERR_ACCESS; return 0; }
    if (written) *written = (uint32_t)r; return 1;
}
WL_API int wl_ReadFile(uint64_t h, void* buf, uint32_t n, uint32_t* got, void*) {
    int fd = fd_of(h); if (fd < 0) { t_lasterr = ERR_INVALID_HANDLE; return 0; }
    ssize_t r = read(fd, buf, n); if (r < 0) { t_lasterr = ERR_ACCESS; return 0; }
    if (got) *got = (uint32_t)r; return 1;
}
WL_API uint64_t wl_CreateFileA(const char* name, uint32_t access, uint32_t, void*, uint32_t disp, uint32_t, uint64_t) {
    std::string path = name ? name : "";
    for (auto& c : path) if (c == '\\') c = '/';
    int fl = ((access & 0x40000000) ? ((access & 0x80000000) ? O_RDWR : O_WRONLY) : O_RDONLY);
    switch (disp) {
        case 1: fl |= O_CREAT | O_EXCL; break;
        case 2: fl |= O_CREAT | O_TRUNC; break;
        case 3: break;
        case 4: fl |= O_CREAT; break;
        case 5: fl |= O_TRUNC; break;
        default: t_lasterr = ERR_INVALID; return (uint64_t)-1;
    }
    int fd = open(path.c_str(), fl, 0644);
    if (fd < 0) { t_lasterr = (errno == ENOENT) ? ERR_FILE_NOT_FOUND : ERR_ACCESS; return (uint64_t)-1; }
    return 0x100 + (uint64_t)fd;
}
WL_API int wl_CloseHandle(uint64_t h) {
    int fd = fd_of(h); if (fd < 3) return fd >= 0;   // never close the console
    return close(fd) == 0;
}
WL_API int wl_GetFileSizeEx(uint64_t h, int64_t* out) {
    int fd = fd_of(h); struct stat st;
    if (fd < 0 || fstat(fd, &st)) { t_lasterr = ERR_INVALID_HANDLE; return 0; }
    *out = st.st_size; return 1;
}

// Memory. (Host mmap for now; guest-run code in these pages is a later concern.)
std::mutex g_vm_mu;
std::unordered_map<uint64_t, size_t> g_vm;
WL_API void* wl_VirtualAlloc(void* addr, uint64_t size, uint32_t, uint32_t) {
    if (!size) { t_lasterr = ERR_INVALID; return nullptr; }
    size = (size + 4095) & ~4095ull;
    void* p = mmap(addr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { t_lasterr = ERR_NOMEM; return nullptr; }
    std::lock_guard<std::mutex> lk(g_vm_mu); g_vm[(uint64_t)p] = size; return p;
}
WL_API int wl_VirtualFree(void* addr, uint64_t size, uint32_t type) {
    std::lock_guard<std::mutex> lk(g_vm_mu);
    auto it = g_vm.find((uint64_t)addr);
    if (type & 0x8000) {                       // MEM_RELEASE
        if (it == g_vm.end()) { t_lasterr = ERR_INVALID; return 0; }
        munmap(addr, it->second); g_vm.erase(it); return 1;
    }
    return 1;                                  // MEM_DECOMMIT: keep it simple, keep the memory
}
// Heap: every heap handle is the same malloc arena for now.
WL_API uint64_t wl_GetProcessHeap() { return 0x5000; }
WL_API uint64_t wl_HeapCreate(uint32_t, uint64_t, uint64_t) { return 0x5000; }
WL_API int wl_HeapDestroy(uint64_t) { return 1; }
WL_API void* wl_HeapAlloc(uint64_t, uint32_t flags, uint64_t n) {
    void* p = (flags & 8) ? calloc(1, n ? n : 1) : malloc(n ? n : 1);
    if (!p) t_lasterr = ERR_NOMEM; return p;
}
WL_API void* wl_HeapReAlloc(uint64_t, uint32_t, void* p, uint64_t n) { return realloc(p, n ? n : 1); }
WL_API int wl_HeapFree(uint64_t, uint32_t, void* p) { free(p); return 1; }
WL_API uint64_t wl_HeapSize(uint64_t, uint32_t, void* p) { return p ? malloc_usable_size(p) : (uint64_t)-1; }

// Thread-local storage slots.
thread_local void* t_tls[64];
std::mutex g_tls_mu; bool g_tls_used[64];
WL_API uint32_t wl_TlsAlloc() {
    std::lock_guard<std::mutex> lk(g_tls_mu);
    for (uint32_t i = 0; i < 64; i++) if (!g_tls_used[i]) { g_tls_used[i] = true; return i; }
    return 0xFFFFFFFFu;
}
WL_API int wl_TlsFree(uint32_t i) { if (i >= 64) return 0; std::lock_guard<std::mutex> lk(g_tls_mu); g_tls_used[i] = false; return 1; }
WL_API void* wl_TlsGetValue(uint32_t i) { t_lasterr = 0; return i < 64 ? t_tls[i] : nullptr; }
WL_API int wl_TlsSetValue(uint32_t i, void* v) { if (i >= 64) return 0; t_tls[i] = v; return 1; }

// Locks: one real mutex per critical section (the struct is 40 bytes on Windows; we keep ours inside it).
struct CS { std::recursive_mutex* m; };
WL_API void wl_InitializeCriticalSection(CS* c) { c->m = new std::recursive_mutex(); }
WL_API int wl_InitializeCriticalSectionAndSpinCount(CS* c, uint32_t) { c->m = new std::recursive_mutex(); return 1; }
WL_API void wl_EnterCriticalSection(CS* c) { if (c->m) c->m->lock(); }
WL_API int wl_TryEnterCriticalSection(CS* c) { return c->m ? c->m->try_lock() : 0; }
WL_API void wl_LeaveCriticalSection(CS* c) { if (c->m) c->m->unlock(); }
WL_API void wl_DeleteCriticalSection(CS* c) { delete c->m; c->m = nullptr; }

// Process / system info.
WL_API uint64_t wl_GetModuleHandleA(const char* name) { return name ? 0 : g_image_base; }
WL_API const char* wl_GetCommandLineA() { return "game.exe"; }
WL_API uint32_t wl_GetCurrentThreadId() { return (uint32_t)syscall(SYS_gettid); }
WL_API uint32_t wl_GetCurrentProcessId() { return (uint32_t)getpid(); }
WL_API uint64_t wl_GetCurrentProcess() { return (uint64_t)-1; }
WL_API void wl_Sleep(uint32_t ms) { usleep(ms * 1000u); }
WL_API void wl_ExitProcess(uint32_t code) { fflush(nullptr); _exit((int)(code & 0xff)); }
WL_API uint32_t wl_lstrlenA(const char* s) { return s ? (uint32_t)strlen(s) : 0; }
struct SYSINFO { uint16_t arch, res; uint32_t page; uint64_t minaddr, maxaddr, mask; uint32_t nproc, type, gran; uint16_t lvl, rev; };
WL_API void wl_GetSystemInfo(SYSINFO* si) {
    memset(si, 0, sizeof *si); si->arch = 9; si->page = 4096; si->minaddr = 0x10000; si->maxaddr = 0x7FFFFFFEFFFFull;
    long n = sysconf(_SC_NPROCESSORS_ONLN); si->nproc = n > 0 ? (uint32_t)n : 1; si->mask = (1ull << si->nproc) - 1;
    si->type = 8664; si->gran = 65536;
}

std::unordered_map<std::string, void*>& table() {
    static std::unordered_map<std::string, void*> t = {
        {"kernel32.dll!gettickcount64",           (void*)&wl_GetTickCount64},
        {"kernel32.dll!queryperformancecounter",  (void*)&wl_QueryPerformanceCounter},
        {"kernel32.dll!queryperformancefrequency",(void*)&wl_QueryPerformanceFrequency},
        {"kernel32.dll!getlasterror",(void*)&wl_GetLastError},{"kernel32.dll!setlasterror",(void*)&wl_SetLastError},
        {"kernel32.dll!getstdhandle",(void*)&wl_GetStdHandle},{"kernel32.dll!writefile",(void*)&wl_WriteFile},
        {"kernel32.dll!readfile",(void*)&wl_ReadFile},{"kernel32.dll!createfilea",(void*)&wl_CreateFileA},
        {"kernel32.dll!closehandle",(void*)&wl_CloseHandle},{"kernel32.dll!getfilesizeex",(void*)&wl_GetFileSizeEx},
        {"kernel32.dll!virtualalloc",(void*)&wl_VirtualAlloc},{"kernel32.dll!virtualfree",(void*)&wl_VirtualFree},
        {"kernel32.dll!getprocessheap",(void*)&wl_GetProcessHeap},{"kernel32.dll!heapcreate",(void*)&wl_HeapCreate},
        {"kernel32.dll!heapdestroy",(void*)&wl_HeapDestroy},{"kernel32.dll!heapalloc",(void*)&wl_HeapAlloc},
        {"kernel32.dll!heaprealloc",(void*)&wl_HeapReAlloc},{"kernel32.dll!heapfree",(void*)&wl_HeapFree},
        {"kernel32.dll!heapsize",(void*)&wl_HeapSize},
        {"kernel32.dll!tlsalloc",(void*)&wl_TlsAlloc},{"kernel32.dll!tlsfree",(void*)&wl_TlsFree},
        {"kernel32.dll!tlsgetvalue",(void*)&wl_TlsGetValue},{"kernel32.dll!tlssetvalue",(void*)&wl_TlsSetValue},
        {"kernel32.dll!initializecriticalsection",(void*)&wl_InitializeCriticalSection},
        {"kernel32.dll!initializecriticalsectionandspincount",(void*)&wl_InitializeCriticalSectionAndSpinCount},
        {"kernel32.dll!entercriticalsection",(void*)&wl_EnterCriticalSection},
        {"kernel32.dll!tryentercriticalsection",(void*)&wl_TryEnterCriticalSection},
        {"kernel32.dll!leavecriticalsection",(void*)&wl_LeaveCriticalSection},
        {"kernel32.dll!deletecriticalsection",(void*)&wl_DeleteCriticalSection},
        {"kernel32.dll!getmodulehandlea",(void*)&wl_GetModuleHandleA},{"kernel32.dll!getcommandlinea",(void*)&wl_GetCommandLineA},
        {"kernel32.dll!getcurrentthreadid",(void*)&wl_GetCurrentThreadId},{"kernel32.dll!getcurrentprocessid",(void*)&wl_GetCurrentProcessId},
        {"kernel32.dll!getcurrentprocess",(void*)&wl_GetCurrentProcess},{"kernel32.dll!sleep",(void*)&wl_Sleep},
        {"kernel32.dll!exitprocess",(void*)&wl_ExitProcess},{"kernel32.dll!lstrlena",(void*)&wl_lstrlenA},
        {"kernel32.dll!getsysteminfo",(void*)&wl_GetSystemInfo},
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

extern "C" void wl_set_image_base(uint64_t b) { g_image_base = b; }
