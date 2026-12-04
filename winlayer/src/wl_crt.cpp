// C runtime (what api-ms-win-crt-*.dll / ucrtbase provide), extra kernel32/user32/advapi32 pieces.
// Written from scratch on top of the host C library. Registered into the layer table by wl_crt_register().
#include "winlayer.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <cwctype>
#include <cctype>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif
typedef uint64_t U64; typedef uint32_t U32; typedef uint16_t U16;
extern "C" void wl_set_last_error(uint32_t e);

namespace {
// ---------- UTF-8 <-> UTF-16 ----------
std::string to8(const U16* s, int n = -1) {
    std::string o;
    for (int i = 0; (n < 0 ? s[i] != 0 : i < n); i++) {
        U32 c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && (n < 0 || i + 1 < n) && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00); i++; }
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
        else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 0x3F)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    }
    return o;
}
std::vector<U16> to16(const char* s) {
    std::vector<U16> o;
    for (size_t i = 0; s[i];) {
        U32 c = (uint8_t)s[i]; int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (len > 1) { c &= (0xFF >> (len + 1)); for (int k = 1; k < len; k++) c = (c << 6) | ((uint8_t)s[i + k] & 0x3F); } else if (c >= 0x80) c = 0xFFFD;
        i += len;
        if (c >= 0x10000) { c -= 0x10000; o.push_back(0xD800 + (c >> 10)); o.push_back(0xDC00 + (c & 0x3FF)); } else o.push_back((U16)c);
    }
    o.push_back(0);
    return o;
}
std::string path8(const U16* w) { std::string p = to8(w); for (auto& c : p) if (c == '\\') c = '/'; return p; }

// ---------- printf engine (Windows argument array: one 8-byte slot per argument) ----------
void ms_format(std::string& out, const char* f, const U64* args, bool wide_mode) {
    int ai = 0;
    auto next = [&]() -> U64 { return args[ai++]; };
    while (*f) {
        if (*f != '%') { out += *f++; continue; }
        f++;
        if (*f == '%') { out += '%'; f++; continue; }
        std::string flags; while (strchr("-+ #0", *f) && *f) flags += *f++;
        std::string width; if (*f == '*') { int w = (int)next(); if (w < 0) { flags += '-'; w = -w; } width = std::to_string(w); f++; } else while (isdigit((unsigned char)*f)) width += *f++;
        std::string prec; bool has_prec = false;
        if (*f == '.') { has_prec = true; f++; if (*f == '*') { int p = (int)next(); if (p >= 0) prec = std::to_string(p); else has_prec = false; f++; } else while (isdigit((unsigned char)*f)) prec += *f++; if (has_prec && prec.empty()) prec = "0"; }
        int sz = 0;  // 0 = int(32), 1 = long long(64), -1 = short, -2 = char, 2 = wide (l), 3 = narrow (h) for strings
        std::string len;
        for (;;) {
            if (f[0] == 'h' && f[1] == 'h') { sz = -2; f += 2; }
            else if (f[0] == 'h') { sz = -1; f++; }
            else if (f[0] == 'l' && f[1] == 'l') { sz = 1; f += 2; }
            else if (f[0] == 'l') { sz = 2; f++; }
            else if (f[0] == 'I' && f[1] == '6' && f[2] == '4') { sz = 1; f += 3; }
            else if (f[0] == 'I' && f[1] == '3' && f[2] == '2') { sz = 0; f += 3; }
            else if (f[0] == 'z' || f[0] == 'j' || f[0] == 't' || f[0] == 'I') { sz = 1; f++; }
            else if (f[0] == 'w') { sz = 2; f++; }
            else if (f[0] == 'L') { f++; }
            else break;
        }
        char t = *f ? *f++ : 0;
        std::string spec = "%" + flags + width + (has_prec ? "." + prec : "");
        char buf[512];
        auto fmt_str = [&](const std::string& s) { std::string sp = spec + "s"; std::vector<char> b(s.size() + (size_t)atoi(width.c_str()) + 8); snprintf(b.data(), b.size(), sp.c_str(), s.c_str()); out += b.data(); };
        switch (t) {
        case 'd': case 'i': { long long v = sz == 1 ? (long long)next() : sz == -1 ? (short)next() : sz == -2 ? (signed char)next() : (int)next(); snprintf(buf, sizeof buf, (spec + "lld").c_str(), v); out += buf; break; }
        case 'u': case 'x': case 'X': case 'o': { unsigned long long v = sz == 1 ? next() : sz == -1 ? (U16)next() : sz == -2 ? (uint8_t)next() : (U32)next(); snprintf(buf, sizeof buf, (spec + "ll" + t).c_str(), v); out += buf; break; }
        case 'c': case 'C': {
            bool wide_arg = (t == 'c') ? (wide_mode || sz == 2) && sz != 3 && !(sz == -1) : !wide_mode;
            if (t == 'c' && sz == -1) wide_arg = false;
            U32 v = (U32)next(); std::string s;
            if (wide_arg) { U16 w[2] = {(U16)v, 0}; s = to8(w); } else s = std::string(1, (char)v);
            fmt_str(s); break; }
        case 's': case 'S': {
            bool wide_arg = (t == 's') ? wide_mode : !wide_mode;
            if (sz == 2) wide_arg = true; else if (sz == -1) wide_arg = false;
            U64 p = next(); std::string s;
            if (!p) s = "(null)"; else if (wide_arg) s = to8((const U16*)p); else s = (const char*)p;
            fmt_str(s); break; }
        case 'p': { snprintf(buf, sizeof buf, "%016llX", (unsigned long long)next()); out += buf; break; }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            U64 bits = next(); double d; memcpy(&d, &bits, 8); snprintf(buf, sizeof buf, (spec + t).c_str(), d); out += buf; break; }
        case 'n': next(); break;
        default: out += '%'; if (t) out += t; break;
        }
    }
}

