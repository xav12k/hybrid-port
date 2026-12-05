// Shared Windows-program loader (used by the native test loader AND the FEX runner).
// Maps an exe/dll, applies relocations, connects imports (to our Windows layer or to other loaded dlls),
// reads exports, and runs DllMain. The host program supplies four small helpers (PeHost).
#pragma once
#include "winlayer.h"
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

#pragma pack(push, 1)
struct PeDosHdr { uint16_t magic; uint8_t pad[58]; uint32_t lfanew; };
struct PeFileHdr { uint16_t machine, nsec; uint32_t ts, symptr, nsym; uint16_t optsize, chars; };
struct PeDataDir { uint32_t rva, size; };
struct PeOptHdr64 {
    uint16_t magic; uint8_t lmaj, lmin; uint32_t codesz, initsz, uninitsz, entry, codebase;
    uint64_t imagebase; uint32_t secalign, filealign;
    uint16_t osmaj, osmin, imaj, imin, smaj, smin; uint32_t win32ver, imagesz, hdrsz, csum;
    uint16_t subsys, dllchars; uint64_t stkres, stkcom, heapres, heapcom; uint32_t ldrflags, ndirs;
    PeDataDir dirs[16];
};
struct PeSecHdr { char name[8]; uint32_t vsize, va, rawsize, rawptr, reloc, line; uint16_t nreloc, nline; uint32_t chars; };
struct PeImportDesc { uint32_t oft, ts, fwd, name, ft; };
struct PeRelocBlk { uint32_t rva, size; };
struct PeExportDir { uint32_t chars, ts; uint16_t maj, min; uint32_t name, base, nfuncs, nnames, funcs, names, ords; };
#pragma pack(pop)

struct PeHost {
    // Reserve memory. Try the wanted address; the real address is returned (nullptr = failed).
    uint8_t* (*map)(uint64_t wanted, size_t size);
    // Turn a Windows-layer function into something the program can call.
    void* (*make_stub)(void* fn);
    // Run program code and wait for the result (used for DllMain).
    uint64_t (*call)(uint64_t fn, uint64_t a, uint64_t b, uint64_t c);
    // Put a few bytes of program code in executable memory; returns its address.
    uint64_t (*make_code)(const uint8_t* code, size_t len);
    std::string dll_dir;   // where game dlls are looked for
    // Built-in modules the host program provides itself (for example the Vulkan bridge). May be null.
    uint64_t (*builtin_load)(const char* name) = nullptr;
    void* (*builtin_getproc)(uint64_t module, const char* name) = nullptr;
    // Names the program should get from program-side code instead of the Windows layer (the exception runtime). May be null.
    uint64_t (*override_import)(const char* name) = nullptr;
};

struct PeImage {
    std::string name;
    uint8_t* base = nullptr;
    uint64_t entry = 0;
    uint32_t size = 0;
    bool is_dll = false;
    std::unordered_map<std::string, uint64_t> exports;   // lowercase name -> address
};

// Every loaded exe/dll: needed to find the unwind tables (.pdata) of the code that is running.
struct PeModule { uint64_t base, size; uint32_t pdata_rva, pdata_size; std::string name; };
inline std::vector<PeModule>& pe_modules() { static std::vector<PeModule> v = [] { std::vector<PeModule> x; x.reserve(256); return x; }(); return v; }
// RUNTIME_FUNCTION lookup: returns the address of the entry for 'pc' (0 = none), and the module base.
inline uint64_t pe_find_function(uint64_t pc, uint64_t* basep) {
    for (auto& m : pe_modules()) {
        if (pc < m.base || pc >= m.base + m.size) continue;
        if (basep) *basep = m.base;
        const uint32_t* t = (const uint32_t*)(uintptr_t)(m.base + m.pdata_rva); uint32_t n = m.pdata_size / 12, rva = (uint32_t)(pc - m.base), lo = 0, hi = n;
        while (lo < hi) { uint32_t mid = (lo + hi) / 2; if (rva < t[mid * 3]) hi = mid; else if (rva >= t[mid * 3 + 1]) lo = mid + 1; else return m.base + m.pdata_rva + (uint64_t)mid * 12; }
        return 0;
    }
    return 0;
}
inline std::string pe_describe_address(uint64_t pc) {
    for (auto& m : pe_modules()) if (pc >= m.base && pc < m.base + m.size) { char b[200]; snprintf(b, sizeof b, "%s+0x%llx", m.name.c_str(), (unsigned long long)(pc - m.base)); return b; }
    char b[64]; snprintf(b, sizeof b, "0x%llx", (unsigned long long)pc); return b;
}

