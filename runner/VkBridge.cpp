// Vulkan bridge: DXVK (running as program code) asks for "vulkan-1.dll". We hand it stubs that forward every
// Vulkan call to the phone's real Vulkan driver (libvulkan.so). Pointers and handles pass straight through
// because the program and the runner share one address space. Only a few calls need our own handling:
// Windows-only surface calls, and the instance extension list.
#include <dlfcn.h>
#include <adrenotools/driver.h>
#include <unistd.h>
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
void* MakeVkStub(void* fn, const char* sig, const char* name);      // generic forwarder with a per-parameter signature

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
void* g_inst = nullptr;
bool g_loader_mode = false;   // true: we talk to a real Android Vulkan loader (it provides the surface/swapchain extensions)
bool g_trace = getenv("HYBRID_VK_TRACE") != nullptr;

// Reads "libraryName" out of a driver package's meta.json (tiny text search, no JSON library needed).
// Folder with our own files (DXVK, driver). In the app this is the work folder while the game runs from its own folder.
static std::string rt_dir() { const char* e = getenv("HYBRID_RT_DIR"); if (e && *e) return e; char c[1024]; return getcwd(c, sizeof c) ? std::string(c) : std::string("."); }
// Folder of the Turnip driver: the app can point HYBRID_TURNIP_DIR at another folder (relative to ours, or absolute).
static std::string turnip_dir() {
    const char* o = getenv("HYBRID_TURNIP_DIR");
    if (!o || !*o) return rt_dir() + "/turnip";
    return o[0] == '/' ? std::string(o) : rt_dir() + "/" + o;
}
std::string meta_library(const std::string& dir0) {
    std::string dir = dir0 == "turnip" ? turnip_dir() : rt_dir() + "/" + dir0;
    FILE* f = fopen((dir + "/meta.json").c_str(), "rb"); if (!f) return "";
    std::string t; char b[512]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f);
    size_t k = t.find("\"libraryName\""); if (k == std::string::npos) return "";
    k = t.find(':', k); k = t.find('"', k); if (k == std::string::npos) return "";
    size_t e = t.find('"', k + 1); return e == std::string::npos ? "" : t.substr(k + 1, e - k - 1);
}
// Android "hardware module" Vulkan driver interface (what Mesa's Turnip builds for Android export).
void* hal_get_gipa(void* lib) {
    void* mod = dlsym(lib, "HMI");   // Android names the hardware-module symbol "HMI"
    if (!mod) mod = dlsym(lib, "HAL_MODULE_INFO_SYM");
    fprintf(stderr, "vk: HAL_MODULE_INFO_SYM = %p\n", mod);
    if (!mod) return nullptr;
    typedef int (*open_fn)(const void*, const char*, void**);
    void* methods = *(void**)((uint8_t*)mod + 32);                 // hw_module_t.methods
    if (!methods) return nullptr;
    open_fn open = *(open_fn*)methods;
    void* dev = nullptr;
    int orc = open(mod, "vk0", &dev);
    fprintf(stderr, "vk: HAL open -> %d, device %p\n", orc, dev);
    if (orc != 0 || !dev) return nullptr;
    return *(void**)((uint8_t*)dev + 136);                         // hwvulkan_device_t.GetInstanceProcAddr (after hw_device_t, 64-bit layout)
}
#include <sys/system_properties.h>
// The Turnip driver only works on Qualcomm Adreno GPUs; on Mali and others the phone's own Vulkan driver is used.
static bool want_custom_driver() {
    if (getenv("HYBRID_FORCE_TURNIP")) return true;
    if (getenv("HYBRID_STOCK_DRIVER")) { fprintf(stderr, "vk: using the phone's own Vulkan driver (chosen in the app)\n"); return false; }
    char v[PROP_VALUE_MAX] = {0};
    __system_property_get("ro.hardware.vulkan", v);
    if (!v[0]) __system_property_get("ro.board.platform", v);
    std::string g = v;
    bool adreno = g.find("adreno") != std::string::npos || g.find("qcom") != std::string::npos || g.rfind("sm", 0) == 0 || g.rfind("kalama", 0) == 0 || g.rfind("taro", 0) == 0 || g.rfind("lahaina", 0) == 0 || g.rfind("msm", 0) == 0 || g.rfind("sdm", 0) == 0 || g.rfind("parrot", 0) == 0 || g.rfind("crow", 0) == 0 || g.rfind("pineapple", 0) == 0;
    fprintf(stderr, "vk: GPU platform '%s' -> %s\n", v, adreno ? "custom Turnip driver" : "phone's own Vulkan driver");
    return adreno;
}
bool open_host() {
    if (g_gipa) return true;
    static const bool custom_ok = want_custom_driver();
    // Preferred: Android's own Vulkan loader with our custom (Turnip) driver slipped in (libadrenotools). The loader then provides windows/swapchains.
    if (custom_ok && !getenv("HYBRID_NO_ADRENOTOOLS")) {
        std::string lib = meta_library("turnip");
        if (!lib.empty()) {
            std::string base = rt_dir();
            void* h = adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, (getenv("HYBRID_HOOK_DIR") ? std::string(getenv("HYBRID_HOOK_DIR")) + "/" : base + "/hooks/").c_str(), (turnip_dir() + "/").c_str(), lib.c_str(), nullptr, nullptr);
            void* gp = h ? dlsym(h, "vkGetInstanceProcAddr") : nullptr;
            if (gp) { g_lib = h; g_gipa = (PFN_gipa)gp; g_loader_mode = true; fprintf(stderr, "vk: using Android's Vulkan loader with custom driver %s (adrenotools)\n", lib.c_str()); return true; }
            fprintf(stderr, "vk: adrenotools could not open the loader (%s); trying the driver directly\n", h ? "no vkGetInstanceProcAddr" : "open failed");
        }
    }
    std::vector<std::string> candidates;
    if (const char* e = getenv("HYBRID_VK_DRIVER")) candidates.push_back(e);
    if (custom_ok) { std::string lib = meta_library("turnip"); if (!lib.empty()) candidates.push_back(turnip_dir() + "/" + lib); }
    candidates.push_back("libvulkan.so"); candidates.push_back("libvulkan.so.1");
    for (auto& c : candidates) {
        bool custom = c.find('/') != std::string::npos;
        std::string path = c;
        if (custom && c[0] != '/') path = rt_dir() + "/" + c;
        void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!lib) { fprintf(stderr, "vk: cannot open %s: %s\n", path.c_str(), dlerror()); continue; }
        void* gipa = dlsym(lib, "vk_icdGetInstanceProcAddr");
        if (!gipa) { gipa = dlsym(lib, "vkGetInstanceProcAddr"); if (gipa && !custom) g_loader_mode = true; }
        if (!gipa) gipa = hal_get_gipa(lib);
        if (!gipa) { fprintf(stderr, "vk: %s has no Vulkan entry point\n", path.c_str()); continue; }
        g_lib = lib; g_gipa = (PFN_gipa)gipa;
        fprintf(stderr, "vk: using Vulkan driver %s\n", path.c_str());
        return true;
    }
    if (!g_warned_missing_lib) { fprintf(stderr, "vk: no usable Vulkan driver found\n"); g_warned_missing_lib = true; }
    return false;
}

