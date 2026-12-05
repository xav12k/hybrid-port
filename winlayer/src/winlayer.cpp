#include "winlayer.h"
#include <string>
#include <unordered_map>
#include <vector>
#include <ctime>
#include <cstring>
#include <mutex>
#include <memory>
#include <condition_variable>
#include <chrono>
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

extern "C" void wl_crt_register(void (*reg)(const char*, void*));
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

bool close_obj(uint64_t h);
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
bool close_sem(uint64_t h);
WL_API int wl_CloseHandle(uint64_t h) {
    if (h >= 0x300000 && h < 0x400000) return close_sem(h);
    if (h >= 0x200000) return close_obj(h);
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
bool known_dll(const char* n);
WL_API uint64_t wl_GetModuleHandleA(const char* name) {
    if (!name) return g_image_base;
    if (known_dll(name)) return 0x7000;
    t_lasterr = 126; return 0;
}
WL_API const char* wl_GetCommandLineA() { return "game.exe"; }
WL_API uint32_t wl_GetCurrentThreadId() { return (uint32_t)syscall(SYS_gettid); }
WL_API uint32_t wl_GetCurrentProcessId() { return (uint32_t)getpid(); }
WL_API uint64_t wl_GetCurrentProcess() { return (uint64_t)-1; }
WL_API void wl_Sleep(uint32_t ms) { usleep(ms * 1000u); }
WL_API void wl_ExitProcess(uint32_t code) { if (getenv("HYBRID_HOOK_DIR")) fprintf(stderr, "== program finished, code %u ==\n", code); fflush(nullptr); _exit((int)(code & 0xff)); }
WL_API uint32_t wl_lstrlenA(const char* s) { return s ? (uint32_t)strlen(s) : 0; }
struct SYSINFO { uint16_t arch, res; uint32_t page; uint64_t minaddr, maxaddr, mask; uint32_t nproc, type, gran; uint16_t lvl, rev; };
WL_API void wl_GetSystemInfo(SYSINFO* si) {
    memset(si, 0, sizeof *si); si->arch = 9; si->page = 4096; si->minaddr = 0x10000; si->maxaddr = 0x7FFFFFFEFFFFull;
    long n = sysconf(_SC_NPROCESSORS_ONLN); si->nproc = n > 0 ? (uint32_t)n : 1; si->mask = (1ull << si->nproc) - 1;
    si->type = 8664; si->gran = 65536;
}

// ---- Phase 3, batch 2: threads, events, waits, text conversion, modules, time ----
wl_stub_maker_t g_stub_maker = nullptr;
wl_thread_spawner_t g_spawner = nullptr;

struct Obj { bool is_thread = false, manual = false, signaled = false; uint32_t exit_code = 259; std::mutex m; std::condition_variable cv; };
std::mutex g_obj_mu;
std::unordered_map<uint64_t, std::shared_ptr<Obj>> g_objs;
uint64_t g_next_obj = 0x200000;
bool close_obj(uint64_t h) { std::lock_guard<std::mutex> lk(g_obj_mu); return g_objs.erase(h) ? 1 : 0; }
uint64_t add_obj(std::shared_ptr<Obj> o) { std::lock_guard<std::mutex> lk(g_obj_mu); uint64_t h = g_next_obj; g_next_obj += 4; g_objs[h] = o; return h; }
std::shared_ptr<Obj> get_obj(uint64_t h) { std::lock_guard<std::mutex> lk(g_obj_mu); auto it = g_objs.find(h); return it == g_objs.end() ? nullptr : it->second; }

WL_API uint64_t wl_CreateEventA(void*, int manual, int initial, const char*) {
    auto o = std::make_shared<Obj>(); o->manual = manual; o->signaled = initial; return add_obj(o);
}
WL_API int wl_SetEvent(uint64_t h) { auto o = get_obj(h); if (!o) { t_lasterr = ERR_INVALID_HANDLE; return 0; } { std::lock_guard<std::mutex> lk(o->m); o->signaled = true; } o->cv.notify_all(); return 1; }
WL_API int wl_ResetEvent(uint64_t h) { auto o = get_obj(h); if (!o) { t_lasterr = ERR_INVALID_HANDLE; return 0; } std::lock_guard<std::mutex> lk(o->m); o->signaled = false; return 1; }
WL_API uint32_t wl_WaitForSingleObjectEx(uint64_t h, uint32_t ms, int);
WL_API uint32_t wl_WaitForSingleObject(uint64_t h, uint32_t ms) {
    if (h >= 0x300000 && h < 0x400000) return wl_WaitForSingleObjectEx(h, ms, 0);   // semaphores (the C++ runtime's mutexes wait on these)
    auto o = get_obj(h); if (!o) { t_lasterr = ERR_INVALID_HANDLE; return 0xFFFFFFFFu; }
    std::unique_lock<std::mutex> lk(o->m);
    auto ready = [&] { return o->signaled; };
    if (ms == 0xFFFFFFFFu) o->cv.wait(lk, ready);
    else if (!o->cv.wait_for(lk, std::chrono::milliseconds(ms), ready)) return 0x102;   // WAIT_TIMEOUT
    if (!o->manual && !o->is_thread) o->signaled = false;                              // auto-reset event
    return 0;
}
long sem_count(uint64_t h);
bool sem_take(uint64_t h);
WL_API uint32_t wl_WaitForMultipleObjects(uint32_t n, const uint64_t* hs, int all, uint32_t ms) {
    auto start = std::chrono::steady_clock::now();
    for (;;) {
        uint32_t ready = 0, first = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < n; i++) {
            if (hs[i] >= 0x300000 && hs[i] < 0x400000) { if (sem_count(hs[i]) > 0) { ready++; if (first == 0xFFFFFFFFu) first = i; } else if (sem_count(hs[i]) < 0) { t_lasterr = ERR_INVALID_HANDLE; return 0xFFFFFFFFu; } continue; }
            auto o = get_obj(hs[i]); if (!o) { t_lasterr = ERR_INVALID_HANDLE; return 0xFFFFFFFFu; }
            std::lock_guard<std::mutex> lk(o->m);
            if (o->signaled) { ready++; if (first == 0xFFFFFFFFu) first = i; }
        }
        if (all ? ready == n : ready > 0) {
            for (uint32_t i = 0; i < n; i++) {
                if (hs[i] >= 0x300000 && hs[i] < 0x400000) { if (!all && i != first) continue; if (!sem_take(hs[i])) { ready = 0; } continue; }
                if (!all && i != first) continue;   // only the one that satisfied the wait is consumed
                auto o = get_obj(hs[i]); std::lock_guard<std::mutex> lk(o->m); if (o->signaled && !o->manual && !o->is_thread) o->signaled = false;
            }
            return all ? 0 : first;
        }
        if (ms != 0xFFFFFFFFu && std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(ms)) return 0x102;
        usleep(500);
    }
}
WL_API uint64_t wl_CreateThread(void*, uint64_t, uint64_t entry, uint64_t param, uint32_t, uint32_t* tid) {
    if (!g_spawner) { t_lasterr = ERR_INVALID; return 0; }
    auto o = std::make_shared<Obj>(); o->is_thread = true;
    uint64_t h = add_obj(o);
    if (tid) *tid = (uint32_t)h;
    g_spawner(entry, param, new std::shared_ptr<Obj>(o));
    return h;
}
WL_API int wl_GetExitCodeThread(uint64_t h, uint32_t* code) { auto o = get_obj(h); if (!o) return 0; std::lock_guard<std::mutex> lk(o->m); *code = o->exit_code; return 1; }
WL_API int wl_SwitchToThread() { sched_yield(); return 1; }
WL_API int wl_SetThreadPriority(uint64_t, int) { return 1; }

