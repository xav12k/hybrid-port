// Native test loader (x86-64 Linux/Codespace): runs a Windows x64 exe through our Windows layer.
// Uses the same loader code (pe.h) as the FEX runner, so what passes here is what the phone runs.
#include "pe.h"
#include <thread>
#include <sys/mman.h>
#include <unistd.h>

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif

static uint8_t* host_map(uint64_t wanted, size_t size) {
    void* p = mmap((void*)wanted, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? nullptr : (uint8_t*)p;
}
static uint64_t host_code(const uint8_t* code, size_t len) {
    uint8_t* p = (uint8_t*)mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memcpy(p, code, len); return (uint64_t)(uintptr_t)p;
}
static void* host_stub(void* fn) { return fn; }
static uint64_t host_call(uint64_t fn, uint64_t a, uint64_t b, uint64_t c) { return ((WL_API uint64_t (*)(uint64_t, uint64_t, uint64_t))fn)(a, b, c); }
static void native_spawn(uint64_t entry, uint64_t param, void* token) {
    std::thread([=] { uint32_t rc = ((WL_API uint32_t (*)(uint64_t))entry)(param); wl_thread_done(token, rc); }).detach();
}

static WL_API uint64_t host_rt_lookup(uint64_t pc, uint64_t* base, uint64_t) { uint64_t r = pe_find_function(pc, base); if (getenv("HYBRID_EXC_TRACE")) fprintf(stderr, "exc: lookup %s -> %s\n", pe_describe_address(pc).c_str(), r ? "found" : "none"); return r; }
static WL_API void host_rt_unhandled(uint64_t code, uint64_t rip) { fprintf(stderr, "unhandled exception 0x%08llX at %s\n", (unsigned long long)code, pe_describe_address(rip).c_str()); fflush(nullptr); _exit(5); }

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s program.exe\n", argv[0]); return 100; }
    static PeHost host{host_map, host_stub, host_call, host_code, ""};
    std::string exe = argv[1];
    size_t slash = exe.find_last_of('/');
    host.dll_dir = slash == std::string::npos ? "." : exe.substr(0, slash);
    pe_install(&host);
    wl_set_thread_spawner(native_spawn);
    std::string err;
    { std::string d = host.dll_dir + "/hybridrt.dll"; pe_rt_setup(d.c_str(), (void*)&host_rt_lookup, (void*)&host_rt_unhandled); }
    auto img = pe_load(exe, err);
    if (!img) { fprintf(stderr, "loader: %s\n", err.c_str()); return 100; }
    wl_set_image_base((uint64_t)(uintptr_t)img->base);
    int rc = (int)host_call(img->entry, 0, 0, 0);
    printf("loader: program returned %d\n", rc);
    return rc;
}