// ----- our own handlers (called by the program with the Windows convention) -----
WL_API void* vk_GetInstanceProcAddr(void* inst, const char* name);
WL_API void* vk_GetDeviceProcAddr(void* dev, const char* name);


// Prints what the phone's GPU driver offers, so we can see why DXVK may reject it.
void diagnose(void* inst) {
    typedef int (*PFN_enumpd)(void*, uint32_t*, void**);
    typedef void (*PFN_getprops)(void*, uint8_t*);
    typedef void (*PFN_getfeat)(void*, uint32_t*);
    typedef int (*PFN_enumdext)(void*, const char*, uint32_t*, uint8_t*);
    auto enumpd = (PFN_enumpd)g_gipa(inst, "vkEnumeratePhysicalDevices");
    auto getprops = (PFN_getprops)g_gipa(inst, "vkGetPhysicalDeviceProperties");
    auto getfeat = (PFN_getfeat)g_gipa(inst, "vkGetPhysicalDeviceFeatures");
    auto enumdext = (PFN_enumdext)g_gipa(inst, "vkEnumerateDeviceExtensionProperties");
    if (!enumpd || !getprops || !getfeat || !enumdext) { fprintf(stderr, "vk: diag: functions missing\n"); return; }
    uint32_t n = 0; int r = enumpd(inst, &n, nullptr);
    fprintf(stderr, "vk: GPUs found: %u (result %d)\n", n, r);
    std::vector<void*> pds(n ? n : 1); if (n) enumpd(inst, &n, pds.data());
    static const char* fnames[] = {"robustBufferAccess","fullDrawIndexUint32","imageCubeArray","independentBlend","geometryShader","tessellationShader","sampleRateShading","dualSrcBlend","logicOp","multiDrawIndirect","drawIndirectFirstInstance","depthClamp","depthBiasClamp","fillModeNonSolid","depthBounds","wideLines","largePoints","alphaToOne","multiViewport","samplerAnisotropy","textureCompressionETC2","textureCompressionASTC_LDR","textureCompressionBC","occlusionQueryPrecise","pipelineStatisticsQuery","vertexPipelineStoresAndAtomics","fragmentStoresAndAtomics","shaderTessellationAndGeometryPointSize","shaderImageGatherExtended","shaderStorageImageExtendedFormats","shaderStorageImageMultisample","shaderStorageImageReadWithoutFormat","shaderStorageImageWriteWithoutFormat","shaderUniformBufferArrayDynamicIndexing","shaderSampledImageArrayDynamicIndexing","shaderStorageBufferArrayDynamicIndexing","shaderStorageImageArrayDynamicIndexing","shaderClipDistance","shaderCullDistance","shaderFloat64","shaderInt64","shaderInt16"};
    for (uint32_t i = 0; i < n; i++) {
        uint8_t props[1024] = {0}; getprops(pds[i], props);
        uint32_t api = *(uint32_t*)props;
        fprintf(stderr, "vk: GPU %u: %s  (Vulkan %u.%u.%u, vendor 0x%x, driver 0x%x)\n", i, (const char*)(props + 20), api >> 22, (api >> 12) & 0x3ff, api & 0xfff, *(uint32_t*)(props + 8), *(uint32_t*)(props + 4));
        uint32_t feat[64] = {0}; getfeat(pds[i], feat);
        std::string missing;
        for (size_t k = 0; k < sizeof fnames / sizeof *fnames; k++) if (!feat[k]) { missing += fnames[k]; missing += " "; }
        fprintf(stderr, "vk: features the GPU does NOT report: %s\n", missing.c_str());
        uint32_t ne = 0; enumdext(pds[i], nullptr, &ne, nullptr);
        std::vector<uint8_t> ex((size_t)ne * 260 + 260); enumdext(pds[i], nullptr, &ne, ex.data());
        std::string names; for (uint32_t k = 0; k < ne; k++) { names += (const char*)(ex.data() + k * 260); names += " "; }
        fprintf(stderr, "vk: %u device extensions: %s\n", ne, names.c_str());
    }
}