inline std::string pe_lower(const char* s) { std::string r = s; for (auto& c : r) c = (char)tolower((unsigned char)c); return r; }

inline std::unordered_map<std::string, std::shared_ptr<PeImage>>& pe_loaded() {
    static std::unordered_map<std::string, std::shared_ptr<PeImage>> m; return m;
}
inline PeHost*& pe_host() { static PeHost* h = nullptr; return h; }

inline bool pe_is_system_dll(const std::string& n) {
    static const char* sys[] = {"kernel32.dll", "kernelbase.dll", "user32.dll", "ntdll.dll", "advapi32.dll", "gdi32.dll", "shell32.dll", "ole32.dll", "ucrtbase.dll", "msvcrt.dll", "vcruntime140.dll", "setupapi.dll", "winmm.dll", "imm32.dll", "version.dll", "shlwapi.dll", "ws2_32.dll", "dwmapi.dll"};
    if (n.rfind("api-ms-win-", 0) == 0) return true;
    for (auto* s : sys) if (n == s) return true;
    return false;
}

std::shared_ptr<PeImage> pe_load(const std::string& dllname_or_path, std::string& err);

// Find a loaded (or loadable) game dll by name, e.g. "steam_api64.dll".
inline std::shared_ptr<PeImage> pe_get_dll(const char* name, std::string& err) {
    std::string low = pe_lower(name);
    auto it = pe_loaded().find(low);
    if (it != pe_loaded().end()) return it->second;
    return pe_load(low, err);
}

inline uint64_t pe_find_export(PeImage& img, const char* name) {
    auto it = img.exports.find(pe_lower(name));
    return it == img.exports.end() ? 0 : it->second;
}

