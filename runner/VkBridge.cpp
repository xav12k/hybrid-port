// Vulkan bridge: DXVK (running as program code) asks for "vulkan-1.dll". We hand it stubs that forward every
// Vulkan call to the phone's real Vulkan driver (libvulkan.so). Pointers and handles pass straight through
// because the program and the runner share one address space. Only a few calls need our own handling:
// Windows-only surface calls, and the instance extension list.
#include <dlfcn.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif

void* MakeStub(void* fn);                         // from HybridRunner.cpp
void* MakeVkStub(void* fn, const char* sig);      // generic forwarder with a per-parameter signature

namespace {
struct SigEntry { const char* name; const char* sig; };
const SigEntry kSigs[] = {
#include "vk_sigs.inc"
};
std::unordered_map<std::string, const char*>& sigs() {
    static std::unordered_map<std::string, const char*> m;
    if (m.empty()) for (auto& e : kSigs) m[e.name] = e.sig;
    return m;
}

typedef void* (*PFN_gipa)(void*, const char*);
typedef int (*PFN_enumext)(const char*, uint32_t*, uint8_t*);
typedef int (*PFN_createinst)(const void*, const void*, void*);
void* g_lib = nullptr; PFN_gipa g_gipa = nullptr; PFN_gipa g_gdpa = nullptr;
std::mutex g_mu;
std::unordered_map<std::string, void*> g_overrides;           // vk name -> guest stub of our own handler
std::unordered_map<void*, void*> g_fwd;                       // host function -> guest stub
bool g_warned_missing_lib = false;

bool open_host() {
    if (g_gipa) return true;
    const char* names[] = {"libvulkan.so", "libvulkan.so.1"};
    for (auto* n : names) { g_lib = dlopen(n, RTLD_NOW | RTLD_LOCAL); if (g_lib) break; }
    if (!g_lib) { if (!g_warned_missing_lib) { fprintf(stderr, "vk: cannot open the phone's Vulkan library (libvulkan.so)\n"); g_warned_missing_lib = true; } return false; }
    g_gipa = (PFN_gipa)dlsym(g_lib, "vkGetInstanceProcAddr");
    if (!g_gipa) { fprintf(stderr, "vk: vkGetInstanceProcAddr not found\n"); return false; }
    fprintf(stderr, "vk: host Vulkan library opened\n");
    return true;
}

// ----- our own handlers (called by the program with the Windows convention) -----
WL_API void* vk_GetInstanceProcAddr(void* inst, const char* name);
WL_API void* vk_GetDeviceProcAddr(void* dev, const char* name);

WL_API int vk_CreateInstance(const uint8_t* ci, const void* alloc, void* out) {
    if (!open_host()) return -9;   // VK_ERROR_INCOMPATIBLE_DRIVER
    // Copy the create info and remove extensions that only exist on Windows.
    uint8_t copy[64]; memcpy(copy, ci, 64);
    uint32_t n = *(const uint32_t*)(ci + 48); const char* const* names = *(const char* const* const*)(ci + 56);
    std::vector<const char*> keep;
    for (uint32_t i = 0; i < n; i++) {
        if (!strcmp(names[i], "VK_KHR_win32_surface")) continue;
        keep.push_back(names[i]);
    }
    // Android's loader needs VK_KHR_android_surface to make surfaces later; add it when the program wants any surface.
    bool want_surface = false; for (auto* k : keep) if (!strcmp(k, "VK_KHR_surface")) want_surface = true;
    static const char* kAndroidSurface = "VK_KHR_android_surface";
    if (want_surface) keep.push_back(kAndroidSurface);
    *(uint32_t*)(copy + 48) = (uint32_t)keep.size();
    *(const char* const**)(copy + 56) = keep.data();
    auto fn = (PFN_createinst)g_gipa(nullptr, "vkCreateInstance");
    int r = fn(copy, alloc, out);
    fprintf(stderr, "vk: vkCreateInstance -> %d\n", r);
    return r;
}
WL_API int vk_EnumerateInstanceExtensionProperties(const char* layer, uint32_t* count, uint8_t* props) {
    if (!open_host()) { *count = 0; return -9; }
    auto fn = (PFN_enumext)g_gipa(nullptr, "vkEnumerateInstanceExtensionProperties");
    uint32_t n = 0; int r = fn(layer, &n, nullptr); if (r) return r;
    std::vector<uint8_t> all((n + 1) * 260);
    r = fn(layer, &n, all.data()); if (r < 0) return r;
    if (!layer) {   // pretend the Windows surface extension exists (we translate it later)
        memset(all.data() + n * 260, 0, 260); strcpy((char*)(all.data() + n * 260), "VK_KHR_win32_surface"); *(uint32_t*)(all.data() + n * 260 + 256) = 6; n++;
    }
    if (!props) { *count = n; return 0; }
    uint32_t c = *count < n ? *count : n; memcpy(props, all.data(), (size_t)c * 260); *count = c;
    return c < n ? 5 /*VK_INCOMPLETE*/ : 0;
}
WL_API int vk_CreateWin32SurfaceKHR(void*, const void*, const void*, void*) { fprintf(stderr, "vk: vkCreateWin32SurfaceKHR is not connected to Android yet\n"); return -3; }
WL_API uint32_t vk_GetPhysicalDeviceWin32PresentationSupportKHR(void*, uint32_t) { return 1; }

void* override_stub(const char* name) {
    auto it = g_overrides.find(name); if (it != g_overrides.end()) return it->second;
    void* fn = nullptr;
    if (!strcmp(name, "vkGetInstanceProcAddr")) fn = (void*)&vk_GetInstanceProcAddr;
    else if (!strcmp(name, "vkGetDeviceProcAddr")) fn = (void*)&vk_GetDeviceProcAddr;
    else if (!strcmp(name, "vkCreateInstance")) fn = (void*)&vk_CreateInstance;
    else if (!strcmp(name, "vkEnumerateInstanceExtensionProperties")) fn = (void*)&vk_EnumerateInstanceExtensionProperties;
    else if (!strcmp(name, "vkCreateWin32SurfaceKHR")) fn = (void*)&vk_CreateWin32SurfaceKHR;
    else if (!strcmp(name, "vkGetPhysicalDeviceWin32PresentationSupportKHR")) fn = (void*)&vk_GetPhysicalDeviceWin32PresentationSupportKHR;
    if (!fn) return nullptr;
    void* st = MakeStub(fn); g_overrides[name] = st; return st;
}
void* forward_stub(void* host_fn, const char* name) {
    if (!host_fn) return nullptr;
    auto it = g_fwd.find(host_fn); if (it != g_fwd.end()) return it->second;
    auto s = sigs().find(name);
    if (s == sigs().end()) { fprintf(stderr, "vk: no signature for %s (skipped)\n", name); return nullptr; }
    void* st = MakeVkStub(host_fn, s->second); g_fwd[host_fn] = st; return st;
}
WL_API void* vk_GetInstanceProcAddr(void* inst, const char* name) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (void* o = override_stub(name)) return o;
    if (!open_host()) return nullptr;
    return forward_stub(g_gipa(inst, name), name);
}
WL_API void* vk_GetDeviceProcAddr(void* dev, const char* name) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (void* o = override_stub(name)) return o;
    if (!open_host()) return nullptr;
    if (!g_gdpa) g_gdpa = (PFN_gipa)g_gipa(nullptr, "vkGetDeviceProcAddr");   // device functions come from vkGetDeviceProcAddr
    void* h = g_gdpa ? g_gdpa(dev, name) : nullptr;
    return forward_stub(h, name);
}
}  // namespace

// Called by the loader for LoadLibrary / GetProcAddress.
extern "C" uint64_t vkbridge_load(const char* name) {
    std::string n = name; for (auto& c : n) c = (char)tolower((unsigned char)c);
    if (n == "vulkan-1.dll" || n == "vulkan-1") { open_host(); return 0x7100; }
    return 0;
}
extern "C" void* vkbridge_getproc(uint64_t handle, const char* name) {
    if (handle != 0x7100) return nullptr;
    return vk_GetInstanceProcAddr(nullptr, name);
}