WL_API int vk_CreateInstance(const uint8_t* ci, const void* alloc, void* out) {
    if (!open_host()) return -9;   // VK_ERROR_INCOMPATIBLE_DRIVER
    // Copy the create info and remove extensions that only exist on Windows.
    uint8_t copy[64]; memcpy(copy, ci, 64);
    uint32_t n = *(const uint32_t*)(ci + 48); const char* const* names = *(const char* const* const*)(ci + 56);
    std::vector<const char*> keep;
    for (uint32_t i = 0; i < n; i++) {
        if (!strcmp(names[i], "VK_KHR_win32_surface")) continue;
        if (!g_loader_mode && (!strcmp(names[i], "VK_KHR_surface") || !strcmp(names[i], "VK_KHR_get_surface_capabilities2"))) continue;   // faked for HAL drivers
        keep.push_back(names[i]);
    }
    // Android's loader needs VK_KHR_android_surface to make surfaces later; add it when the program wants any surface.
    if (g_loader_mode) {   // the real loader knows the surface extensions; just swap the Windows one for the Android one
        bool want_surface = false; for (auto* k : keep) if (!strcmp(k, "VK_KHR_surface")) want_surface = true;
        static const char* kAndroidSurface = "VK_KHR_android_surface";
        if (want_surface) keep.push_back(kAndroidSurface);
    }
    *(uint32_t*)(copy + 48) = (uint32_t)keep.size();
    *(const char* const**)(copy + 56) = keep.data();
    auto fn = (PFN_createinst)g_gipa(nullptr, "vkCreateInstance");
    if (!fn) { fprintf(stderr, "vk: driver gave NULL for vkCreateInstance\n"); return -9; }
    if (g_trace) fprintf(stderr, "vk: calling vkCreateInstance with %u extensions\n", (unsigned)keep.size());
    int r = fn(copy, alloc, out);
    fprintf(stderr, "vk: vkCreateInstance -> %d\n", r);
    if (r == 0) { g_inst = *(void**)out; diagnose(g_inst); }
    return r;
}
WL_API int vk_EnumerateInstanceExtensionProperties(const char* layer, uint32_t* count, uint8_t* props) {
    if (!open_host()) { *count = 0; return -9; }
    auto fn = (PFN_enumext)g_gipa(nullptr, "vkEnumerateInstanceExtensionProperties");
    if (!fn) { fprintf(stderr, "vk: driver gave NULL for vkEnumerateInstanceExtensionProperties\n"); return -9; }
    uint32_t n = 0; int r = fn(layer, &n, nullptr);
    if (g_trace) fprintf(stderr, "vk: EnumerateInstanceExtensionProperties(layer=%s) count=%u -> %d\n", layer ? layer : "(none)", n, r);
    if (r) return r;
    std::vector<uint8_t> all((n + 1) * 260);
    r = fn(layer, &n, all.data()); if (r < 0) return r;
    if (g_trace) { std::string nm; for (uint32_t k = 0; k < n; k++) { nm += (const char*)(all.data() + k * 260); nm += " "; } fprintf(stderr, "vk: instance extensions: %s\n", nm.c_str()); }
    if (!layer) {   // the Android loader normally provides the surface extensions; fake them (we translate them later)
        static const struct { const char* name; uint32_t ver; } fake[] = {{"VK_KHR_surface", 25}, {"VK_KHR_get_surface_capabilities2", 1}, {"VK_KHR_win32_surface", 6}};
        all.resize((n + 4) * 260);
        for (auto& f : fake) {
            if (g_loader_mode && strcmp(f.name, "VK_KHR_win32_surface")) continue;
            bool have = false; for (uint32_t k = 0; k < n; k++) if (!strcmp((const char*)(all.data() + k * 260), f.name)) have = true;
            if (have) continue;
            memset(all.data() + n * 260, 0, 260); strcpy((char*)(all.data() + n * 260), f.name); *(uint32_t*)(all.data() + n * 260 + 256) = f.ver; n++;
        }
    }
    if (!props) { *count = n; return 0; }
    uint32_t c = *count < n ? *count : n; memcpy(props, all.data(), (size_t)c * 260); *count = c;
    return c < n ? 5 /*VK_INCOMPLETE*/ : 0;
}
WL_API int vk_EnumerateDeviceExtensionProperties(void* pd, const char* layer, uint32_t* count, uint8_t* props) {
    typedef int (*PFN)(void*, const char*, uint32_t*, uint8_t*);
    auto fn = (PFN)g_gipa(g_inst, "vkEnumerateDeviceExtensionProperties");
    if (!fn) return -9;
    uint32_t n = 0; int r = fn(pd, layer, &n, nullptr); if (r) return r;
    std::vector<uint8_t> all((n + 4) * 260);
    r = fn(pd, layer, &n, all.data()); if (r < 0) return r;
    if (!layer && !g_loader_mode) {   // HAL drivers lack the swapchain extension; fake it (the Android loader provides it normally)
        static const struct { const char* name; uint32_t ver; } fake[] = {{"VK_KHR_swapchain", 70}, {"VK_KHR_swapchain_mutable_format", 1}};
        for (auto& f : fake) {
            bool have = false; for (uint32_t k = 0; k < n; k++) if (!strcmp((const char*)(all.data() + k * 260), f.name)) have = true;
            if (have) continue;
            memset(all.data() + n * 260, 0, 260); strcpy((char*)(all.data() + n * 260), f.name); *(uint32_t*)(all.data() + n * 260 + 256) = f.ver; n++;
        }
    }
    if (!props) { *count = n; return 0; }
    uint32_t c = *count < n ? *count : n; memcpy(props, all.data(), (size_t)c * 260); *count = c;
    return c < n ? 5 : 0;
}
WL_API int vk_CreateDevice(void* pd, const uint8_t* ci, const void* alloc, void* out) {
    typedef int (*PFN)(void*, const uint8_t*, const void*, void*);
    auto fn = (PFN)g_gipa(g_inst, "vkCreateDevice");
    if (!fn) return -9;
    uint8_t copy[72]; memcpy(copy, ci, 72);
    uint32_t n = *(const uint32_t*)(ci + 48); const char* const* names = *(const char* const* const*)(ci + 56);
    std::vector<const char*> keep;
    for (uint32_t i = 0; i < n; i++) {
        if (!g_loader_mode && (!strcmp(names[i], "VK_KHR_swapchain") || !strcmp(names[i], "VK_KHR_swapchain_mutable_format"))) continue;   // faked above
        keep.push_back(names[i]);
    }
    *(uint32_t*)(copy + 48) = (uint32_t)keep.size();
    *(const char* const**)(copy + 56) = keep.data();
    int r = fn(pd, copy, alloc, out);
    fprintf(stderr, "vk: vkCreateDevice (%u extensions) -> %d\n", (unsigned)keep.size(), r);
    return r;
}
void* g_native_window = nullptr;   // ANativeWindow* from the app's SurfaceView (set by hybrid_set_window)
WL_API int vk_CreateWin32SurfaceKHR(void* instance, const void*, const void* alloc, void* out) {
    if (!g_native_window) { fprintf(stderr, "vk: vkCreateWin32SurfaceKHR: no Android window available (run inside the app)\n"); return -3; }
    typedef int (*PFN)(void*, const void*, const void*, void*);
    auto fn = (PFN)g_gipa(instance, "vkCreateAndroidSurfaceKHR");
    if (!fn) { fprintf(stderr, "vk: the Vulkan loader has no vkCreateAndroidSurfaceKHR\n"); return -7; }
    struct { uint32_t sType; const void* pNext; uint32_t flags; void* window; } ci = {1000008000, nullptr, 0, g_native_window};
    int r = fn(instance, &ci, alloc, out);
    fprintf(stderr, "vk: vkCreateAndroidSurfaceKHR -> %d\n", r);
    return r;
}