// ---------- memory & strings ----------
WL_API void* w_memcpy(void* d, const void* s, size_t n) { return memcpy(d, s, n); }
WL_API void* w_memmove(void* d, const void* s, size_t n) { return memmove(d, s, n); }
WL_API void* w_memset(void* d, int c, size_t n) { return memset(d, c, n); }
WL_API int w_memcmp(const void* a, const void* b, size_t n) { return memcmp(a, b, n); }
WL_API void* w_memchr(const void* s, int c, size_t n) { return (void*)memchr(s, c, n); }
WL_API size_t w_strlen(const char* s) { return strlen(s); }
WL_API int w_strcmp(const char* a, const char* b) { return strcmp(a, b); }
WL_API int w_strncmp(const char* a, const char* b, size_t n) { return strncmp(a, b, n); }
WL_API char* w_strncpy(char* d, const char* s, size_t n) { return strncpy(d, s, n); }
WL_API char* w_strchr(const char* s, int c) { return (char*)strchr(s, c); }
WL_API char* w_strdup(const char* s) { return strdup(s); }
WL_API int w_strcoll(const char* a, const char* b) { return strcmp(a, b); }
WL_API size_t w_strxfrm(char* d, const char* s, size_t n) { size_t l = strlen(s); if (d && n) { strncpy(d, s, n); } return l; }
WL_API size_t w_wcslen(const U16* s) { size_t n = 0; while (s[n]) n++; return n; }
WL_API int w_wcscmp(const U16* a, const U16* b) { while (*a && *a == *b) { a++; b++; } return (int)*a - (int)*b; }
WL_API int w_wcsicmp(const U16* a, const U16* b) { while (*a && towlower(*a) == towlower(*b)) { a++; b++; } return (int)towlower(*a) - (int)towlower(*b); }
WL_API size_t w_wcsxfrm(U16* d, const U16* s, size_t n) { size_t l = w_wcslen(s); if (d && n) { size_t c = l < n ? l : n - 1; memcpy(d, s, c * 2); d[c] = 0; } return l; }
WL_API U32 w_towlower(U32 c) { return c < 0x10000 ? (U32)towlower(c) : c; }
WL_API U32 w_towupper(U32 c) { return c < 0x10000 ? (U32)towupper(c) : c; }
WL_API int w_iswctype(U32 c, U32 type) {
    int r = 0;
    if (c < 128) {
        if (isupper(c)) r |= 0x1; if (islower(c)) r |= 0x2; if (isdigit(c)) r |= 0x4; if (isspace(c)) r |= 0x8; if (ispunct(c)) r |= 0x10;
        if (iscntrl(c)) r |= 0x20; if (c == ' ' || c == '\t') r |= 0x40; if (isxdigit(c)) r |= 0x80; if (isalpha(c)) r |= 0x100;
    } else { if (iswalpha(c)) r |= 0x100; if (iswupper(c)) r |= 0x1; if (iswlower(c)) r |= 0x2; }
    return (r & type) != 0;
}
WL_API int w_mbrtowc(U16* pwc, const char* s, size_t n, void*) {
    if (!s) return 0; if (!n) return -2;
    uint8_t c = (uint8_t)s[0]; int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 1;
    if ((size_t)len > n) return -2;
    U32 w = len == 1 ? c : (c & (0xFF >> (len + 1)));
    for (int k = 1; k < len; k++) w = (w << 6) | ((uint8_t)s[k] & 0x3F);
    if (pwc) *pwc = (U16)w; return w == 0 ? 0 : len;
}
WL_API int w_wcrtomb(char* s, U16 wc, void*) {
    if (!s) return 1;
    if (wc < 0x80) { s[0] = (char)wc; return 1; }
    if (wc < 0x800) { s[0] = 0xC0 | (wc >> 6); s[1] = 0x80 | (wc & 0x3F); return 2; }
    s[0] = 0xE0 | (wc >> 12); s[1] = 0x80 | ((wc >> 6) & 0x3F); s[2] = 0x80 | (wc & 0x3F); return 3;
}
WL_API unsigned long w_strtoul(const char* s, char** e, int base) { return (unsigned long)strtoul(s, e, base) & 0xFFFFFFFFul; }