inline std::shared_ptr<PeImage> pe_load(const std::string& nameOrPath, std::string& err) {
    PeHost& H = *pe_host();
    std::string low = pe_lower(nameOrPath.c_str());
    std::string path = nameOrPath;
    bool by_name = path.find('/') == std::string::npos && path.find('\\') == std::string::npos;
    if (by_name && !H.dll_dir.empty()) path = H.dll_dir + "/" + nameOrPath;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f && by_name) {   // our own files (DXVK, exception runtime) live in the runtime folder, not in the game folder
        const char* rt = getenv("HYBRID_RT_DIR");
        if (rt && *rt) f = fopen((std::string(rt) + "/" + nameOrPath).c_str(), "rb");
    }
    if (!f) { err = "cannot open " + path; return nullptr; }
    std::vector<uint8_t> d; fseek(f, 0, SEEK_END); d.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    if (fread(d.data(), 1, d.size(), f) != d.size()) { fclose(f); err = "read error"; return nullptr; }
    fclose(f);
    if (d.size() < sizeof(PeDosHdr) || ((PeDosHdr*)d.data())->magic != 0x5a4d) { err = path + ": not an exe/dll"; return nullptr; }
    auto* dos = (PeDosHdr*)d.data();
    if ((uint64_t)dos->lfanew + 4 + sizeof(PeFileHdr) + sizeof(PeOptHdr64) > d.size() || memcmp(d.data() + dos->lfanew, "PE\0\0", 4)) { err = path + ": bad PE"; return nullptr; }
    auto* fh = (PeFileHdr*)(d.data() + dos->lfanew + 4);
    auto* oh = (PeOptHdr64*)(fh + 1);
    if (fh->machine != 0x8664 || oh->magic != 0x20b) { err = path + ": not 64-bit"; return nullptr; }
    auto* secs = (PeSecHdr*)((uint8_t*)oh + fh->optsize);

    auto img = std::make_shared<PeImage>();
    img->name = low; img->is_dll = (fh->chars & 0x2000) != 0; img->size = oh->imagesz;
    if (getenv("HYBRID_PE_TRACE")) fprintf(stderr, "pe: loading %s\n", low.c_str());
    img->base = H.map(oh->imagebase, oh->imagesz);
    if (getenv("HYBRID_PE_TRACE")) fprintf(stderr, "pe: mapped at %p\n", (void*)img->base);
    if (!img->base) { err = "cannot reserve memory for " + path; return nullptr; }
    uint8_t* base = img->base;
    memcpy(base, d.data(), oh->hdrsz < d.size() ? oh->hdrsz : d.size());
    for (int i = 0; i < fh->nsec; i++) {
        if ((uint64_t)secs[i].rawptr + secs[i].rawsize > d.size() || (uint64_t)secs[i].va + secs[i].rawsize > oh->imagesz) { err = "section outside file"; return nullptr; }
        memcpy(base + secs[i].va, d.data() + secs[i].rawptr, secs[i].rawsize);
    }
    // Relocations, when we did not get the wanted address.
    int64_t delta = (int64_t)(uintptr_t)base - (int64_t)oh->imagebase;
    if (delta && oh->ndirs > 5 && oh->dirs[5].size) {
        uint8_t* p = base + oh->dirs[5].rva; uint8_t* end = p + oh->dirs[5].size;
        while (p + sizeof(PeRelocBlk) <= end) {
            auto* rb = (PeRelocBlk*)p;
            if (rb->size < sizeof(PeRelocBlk)) break;
            uint16_t* e = (uint16_t*)(rb + 1);
            for (uint32_t i = 0; i < (rb->size - sizeof(PeRelocBlk)) / 2; i++)
                if ((e[i] >> 12) == 10) *(int64_t*)(base + rb->rva + (e[i] & 0xfff)) += delta;
            p += rb->size;
        }
    }
    pe_modules().push_back({(uint64_t)(uintptr_t)base, oh->imagesz, oh->ndirs > 3 ? oh->dirs[3].rva : 0, oh->ndirs > 3 ? oh->dirs[3].size : 0, low});
    // Register early so dlls that import each other do not loop forever.
    if (img->is_dll) pe_loaded()[low] = img;

    // Exports.
    if (oh->ndirs > 0 && oh->dirs[0].size) {
        auto* ed = (PeExportDir*)(base + oh->dirs[0].rva);
        auto* names = (uint32_t*)(base + ed->names); auto* ords = (uint16_t*)(base + ed->ords); auto* funcs = (uint32_t*)(base + ed->funcs);
        for (uint32_t i = 0; i < ed->nnames; i++) {
            uint32_t rva = funcs[ords[i]];
            if (rva >= oh->dirs[0].rva && rva < oh->dirs[0].rva + oh->dirs[0].size) continue;   // forwarder: not supported yet
            img->exports[pe_lower((const char*)(base + names[i]))] = (uint64_t)(uintptr_t)(base + rva);
        }
    }
    // Imports.
    int missing = 0, total = 0;
    if (oh->ndirs > 1 && oh->dirs[1].size) {
        for (auto* id = (PeImportDesc*)(base + oh->dirs[1].rva); id->name; id++) {
            const char* dll = (const char*)(base + id->name);
            if (getenv("HYBRID_PE_TRACE")) fprintf(stderr, "pe: imports from %s\n", dll);
            std::string dlow = pe_lower(dll);
            std::shared_ptr<PeImage> other;
            if (!pe_is_system_dll(dlow)) { std::string e2; other = pe_get_dll(dll, e2); if (!other) { fprintf(stderr, "pe: %s needs %s: %s\n", low.c_str(), dll, e2.c_str()); } }
            auto* thunk = (uint64_t*)(base + id->ft);
            auto* look = (uint64_t*)(base + (id->oft ? id->oft : id->ft));
            for (; *look; look++, thunk++, total++) {
                char ord[16]; const char* name;
                if (*look >> 63) { snprintf(ord, sizeof ord, "#%u", (unsigned)(*look & 0xffff)); name = ord; }
                else name = (const char*)(base + (*look & 0x7fffffff) + 2);
                uint64_t addr = 0;
                if (getenv("HYBRID_PE_TRACE")) fprintf(stderr, "pe:   %s\n", name);
                if (other) addr = pe_find_export(*other, name);
                else {
                    size_t blen = 0; bool tr = getenv("HYBRID_PE_TRACE") != nullptr;
                    if (tr) fprintf(stderr, "pe:   .override\n");
                    if (H.override_import && (addr = H.override_import(name))) {}
                    else if (tr && fprintf(stderr, "pe:   .code\n") < 0) {}
                    else if (const uint8_t* code = wl_resolve_code(dll, name, &blen)) addr = H.make_code(code, blen);
                    else if (tr && fprintf(stderr, "pe:   .resolve\n") < 0) {}
                    else if (void* fn = wl_resolve(dll, name)) { if (tr) fprintf(stderr, "pe:   .stub\n"); addr = (uint64_t)(uintptr_t)H.make_stub(fn); }
                }
                if (!addr) { missing++; if (other) fprintf(stderr, "pe: %s: %s does not export %s\n", low.c_str(), dll, name); }
                *thunk = addr;
            }
        }
    }
    fprintf(stderr, "pe: %s: %d imports, %d missing\n", low.c_str(), total, missing);
    for (size_t i = 0; i < wl_missing_count(); i++) fprintf(stderr, "  missing: %s\n", wl_missing_at(i));
    if (missing) { err = "missing imports in " + low; if (img->is_dll) pe_loaded().erase(low); return nullptr; }
    img->entry = (uint64_t)(uintptr_t)(base + oh->entry);
    if (img->is_dll && oh->entry) {
        uint64_t ok = H.call(img->entry, (uint64_t)(uintptr_t)base, 1 /*DLL_PROCESS_ATTACH*/, 0);
        if (!(ok & 0xFFFFFFFFu)) { err = "DllMain of " + low + " failed"; pe_loaded().erase(low); return nullptr; }
    }
    return img;
}