// Some Adreno drivers answer VK_SUBOPTIMAL_KHR on every frame when the screen is rotated; DXVK then rebuilds the swapchain each frame. Treat it as success.
WL_API int vk_QueuePresentKHR(void* queue, const void* info) {
    typedef int (*PFN)(void*, const void*);
    static PFN fn = (PFN)g_gipa(g_inst, "vkQueuePresentKHR");
    int r = fn(queue, info);
    return r == 1000001003 ? 0 : r;
}
WL_API int vk_AcquireNextImageKHR(void* dev, uint64_t sc, uint64_t timeout, uint64_t sem, uint64_t fence, uint32_t* idx) {
    typedef int (*PFN)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t*);
    static PFN fn = (PFN)g_gipa(g_inst, "vkAcquireNextImageKHR");
    int r = fn(dev, sc, timeout, sem, fence, idx);
    return r == 1000001003 ? 0 : r;
}
WL_API uint32_t vk_GetPhysicalDeviceWin32PresentationSupportKHR(void*, uint32_t) { return 1; }

void* override_stub(const char* name) {
    auto it = g_overrides.find(name); if (it != g_overrides.end()) return it->second;
    void* fn = nullptr;
    if (!strcmp(name, "vkGetInstanceProcAddr")) fn = (void*)&vk_GetInstanceProcAddr;
    else if (!strcmp(name, "vkGetDeviceProcAddr")) fn = (void*)&vk_GetDeviceProcAddr;
    else if (!strcmp(name, "vkCreateInstance")) fn = (void*)&vk_CreateInstance;
    else if (!strcmp(name, "vkEnumerateInstanceExtensionProperties")) fn = (void*)&vk_EnumerateInstanceExtensionProperties;
    else if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) fn = (void*)&vk_EnumerateDeviceExtensionProperties;
    else if (!strcmp(name, "vkCreateDevice")) fn = (void*)&vk_CreateDevice;
    else if (!strcmp(name, "vkQueuePresentKHR") && g_loader_mode) fn = (void*)&vk_QueuePresentKHR;
    else if (!strcmp(name, "vkAcquireNextImageKHR") && g_loader_mode) fn = (void*)&vk_AcquireNextImageKHR;
    else if (!strcmp(name, "vkCreateWin32SurfaceKHR")) fn = (void*)&vk_CreateWin32SurfaceKHR;
    else if (!strcmp(name, "vkGetPhysicalDeviceWin32PresentationSupportKHR")) fn = (void*)&vk_GetPhysicalDeviceWin32PresentationSupportKHR;
    if (!fn) return nullptr;
    void* st = MakeStub(fn); g_overrides[name] = st; return st;
}
const char* name_keep(const char* n) { static std::vector<std::string*> keep; keep.push_back(new std::string(n)); return keep.back()->c_str(); }
void* forward_stub(void* host_fn, const char* name) {
    if (!host_fn) return nullptr;
    auto it = g_fwd.find(host_fn); if (it != g_fwd.end()) return it->second;
    auto s = sigs().find(name);
    if (s == sigs().end()) { fprintf(stderr, "vk: no signature for %s (skipped)\n", name); return nullptr; }
    void* st = MakeVkStub(host_fn, s->second, name_keep(name)); g_fwd[host_fn] = st; return st;
}
WL_API void* vk_GetInstanceProcAddr(void* inst, const char* name) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_trace) fprintf(stderr, "vk: guest asks GetInstanceProcAddr(%s)\n", name);
    if (void* o = override_stub(name)) return o;
    if (!open_host()) return nullptr;
    void* h = g_gipa(inst, name);
    void* r = forward_stub(h, name);
    if (g_trace || !h) fprintf(stderr, "vk: GetInstanceProcAddr(%s) -> %s\n", name, h ? "ok" : "NULL");
    return r;
}
WL_API void* vk_GetDeviceProcAddr(void* dev, const char* name) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (void* o = override_stub(name)) return o;
    if (!open_host()) return nullptr;
    if (!g_gdpa) { g_gdpa = (PFN_gipa)g_gipa(g_inst, "vkGetDeviceProcAddr"); if (!g_gdpa) g_gdpa = (PFN_gipa)g_gipa(nullptr, "vkGetDeviceProcAddr"); }
    void* h = g_gdpa ? g_gdpa(dev, name) : nullptr;
    return forward_stub(h, name);
}
}  // namespace
extern "C" __attribute__((visibility("default"))) void hybrid_set_window(void* w) { g_native_window = w; }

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