// Text conversion. We treat every "ANSI" code page as UTF-8 (fine for file names and our own text).
WL_API int wl_MultiByteToWideChar(uint32_t, uint32_t, const char* s, int n, uint16_t* out, int outn) {
    if (n < 0) n = (int)strlen(s) + 1;
    int w = 0;
    for (int i = 0; i < n;) {
        uint32_t c = (uint8_t)s[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (len == 1) { if (c >= 0x80) c = 0xFFFD; }
        else { if (i + len > n) { c = 0xFFFD; len = 1; } else { c &= (0xFF >> (len + 1)); for (int k = 1; k < len; k++) c = (c << 6) | ((uint8_t)s[i + k] & 0x3F); } }
        i += len;
        int units = c >= 0x10000 ? 2 : 1;
        if (out) { if (w + units > outn) { t_lasterr = 122; return 0; } if (units == 2) { c -= 0x10000; out[w] = 0xD800 + (c >> 10); out[w + 1] = 0xDC00 + (c & 0x3FF); } else out[w] = (uint16_t)c; }
        w += units;
    }
    return w;
}
WL_API int wl_WideCharToMultiByte(uint32_t, uint32_t, const uint16_t* s, int n, char* out, int outn, const char*, int*) {
    if (n < 0) { n = 0; while (s[n]) n++; n++; }
    int w = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00); i++; }
        uint8_t b[4]; int len;
        if (c < 0x80) { b[0] = c; len = 1; }
        else if (c < 0x800) { b[0] = 0xC0 | (c >> 6); b[1] = 0x80 | (c & 0x3F); len = 2; }
        else if (c < 0x10000) { b[0] = 0xE0 | (c >> 12); b[1] = 0x80 | ((c >> 6) & 0x3F); b[2] = 0x80 | (c & 0x3F); len = 3; }
        else { b[0] = 0xF0 | (c >> 18); b[1] = 0x80 | ((c >> 12) & 0x3F); b[2] = 0x80 | ((c >> 6) & 0x3F); b[3] = 0x80 | (c & 0x3F); len = 4; }
        if (out) { if (w + len > outn) { t_lasterr = 122; return 0; } memcpy(out + w, b, len); }
        w += len;
    }
    return w;
}
WL_API uint32_t wl_GetACP() { return 65001; }
WL_API uint32_t wl_GetEnvironmentVariableA(const char* name, char* buf, uint32_t n) {
    const char* v = name ? getenv(name) : nullptr;
    if (!v) { t_lasterr = 203; return 0; }
    uint32_t len = (uint32_t)strlen(v);
    if (len + 1 > n) return len + 1;
    memcpy(buf, v, len + 1); return len;
}
WL_API uint32_t wl_GetModuleFileNameA(uint64_t, char* buf, uint32_t n) {
    const char* nm = "C:\\game\\game.exe"; uint32_t len = (uint32_t)strlen(nm);
    if (len + 1 > n) { t_lasterr = 122; return 0; }
    memcpy(buf, nm, len + 1); return len;
}
// Modules: only our own Windows layer exists, so every known system DLL name maps to one fake handle.
bool known_dll(const char* n) {
    std::string s = n ? n : ""; for (auto& c : s) c = (char)tolower((unsigned char)c);
    static const char* ok[] = {"kernel32", "kernel32.dll", "kernelbase", "kernelbase.dll", "user32", "user32.dll", "ntdll", "ntdll.dll", "advapi32", "advapi32.dll"};
    for (auto* k : ok) if (s == k) return true;
    return false;
}
wl_dll_load_t g_dll_load = nullptr; wl_dll_getproc_t g_dll_getproc = nullptr;
WL_API uint64_t wl_LoadLibraryA(const char* n) {
    if (known_dll(n)) return 0x7000;
    if (g_dll_load) { uint64_t h = g_dll_load(n); if (h) return h; }
    t_lasterr = 126; return 0;
}
void* wl_resolve_any(const char* name);   // defined below, after the table
WL_API void* wl_GetProcAddress(uint64_t h, const char* name) {
    if ((uint64_t)name < 0x10000) { t_lasterr = 127; return nullptr; }
    if (h != 0x7000 && g_dll_getproc) { void* p = g_dll_getproc(h, name); if (!p) t_lasterr = 127; return p; }
    void* fn = wl_resolve_any(name);
    if (!fn) { t_lasterr = 127; return nullptr; }
    return g_stub_maker ? g_stub_maker(fn) : fn;
}
WL_API int wl_FreeLibrary(uint64_t) { return 1; }