// ---------- heap ----------
WL_API void* w_malloc(size_t n) { return malloc(n); }
WL_API void* w_calloc(size_t a, size_t b) { return calloc(a, b); }
WL_API void* w_realloc(void* p, size_t n) { return realloc(p, n); }
WL_API void w_free(void* p) { free(p); }
WL_API void* w_aligned_malloc(size_t n, size_t al) { void* p = nullptr; if (al < sizeof(void*)) al = sizeof(void*); return posix_memalign(&p, al, n) ? nullptr : p; }
WL_API int w_set_new_mode(int) { return 0; }

// ---------- stdio (guest FILE* values are host FILE* values) ----------
WL_API FILE* w_iob(U32 i) { return i == 0 ? stdin : i == 1 ? stdout : stderr; }
WL_API FILE* w_fopen(const char* n, const char* m) { std::string p = n; for (auto& c : p) if (c == '\\') c = '/'; return fopen(p.c_str(), m); }
WL_API FILE* w_wfopen(const U16* n, const U16* m) { return fopen(path8(n).c_str(), to8(m).c_str()); }
WL_API FILE* w_fdopen(int fd, const char* m) { return fdopen(fd, m); }
WL_API int w_fclose(FILE* f) { return fclose(f); }
WL_API int w_fflush(FILE* f) { return fflush(f); }
WL_API int w_fputc(int c, FILE* f) { return fputc(c, f); }
WL_API int w_fputs(const char* s, FILE* f) { return fputs(s, f); }
WL_API size_t w_fread(void* b, size_t s, size_t n, FILE* f) { return fread(b, s, n, f); }
WL_API size_t w_fwrite(const void* b, size_t s, size_t n, FILE* f) { return fwrite(b, s, n, f); }
WL_API long w_ftell(FILE* f) { return ftell(f); }
WL_API int w_fseeki64(FILE* f, int64_t o, int w) { return fseeko(f, o, w); }
WL_API int64_t w_ftelli64(FILE* f) { return ftello(f); }
WL_API int w_setvbuf(FILE* f, char* b, int m, size_t s) { return setvbuf(f, b, m, s); }
WL_API int w_fileno(FILE* f) { return fileno(f); }
WL_API U64 w_get_osfhandle(int fd) { return 0x100 + (U64)fd; }
WL_API int64_t w_lseeki64(int fd, int64_t o, int w) { return lseek(fd, o, w); }
WL_API int w_read(int fd, void* b, U32 n) { return (int)read(fd, b, n); }
WL_API int w_write(int fd, const void* b, U32 n) { return (int)write(fd, b, n); }
WL_API int w_remove(const char* p) { std::string s = p; for (auto& c : s) if (c == '\\') c = '/'; return remove(s.c_str()); }
WL_API void w_lock_file(FILE* f) { flockfile(f); }
WL_API void w_unlock_file(FILE* f) { funlockfile(f); }
WL_API int w_fstat64(int fd, uint8_t* o) {
    struct stat st; if (fstat(fd, &st)) return -1; memset(o, 0, 56);
    *(U16*)(o + 6) = (U16)st.st_mode; *(int16_t*)(o + 8) = (int16_t)st.st_nlink;
    *(int64_t*)(o + 24) = st.st_size; *(int64_t*)(o + 32) = st.st_atime; *(int64_t*)(o + 40) = st.st_mtime; *(int64_t*)(o + 48) = st.st_ctime; return 0;
}
// printf family: (options, [FILE*|buf,count], format, locale, va_list)
WL_API int w_vfprintf(U64, FILE* f, const char* fmt, void*, const U64* args) { std::string o; ms_format(o, fmt, args, false); fwrite(o.data(), 1, o.size(), f); return (int)o.size(); }
WL_API int w_vfwprintf(U64, FILE* f, const U16* fmt, void*, const U64* args) { std::string o; ms_format(o, to8(fmt).c_str(), args, true); fwrite(o.data(), 1, o.size(), f); return (int)o.size(); }
WL_API int w_vsprintf(U64, char* buf, size_t count, const char* fmt, void*, const U64* args) {
    std::string o; ms_format(o, fmt, args, false);
    if (buf && count) { size_t c = o.size() < count - 1 ? o.size() : count - 1; memcpy(buf, o.data(), c); buf[c] = 0; }
    return (int)o.size();
}