// Hooks that let the program (LoadLibraryA / GetProcAddress / GetModuleHandle) reach game dlls.
inline uint64_t pe_layer_load(const char* name) {
    if (pe_host()->builtin_load) { uint64_t h = pe_host()->builtin_load(name); if (h) return h; }
    std::string e; auto img = pe_get_dll(name, e);
    if (!img) { fprintf(stderr, "LoadLibrary(%s) failed: %s\n", name, e.c_str()); return 0; }
    return (uint64_t)(uintptr_t)img->base;
}
inline void* pe_layer_getproc(uint64_t handle, const char* name) {
    if (pe_host()->builtin_getproc) { if (void* p = pe_host()->builtin_getproc(handle, name)) return p; }
    for (auto& kv : pe_loaded()) if ((uint64_t)(uintptr_t)kv.second->base == handle) return (void*)(uintptr_t)pe_find_export(*kv.second, name);
    return nullptr;
}
// The exception runtime: a small dll (hybridrt.dll) that runs inside the program. lookup/unhandled are host functions it calls.
inline std::shared_ptr<PeImage>& pe_rt_image() { static std::shared_ptr<PeImage> r; return r; }
inline uint64_t pe_rt_override(const char* name) {
    static const char* names[] = {"raiseexception", "rtlunwindex", "rtlvirtualunwind", "rtllookupfunctionentry", "rtlcapturecontext", "rtlrestorecontext", "__c_specific_handler"};
    std::string l = pe_lower(name); bool ok = false; for (auto* n : names) if (l == n) ok = true;
    if (getenv("HYBRID_PE_TRACE")) fprintf(stderr, "pe:   .override ok=%d\n", (int)ok);
    if (!ok || !pe_rt_image()) return 0;
    return pe_find_export(*pe_rt_image(), name);
}
inline bool pe_rt_setup(const char* dll, void* lookup_fn, void* unhandled_fn) {
    PeHost& H = *pe_host(); std::string e; auto rt = pe_load(dll, e);
    if (!rt) { fprintf(stderr, "pe: no exception runtime (%s)\n", e.c_str()); return false; }
    pe_rt_image() = rt; pe_loaded()["hybridrt.dll"] = rt;
    uint64_t init = pe_find_export(*rt, "rt_init");
    uint64_t s1 = (uint64_t)(uintptr_t)H.make_stub(lookup_fn), s2 = (uint64_t)(uintptr_t)H.make_stub(unhandled_fn);
    fprintf(stderr, "pe: exception runtime: rt_init=0x%llx stubs=0x%llx,0x%llx\n", (unsigned long long)init, (unsigned long long)s1, (unsigned long long)s2);
    if (!init || !s1 || !s2) { fprintf(stderr, "pe: exception runtime incomplete\n"); return false; }
    H.call(init, s1, s2, 0);
    fprintf(stderr, "pe: exception runtime ready\n");
    H.override_import = pe_rt_override;
    return true;
}
inline void pe_install(PeHost* h) {
    pe_host() = h;
    wl_set_dll_hooks(pe_layer_load, pe_layer_getproc);
}