// Time and misc.
WL_API void wl_GetSystemTimeAsFileTime(uint64_t* ft) {
    timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    *ft = ((uint64_t)ts.tv_sec + 11644473600ull) * 10000000ull + ts.tv_nsec / 100;
}
WL_API int wl_IsDebuggerPresent() { return 0; }
WL_API void wl_OutputDebugStringA(const char* s) { if (s) fprintf(stderr, "[game debug] %s", s); }
WL_API void* wl_SetUnhandledExceptionFilter(void*) { return nullptr; }
WL_API uint32_t wl_GetCurrentProcessorNumber() { return 0; }

// Semaphores, waits with Ex, _beginthreadex.
struct Sem { std::mutex m; std::condition_variable cv; long count = 0, max = 0x7FFFFFFF; };
std::mutex g_sem_mu; std::unordered_map<uint64_t, std::shared_ptr<Sem>> g_sems;
WL_API uint64_t wl_CreateSemaphoreA(void*, int32_t initial, int32_t maxc, const char*) {
    auto sm = std::make_shared<Sem>(); sm->count = initial; sm->max = maxc;
    std::lock_guard<std::mutex> lk(g_sem_mu); static uint64_t n = 0x300000; uint64_t h = n; n += 4; g_sems[h] = sm; return h;
}
WL_API int wl_ReleaseSemaphore(uint64_t h, int32_t n, int32_t* prev) {
    std::shared_ptr<Sem> sm; { std::lock_guard<std::mutex> lk(g_sem_mu); auto it = g_sems.find(h); if (it == g_sems.end()) { t_lasterr = ERR_INVALID_HANDLE; return 0; } sm = it->second; }
    { std::lock_guard<std::mutex> lk(sm->m); if (prev) *prev = (int32_t)sm->count; if (sm->count + n > sm->max) { t_lasterr = 298; return 0; } sm->count += n; }
    sm->cv.notify_all(); return 1;
}
long sem_count(uint64_t h) { std::shared_ptr<Sem> sm; { std::lock_guard<std::mutex> lk(g_sem_mu); auto it = g_sems.find(h); if (it == g_sems.end()) return -1; sm = it->second; } std::lock_guard<std::mutex> lk(sm->m); return sm->count; }
bool sem_take(uint64_t h) { std::shared_ptr<Sem> sm; { std::lock_guard<std::mutex> lk(g_sem_mu); auto it = g_sems.find(h); if (it == g_sems.end()) return false; sm = it->second; } std::lock_guard<std::mutex> lk(sm->m); if (sm->count <= 0) return false; sm->count--; return true; }
bool close_sem(uint64_t h) { std::lock_guard<std::mutex> lk(g_sem_mu); return g_sems.erase(h) ? 1 : 0; }
WL_API uint32_t wl_WaitForSingleObjectEx(uint64_t h, uint32_t ms, int) {
    if (h >= 0x300000 && h < 0x400000) {
        std::shared_ptr<Sem> sm; { std::lock_guard<std::mutex> lk(g_sem_mu); auto it = g_sems.find(h); if (it == g_sems.end()) return 0xFFFFFFFFu; sm = it->second; }
        std::unique_lock<std::mutex> lk(sm->m); auto ready = [&] { return sm->count > 0; };
        if (ms == 0xFFFFFFFFu) sm->cv.wait(lk, ready); else if (!sm->cv.wait_for(lk, std::chrono::milliseconds(ms), ready)) return 0x102;
        sm->count--; return 0;
    }
    return wl_WaitForSingleObject(h, ms);
}
WL_API uint64_t wl_beginthreadex(void* sec, uint32_t stack, uint64_t entry, uint64_t arg, uint32_t flags, uint32_t* tid) { return wl_CreateThread(sec, stack, entry, arg, flags, tid); }