// ---------- runtime start-up / misc ----------
WL_API int w_zero() { return 0; }
WL_API int w_zero1(U64) { return 0; }
WL_API int w_zero2(U64, U64) { return 0; }
int g_argc = 1; char* g_argv[2] = {(char*)"game.exe", nullptr}; char** g_argvp = g_argv; U16 g_wexe[] = {'g','a','m','e','.','e','x','e',0}; U16* g_wargv[2] = {g_wexe, nullptr}; U16** g_wargvp = g_wargv;
WL_API int* w_p_argc() { return &g_argc; }
WL_API char*** w_p_argv() { return &g_argvp; }
WL_API U16*** w_p_wargv() { return &g_wargvp; }
extern "C" char** environ;
char** g_environ = nullptr; U16** g_wenviron = nullptr;
WL_API char*** w_p_environ() { g_environ = environ; return &g_environ; }
WL_API U16*** w_p_wenviron() { return &g_wenviron; }
WL_API char* w_getenv(const char* n) { return getenv(n); }
thread_local int t_errno = 0;
WL_API int* w_errno() { return &t_errno; }
WL_API char* w_strerror(int e) { return strerror(e); }
WL_API void w_exit(int c) { fflush(nullptr); _exit(c & 0xff); }
WL_API void w_abort() { fprintf(stderr, "abort() called by the program\n"); fflush(nullptr); _exit(3); }
WL_API U64 w_signal(int, U64) { return 0; }
WL_API int w_rand_s(U32* p) { *p = arc4random(); return 0; }
WL_API int w_codepage() { return 0; }
WL_API int w_mbcurmax() { return 1; }
WL_API const char* w_setlocale(int, const char*) { return "C"; }
const char* g_lc[16];
WL_API void* w_localeconv() { static const char* dot = "."; static const char* emp = ""; for (int i = 0; i < 10; i++) g_lc[i] = emp; g_lc[0] = dot; g_lc[5] = dot; return g_lc; }
WL_API float w_fmaxf(float a, float b) { return fmaxf(a, b); }
WL_API float w_fminf(float a, float b) { return fminf(a, b); }
WL_API float w_powf(float a, float b) { return powf(a, b); }
int g_daylight = 0; long g_timezone = 0; char* g_tzname[2] = {(char*)"UTC", (char*)"UTC"};
WL_API int* w_daylight() { return &g_daylight; }
WL_API long* w_timezone() { return &g_timezone; }
WL_API char** w_tzname() { return g_tzname; }
WL_API void w_tzset() {}
WL_API size_t w_strftime(char* b, size_t n, const char* f, const struct tm* t) { return strftime(b, n, f, t); }
WL_API size_t w_wcsftime(U16* b, size_t n, const U16* f, const struct tm* t) {
    char tmp[512]; size_t r = strftime(tmp, sizeof tmp, to8(f).c_str(), t); auto w = to16(tmp);
    if (r + 1 > n) return 0; memcpy(b, w.data(), (w.size()) * 2); return r;
}
// setjmp/longjmp need to capture program registers; not supported yet.
WL_API int w_setjmp_unsupported() { fprintf(stderr, "setjmp is not supported yet\n"); return 0; }
WL_API void w_longjmp_unsupported() { fprintf(stderr, "longjmp is not supported yet\n"); fflush(nullptr); _exit(4); }

