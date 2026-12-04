// Stage 3 loader: maps a Windows x64 exe into memory, connects its imports to our
// Windows layer, and runs its entry point. Host test version (x86-64 Linux).
// On the phone, FEX will run this same logic for the guest program.
#include "winlayer.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <sys/mman.h>
#include <thread>

#pragma pack(push, 1)
struct DosHdr { uint16_t magic; uint8_t pad[58]; uint32_t lfanew; };
struct FileHdr { uint16_t machine, nsec; uint32_t ts, symptr, nsym; uint16_t optsize, chars; };
struct DataDir { uint32_t rva, size; };
struct OptHdr64 {
    uint16_t magic; uint8_t lmaj, lmin; uint32_t codesz, initsz, uninitsz, entry, codebase;
    uint64_t imagebase; uint32_t secalign, filealign;
    uint16_t osmaj, osmin, imaj, imin, smaj, smin; uint32_t win32ver, imagesz, hdrsz, csum;
    uint16_t subsys, dllchars; uint64_t stkres, stkcom, heapres, heapcom; uint32_t ldrflags, ndirs;
    DataDir dirs[16];
};
struct SecHdr { char name[8]; uint32_t vsize, va, rawsize, rawptr, reloc, line; uint16_t nreloc, nline; uint32_t chars; };
struct ImportDesc { uint32_t oft, ts, fwd, name, ft; };
struct RelocBlk { uint32_t rva, size; };
#pragma pack(pop)

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif

static void native_spawn(uint64_t entry, uint64_t param, void* token) {
    std::thread([=] { uint32_t rc = ((WL_API uint32_t (*)(uint64_t))entry)(param); wl_thread_done(token, rc); }).detach();
}
static bool fail(const char* m) { fprintf(stderr, "loader: %s\n", m); return false; }

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s program.exe\n", argv[0]); return 100; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "loader: cannot open %s\n", argv[1]); return 100; }
    std::vector<uint8_t> d; { fseek(f, 0, SEEK_END); d.resize(ftell(f)); fseek(f, 0, SEEK_SET); if (fread(d.data(), 1, d.size(), f) != d.size()) return 100; fclose(f); }

    if (d.size() < sizeof(DosHdr)) return fail("file too small"), 100;
    auto* dos = (DosHdr*)d.data();
    if (dos->magic != 0x5a4d) return fail("not an exe"), 100;
    if (dos->lfanew + 4 + sizeof(FileHdr) + sizeof(OptHdr64) > d.size()) return fail("bad header"), 100;
    if (memcmp(d.data() + dos->lfanew, "PE\0\0", 4)) return fail("no PE signature"), 100;
    auto* fh = (FileHdr*)(d.data() + dos->lfanew + 4);
    auto* oh = (OptHdr64*)(fh + 1);
    if (fh->machine != 0x8664 || oh->magic != 0x20b) return fail("not a 64-bit exe"), 100;
    auto* secs = (SecHdr*)((uint8_t*)oh + fh->optsize);

    size_t size = oh->imagesz;
    uint8_t* base = (uint8_t*)mmap((void*)oh->imagebase, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (base == MAP_FAILED)
        base = (uint8_t*)mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return fail("cannot reserve memory"), 100;

    memcpy(base, d.data(), oh->hdrsz < d.size() ? oh->hdrsz : d.size());
    for (int i = 0; i < fh->nsec; i++) {
        if ((uint64_t)secs[i].rawptr + secs[i].rawsize > d.size() || (uint64_t)secs[i].va + secs[i].rawsize > size)
            return fail("section outside file"), 100;
        memcpy(base + secs[i].va, d.data() + secs[i].rawptr, secs[i].rawsize);
    }

    // Relocations (only needed when we could not get the preferred address).
    int64_t delta = (int64_t)(uintptr_t)base - (int64_t)oh->imagebase;
    if (delta && oh->ndirs > 5 && oh->dirs[5].size) {
        uint8_t* p = base + oh->dirs[5].rva; uint8_t* end = p + oh->dirs[5].size;
        while (p + sizeof(RelocBlk) <= end) {
            auto* rb = (RelocBlk*)p;
            if (rb->size < sizeof(RelocBlk)) break;
            uint16_t* e = (uint16_t*)(rb + 1);
            for (uint32_t i = 0; i < (rb->size - sizeof(RelocBlk)) / 2; i++)
                if ((e[i] >> 12) == 10) *(int64_t*)(base + rb->rva + (e[i] & 0xfff)) += delta;
            p += rb->size;
        }
    }

    wl_set_thread_spawner(native_spawn);
    wl_set_image_base((uint64_t)(uintptr_t)base);
    // Imports: ask the Windows layer for every function.
    int missing = 0, total = 0;
    if (oh->ndirs > 1 && oh->dirs[1].size) {
        for (auto* id = (ImportDesc*)(base + oh->dirs[1].rva); id->name; id++) {
            const char* dll = (const char*)(base + id->name);
            auto* thunk = (uint64_t*)(base + id->ft);
            auto* look = (uint64_t*)(base + (id->oft ? id->oft : id->ft));
            for (; *look; look++, thunk++, total++) {
                char ord[16]; const char* name;
                if (*look >> 63) { snprintf(ord, sizeof ord, "#%u", (unsigned)(*look & 0xffff)); name = ord; }
                else name = (const char*)(base + (*look & 0x7fffffff) + 2);
                void* fn = wl_resolve(dll, name);
                if (!fn) missing++;
                *thunk = (uint64_t)(uintptr_t)fn;
            }
        }
    }
    printf("loader: %d imports, %d missing\n", total, missing);
    for (size_t i = 0; i < wl_missing_count(); i++) printf("  missing: %s\n", wl_missing_at(i));
    if (missing) return 101;

    auto entry = (WL_API int (*)())(base + oh->entry);
    int rc = entry();
    printf("loader: program returned %d\n", rc);
    return rc;
}