// Machine code that must run inside the program.
std::unordered_map<std::string, std::vector<uint8_t>>& blobs() {
    static std::unordered_map<std::string, std::vector<uint8_t>> b = {
        // _initterm(begin, end): call every non-null function pointer in [begin, end)
        {"_initterm", {0x53, 0x56, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCB, 0x48, 0x89, 0xD6,
                       0x48, 0x39, 0xF3, 0x73, 0x10, 0x48, 0x8B, 0x03, 0x48, 0x85, 0xC0, 0x74, 0x02, 0xFF, 0xD0, 0x48, 0x83, 0xC3, 0x08, 0xEB, 0xEB,
                       0x31, 0xC0, 0x48, 0x83, 0xC4, 0x28, 0x5E, 0x5B, 0xC3}},
        // _endthreadex(code): mov eax,ecx ; hlt   (the runner treats hlt as "this thread is finished")
        {"_endthreadex", {0x89, 0xC8, 0xF4}},
    };
    return b;
}

std::unordered_map<std::string, void*>* g_table = nullptr;
std::unordered_map<void*, int> g_fpkind;
void reg_fn(const char* name0, void* fn) {
    std::string nm = name0; int kind = 0;
    if (nm.size() > 2 && nm[nm.size() - 2] == ':') { kind = nm.back() == 'f' ? 1 : 2; nm.resize(nm.size() - 2); }
    if (kind) g_fpkind[fn] = kind;
    std::string k = std::string("kernel32.dll!") + nm;
    for (auto& c : k) c = (char)tolower((unsigned char)c);
    (*g_table)[k] = fn;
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
        {"kernel32.dll!createeventa",(void*)&wl_CreateEventA},{"kernel32.dll!setevent",(void*)&wl_SetEvent},
        {"kernel32.dll!resetevent",(void*)&wl_ResetEvent},{"kernel32.dll!waitforsingleobject",(void*)&wl_WaitForSingleObject},
        {"kernel32.dll!waitformultipleobjects",(void*)&wl_WaitForMultipleObjects},{"kernel32.dll!createthread",(void*)&wl_CreateThread},
        {"kernel32.dll!getexitcodethread",(void*)&wl_GetExitCodeThread},{"kernel32.dll!switchtothread",(void*)&wl_SwitchToThread},
        {"kernel32.dll!setthreadpriority",(void*)&wl_SetThreadPriority},
        {"kernel32.dll!multibytetowidechar",(void*)&wl_MultiByteToWideChar},{"kernel32.dll!widechartomultibyte",(void*)&wl_WideCharToMultiByte},
        {"kernel32.dll!getacp",(void*)&wl_GetACP},{"kernel32.dll!getenvironmentvariablea",(void*)&wl_GetEnvironmentVariableA},
        {"kernel32.dll!getmodulefilenamea",(void*)&wl_GetModuleFileNameA},{"kernel32.dll!loadlibrarya",(void*)&wl_LoadLibraryA},
        {"kernel32.dll!getprocaddress",(void*)&wl_GetProcAddress},{"kernel32.dll!freelibrary",(void*)&wl_FreeLibrary},
        {"kernel32.dll!getsystemtimeasfiletime",(void*)&wl_GetSystemTimeAsFileTime},{"kernel32.dll!isdebuggerpresent",(void*)&wl_IsDebuggerPresent},
        {"kernel32.dll!outputdebugstringa",(void*)&wl_OutputDebugStringA},{"kernel32.dll!setunhandledexceptionfilter",(void*)&wl_SetUnhandledExceptionFilter},
        {"kernel32.dll!getcurrentprocessornumber",(void*)&wl_GetCurrentProcessorNumber},
        {"kernel32.dll!createsemaphorea",(void*)&wl_CreateSemaphoreA},{"kernel32.dll!releasesemaphore",(void*)&wl_ReleaseSemaphore},
        {"kernel32.dll!waitforsingleobjectex",(void*)&wl_WaitForSingleObjectEx},{"kernel32.dll!_beginthreadex",(void*)&wl_beginthreadex},
    };
    static bool once = false;
    if (!once) { once = true; g_table = &t; wl_crt_register(&reg_fn); }
    return t;
}