// ---------- kernel32 extras ----------
struct SrwEntry { std::recursive_mutex m; };
std::mutex g_srw_mu; std::map<void*, std::unique_ptr<SrwEntry>> g_srw;
SrwEntry& srw(void* p) { std::lock_guard<std::mutex> lk(g_srw_mu); auto& e = g_srw[p]; if (!e) e.reset(new SrwEntry); return *e; }
WL_API void w_AcquireSRW(void* p) { srw(p).m.lock(); }
WL_API void w_ReleaseSRW(void* p) { srw(p).m.unlock(); }
struct CvEntry { std::mutex m; std::condition_variable cv; uint64_t seq = 0; };
std::map<void*, std::unique_ptr<CvEntry>> g_cv;
CvEntry& cv(void* p) { std::lock_guard<std::mutex> lk(g_srw_mu); auto& e = g_cv[p]; if (!e) e.reset(new CvEntry); return *e; }
WL_API void w_InitCV(void* p) { cv(p); }
WL_API void w_WakeCV(void* p) { auto& c = cv(p); { std::lock_guard<std::mutex> lk(c.m); c.seq++; } c.cv.notify_one(); }
WL_API void w_WakeAllCV(void* p) { auto& c = cv(p); { std::lock_guard<std::mutex> lk(c.m); c.seq++; } c.cv.notify_all(); }
WL_API int w_SleepCVSRW(void* p, void* lock, U32 ms, U32) {
    auto& c = cv(p); auto& s = srw(lock);
    std::unique_lock<std::mutex> lk(c.m); uint64_t seq = c.seq;
    s.m.unlock();
    bool ok = true;
    if (ms == 0xFFFFFFFFu) c.cv.wait(lk, [&] { return c.seq != seq; });
    else ok = c.cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return c.seq != seq; });
    lk.unlock(); s.m.lock();
    if (!ok) wl_set_last_error(1460);
    return ok;
}
WL_API int w_CreateDirectoryW(const U16* p, void*) { return mkdir(path8(p).c_str(), 0755) == 0; }
WL_API int w_Zero0() { return 0; }
WL_API int w_One1(U64) { return 1; }
WL_API U64 w_Same1(U64 a) { return a; }
WL_API U64 w_CurThread() { return (U64)-2; }
WL_API U32 w_GetEnvW(const U16* n, U16* buf, U32 cap) {
    const char* v = getenv(to8(n).c_str()); if (!v) { wl_set_last_error(203); return 0; }
    auto w = to16(v); U32 len = (U32)w.size() - 1; if (len + 1 > cap) return len + 1; memcpy(buf, w.data(), (len + 1) * 2); return len;
}
WL_API U32 w_GetModuleFileNameW(U64, U16* b, U32 n) { auto w = to16("C:\\game\\game.exe"); if (w.size() > n) { wl_set_last_error(122); return 0; } memcpy(b, w.data(), w.size() * 2); return (U32)w.size() - 1; }
WL_API U64 w_GetModuleHandleW(const U16* n) { return wl_resolve_module_handle(n ? to8(n).c_str() : nullptr); }
WL_API int w_GetModuleHandleExA(U32, const char* n, U64* out) { U64 h = wl_resolve_module_handle(n); if (out) *out = h; return h != 0; }
WL_API int w_GetModuleHandleExW(U32, const U16* n, U64* out) { U64 h = wl_resolve_module_handle(n ? to8(n).c_str() : nullptr); if (out) *out = h; return h != 0; }
WL_API int w_GetProcessAffinityMask(U64, U64* pm, U64* sm) { long n = sysconf(_SC_NPROCESSORS_ONLN); U64 m = n >= 64 ? ~0ull : ((1ull << n) - 1); *pm = m; *sm = m; return 1; }
WL_API U32 w_GetTempPathA(U32 n, char* b) { const char* t = "./"; U32 l = (U32)strlen(t); if (l + 1 > n) return l + 1; memcpy(b, t, l + 1); return l; }
WL_API U32 w_GetTempFileNameA(const char* d, const char* p, U32 u, char* out) { snprintf(out, 260, "%s/%s%x.tmp", d ? d : ".", p ? p : "tmp", u ? u : (U32)getpid()); return u ? u : (U32)getpid(); }
WL_API int w_VirtualProtect(void*, U64, U32, U32* old) { if (old) *old = 0x40; return 1; }
struct MemInfo { U64 base, allocbase; U32 allocprot, pad1; U64 size; U32 state, prot, type, pad2; };
WL_API U64 w_VirtualQuery(const void* a, MemInfo* mi, U64 len) {
    if (len < sizeof(MemInfo)) return 0;
    U64 base = (U64)a & ~4095ull; memset(mi, 0, sizeof *mi);
    mi->base = base; mi->allocbase = base; mi->allocprot = 0x40; mi->size = 4096; mi->state = 0x1000; mi->prot = 0x40; mi->type = 0x20000;
    return sizeof(MemInfo);
}
WL_API void w_RaiseException(U32 code, U32, U32, const U64*) { fprintf(stderr, "program raised exception 0x%08X (not supported yet)\n", code); fflush(nullptr); _exit(5); }
WL_API U64 w_RtlLookupFunctionEntry(U64, U64*, void*) { return 0; }
WL_API void w_RtlCaptureContext(void* ctx) { memset(ctx, 0, 0x4d0); }
WL_API U64 w_Zero4(U64, U64, U64, U64) { return 0; }
WL_API int w_One4(U64, U64, U64, U64) { return 1; }
WL_API U32 w_GetTickCount() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (U32)((U64)ts.tv_sec * 1000ull + ts.tv_nsec / 1000000ull); }
WL_API U32 w_FormatMessageA(U32, const void*, U32, U32, char* b, U32 n, void*) { if (b && n) b[0] = 0; return 0; }

// ---------- advapi32 / setupapi / gdi32 / user32 (stubs: enough for start-up; real windows come with the graphics phase) ----------
WL_API U32 w_RegErr() { return 2; }   // ERROR_FILE_NOT_FOUND
WL_API U64 w_InvalidHandle() { return (U64)-1; }
WL_API int w_AllocLuid(U64* l) { static U64 n = 1000; *l = n++; return 1; }
WL_API U64 w_FakeWindow(U32, const U16*, const U16*, U32, int, int, int, int, U64, U64, U64, void*) { static U64 h = 0x9000; return h += 4; }
WL_API int w_GetClientRect(U64, int32_t* r) { r[0] = 0; r[1] = 0; r[2] = 1920; r[3] = 1080; return 1; }
WL_API int w_SetRect(int32_t* r, int l, int t, int rr, int b) { r[0] = l; r[1] = t; r[2] = rr; r[3] = b; return 1; }
WL_API int w_OffsetRect(int32_t* r, int dx, int dy) { r[0] += dx; r[2] += dx; r[1] += dy; r[3] += dy; return 1; }
WL_API int w_AdjustWindowRectEx(int32_t*, U32, int, U32) { return 1; }
WL_API int w_EnumDisplayMonitors(U64, const void*, U64 cb, U64) { (void)cb; return 1; }
WL_API U64 w_MonitorFromPoint(int64_t, U32) { return 0x8000; }
WL_API int w_GetMonitorInfoW(U64, U32* mi) { mi[0] = 40; mi[1] = 0; mi[2] = 0; mi[3] = 1920; mi[4] = 1080; mi[5] = 0; mi[6] = 0; mi[7] = 1920; mi[8] = 1080; mi[9] = 1; return 1; }
WL_API int w_EnumDisplaySettingsW(const U16*, U32, uint8_t* dm) { (void)dm; return 0; }
WL_API int w_One0() { return 1; }
}  // namespace