std::mutex g_mu;
std::vector<std::string> g_missing;

std::string key(const char* dll, const char* name) {
    std::string k = std::string(dll) + "!" + name;
    for (auto& c : k) c = (char)tolower((unsigned char)c);
    return k;
}
void* wl_resolve_any(const char* name) {
    auto it = table().find(key("kernel32.dll", name));
    return it == table().end() ? nullptr : it->second;
}
} // namespace

extern "C" void* wl_resolve(const char* dll, const char* name) {
    std::string k = key(dll, name);
    auto it = table().find(k);
    if (it != table().end()) return it->second;
    // Many system dlls (api-ms-win-*, kernelbase, ...) re-export kernel32 functions: look by function name only.
    if (void* fn = wl_resolve_any(name)) return fn;
    std::lock_guard<std::mutex> lk(g_mu);
    g_missing.push_back(std::string(dll) + "!" + name);
    return nullptr;
}
extern "C" size_t wl_missing_count(void) { std::lock_guard<std::mutex> lk(g_mu); return g_missing.size(); }
extern "C" const char* wl_missing_at(size_t i) { std::lock_guard<std::mutex> lk(g_mu); return i < g_missing.size() ? g_missing[i].c_str() : nullptr; }

extern "C" void wl_set_image_base(uint64_t b) { g_image_base = b; }
extern "C" void wl_set_stub_maker(wl_stub_maker_t f) { g_stub_maker = f; }
extern "C" void wl_set_thread_spawner(wl_thread_spawner_t f) { g_spawner = f; }
extern "C" void wl_thread_done(void* token, uint32_t code) {
    auto* sp = (std::shared_ptr<Obj>*)token;
    { std::lock_guard<std::mutex> lk((*sp)->m); (*sp)->exit_code = code; (*sp)->signaled = true; }
    (*sp)->cv.notify_all();
    delete sp;
}
extern "C" void wl_set_dll_hooks(wl_dll_load_t l, wl_dll_getproc_t g) { g_dll_load = l; g_dll_getproc = g; }
extern "C" const uint8_t* wl_resolve_code(const char*, const char* name, size_t* len) {
    std::string k = name; for (auto& c : k) c = (char)tolower((unsigned char)c);
    auto it = blobs().find(k); if (it == blobs().end()) return nullptr;
    *len = it->second.size(); return it->second.data();
}
extern "C" uint64_t wl_resolve_module_handle(const char* name) {
    if (!name) return g_image_base;
    if (known_dll(name)) return 0x7000;
    return 0;
}
extern "C" void wl_set_last_error(uint32_t e) { t_lasterr = e; }
extern "C" int wl_fp_kind(void* fn) { auto it = g_fpkind.find(fn); return it == g_fpkind.end() ? 0 : it->second; }

// Reverse lookup (function pointer -> "dll!name"), used only for call tracing.
extern "C" const char* wl_name_of(void* fn) {
    static std::unordered_map<void*, std::string> rev;
    static bool built = false;
    static std::mutex mu; std::lock_guard<std::mutex> lk(mu);
    if (!built) { built = true; for (auto& kv : table()) rev.emplace(kv.second, kv.first); }
    auto it = rev.find(fn); return it == rev.end() ? nullptr : it->second.c_str();
}