extern "C" void wl_crt_register(void (*reg)(const char*, void*)) {
#define R(n, f) reg(n, (void*)&f)
    R("memcpy", w_memcpy); R("memmove", w_memmove); R("memset", w_memset); R("memcmp", w_memcmp); R("memchr", w_memchr);
    R("strlen", w_strlen); R("strcmp", w_strcmp); R("strncmp", w_strncmp); R("strncpy", w_strncpy); R("strchr", w_strchr); R("_strdup", w_strdup);
    R("strcoll", w_strcoll); R("strxfrm", w_strxfrm); R("wcslen", w_wcslen); R("wcscmp", w_wcscmp); R("wcscoll", w_wcscmp); R("_wcsicmp", w_wcsicmp);
    R("wcsxfrm", w_wcsxfrm); R("towlower", w_towlower); R("towupper", w_towupper); R("iswctype", w_iswctype);
    R("mbrtowc", w_mbrtowc); R("wcrtomb", w_wcrtomb); R("strtoul", w_strtoul);
    R("malloc", w_malloc); R("calloc", w_calloc); R("realloc", w_realloc); R("free", w_free); R("_aligned_malloc", w_aligned_malloc); R("_aligned_free", w_free); R("_set_new_mode", w_set_new_mode);
    R("__acrt_iob_func", w_iob); R("fopen", w_fopen); R("_wfopen", w_wfopen); R("_fdopen", w_fdopen); R("fclose", w_fclose); R("fflush", w_fflush);
    R("fputc", w_fputc); R("fputs", w_fputs); R("fread", w_fread); R("fwrite", w_fwrite); R("ftell", w_ftell); R("_fseeki64", w_fseeki64); R("_ftelli64", w_ftelli64);
    R("setvbuf", w_setvbuf); R("_fileno", w_fileno); R("_get_osfhandle", w_get_osfhandle); R("_lseeki64", w_lseeki64); R("_read", w_read); R("_write", w_write);
    R("remove", w_remove); R("_lock_file", w_lock_file); R("_unlock_file", w_unlock_file); R("_fstat64", w_fstat64);
    R("__stdio_common_vfprintf", w_vfprintf); R("__stdio_common_vfwprintf", w_vfwprintf); R("__stdio_common_vsprintf", w_vsprintf);
    R("_configure_narrow_argv", w_zero1); R("_configure_wide_argv", w_zero1); R("_initialize_narrow_environment", w_zero); R("_initialize_wide_environment", w_zero);
    R("_crt_atexit", w_zero1); R("_crt_at_quick_exit", w_zero1); R("_initialize_onexit_table", w_zero1); R("_register_onexit_function", w_zero2); R("_execute_onexit_table", w_zero1);
    R("__p___argc", w_p_argc); R("__p___argv", w_p_argv); R("__p___wargv", w_p_wargv); R("__p__environ", w_p_environ); R("__p__wenviron", w_p_wenviron);
    R("getenv", w_getenv); R("_errno", w_errno); R("strerror", w_strerror); R("exit", w_exit); R("_exit", w_exit); R("abort", w_abort); R("signal", w_signal); R("rand_s", w_rand_s);
    R("___lc_codepage_func", w_codepage); R("___mb_cur_max_func", w_mbcurmax); R("setlocale", w_setlocale); R("localeconv", w_localeconv);
    R("fmaxf:f", w_fmaxf); R("fminf:f", w_fminf); R("powf:f", w_powf);
    R("__daylight", w_daylight); R("__timezone", w_timezone); R("__tzname", w_tzname); R("_tzset", w_tzset); R("strftime", w_strftime); R("wcsftime", w_wcsftime);
    R("__intrinsic_setjmpex", w_setjmp_unsupported); R("longjmp", w_longjmp_unsupported);
    // kernel32 extras
    R("AcquireSRWLockExclusive", w_AcquireSRW); R("ReleaseSRWLockExclusive", w_ReleaseSRW); R("AcquireSRWLockShared", w_AcquireSRW); R("ReleaseSRWLockShared", w_ReleaseSRW);
    R("InitializeConditionVariable", w_InitCV); R("WakeConditionVariable", w_WakeCV); R("WakeAllConditionVariable", w_WakeAllCV); R("SleepConditionVariableSRW", w_SleepCVSRW);
    R("CreateDirectoryW", w_CreateDirectoryW); R("DeviceIoControl", w_Zero0); R("DuplicateHandle", w_One0); R("FormatMessageA", w_FormatMessageA);
    R("GetCurrentThread", w_CurThread); R("GetEnvironmentVariableW", w_GetEnvW); R("GetHandleInformation", w_One0); R("GetModuleFileNameW", w_GetModuleFileNameW);
    R("GetModuleHandleW", w_GetModuleHandleW); R("GetModuleHandleExA", w_GetModuleHandleExA); R("GetModuleHandleExW", w_GetModuleHandleExW);
    R("GetProcessAffinityMask", w_GetProcessAffinityMask); R("SetProcessAffinityMask", w_One0); R("GetTempPathA", w_GetTempPathA); R("GetTempFileNameA", w_GetTempFileNameA);
    R("GetThreadContext", w_Zero0); R("SetThreadContext", w_Zero0); R("SuspendThread", w_Zero0); R("ResumeThread", w_Zero0); R("GetThreadPriority", w_Zero0);
    R("GetTickCount", w_GetTickCount); R("LocalFree", w_zero1); R("OpenProcess", w_Zero0); R("RaiseException", w_RaiseException);
    R("RtlCaptureContext", w_RtlCaptureContext); R("RtlLookupFunctionEntry", w_RtlLookupFunctionEntry); R("RtlUnwindEx", w_Zero4); R("RtlVirtualUnwind", w_Zero4);
    R("__C_specific_handler", w_One0); R("VirtualProtect", w_VirtualProtect); R("VirtualQuery", w_VirtualQuery);
    // advapi32 / setupapi / gdi32 / user32 stubs
    R("RegCloseKey", w_Zero0); R("RegNotifyChangeKeyValue", w_RegErr); R("RegOpenKeyExA", w_RegErr); R("RegQueryValueExA", w_RegErr); R("RegQueryValueExW", w_RegErr);
    R("AllocateLocallyUniqueId", w_AllocLuid);
    R("SetupDiEnumDeviceInterfaces", w_Zero0); R("SetupDiGetClassDevsW", w_InvalidHandle); R("SetupDiGetDeviceInterfaceDetailW", w_Zero0); R("SetupDiOpenDevRegKey", w_InvalidHandle);
    R("CreateCompatibleDC", w_Zero0);
    R("AdjustWindowRectEx", w_AdjustWindowRectEx); R("ChangeDisplaySettingsExW", w_Zero0); R("CreateWindowExW", w_FakeWindow); R("DefWindowProcW", w_Zero0);
    R("DestroyWindow", w_One0); R("DisplayConfigGetDeviceInfo", w_One0); R("EnumDisplayMonitors", w_EnumDisplayMonitors); R("EnumDisplaySettingsW", w_EnumDisplaySettingsW);
    R("GetClientRect", w_GetClientRect); R("GetDisplayConfigBufferSizes", w_One0); R("GetForegroundWindow", w_Zero0); R("GetMonitorInfoW", w_GetMonitorInfoW);
    R("GetWindowLongPtrA", w_Zero0); R("GetWindowLongW", w_Zero0); R("GetWindowRect", w_GetClientRect); R("IsWindow", w_One0);
    R("MonitorFromPoint", w_MonitorFromPoint); R("MoveWindow", w_One0); R("OffsetRect", w_OffsetRect); R("QueryDisplayConfig", w_One0);
    R("RegisterClassExW", w_One0); R("SetRect", w_SetRect); R("SetWindowLongW", w_Zero0); R("SetWindowPos", w_One0);
#undef R
}
