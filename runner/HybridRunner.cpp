// Our own runner on top of FEXCore. Loads a Windows x64 .exe, connects its imports to our
// Windows layer, and runs it through FEX (x86-64 -> ARM64). Windows calls reach our layer
// through a tiny stub:  mov r10,rcx ; mov eax,0x10000+N ; syscall ; ret
// FEX hands every syscall number >= 0x10000 to HybridHostCall (patch 0004).
#include "LinuxSyscalls/LinuxAllocator.h"
#include "LinuxSyscalls/Syscalls.h"
#include "LinuxSyscalls/x64/Syscalls.h"
#include "LinuxSyscalls/SignalDelegator.h"

#include "Common/Config.h"
#include "Common/HostFeatures.h"
#include "Common/Linux/SBRKAllocations.h"

#include <FEXCore/Config/Config.h>
#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/HostFeatures.h>
#include <FEXCore/Core/SignalDelegator.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/Utils/Allocator.h>
#include <FEXCore/Utils/LogManager.h>
#include <FEXCore/fextl/memory.h>

#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <mutex>
#include <thread>
#include <sys/mman.h>
#include "winlayer.h"

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif

#define STEP(x) do { fprintf(stderr, "STEP: %s\n", x); fflush(stderr); } while (0)

static void MsgHandler(LogMan::DebugLevels Level, const char* Message) { fprintf(stderr, "%s %s\n", LogMan::DebugLevelStr(Level), Message); }
static void AssertHandler(const char* Message) { fprintf(stderr, "A %s\n", Message); fflush(nullptr); }

// ---------- PE file layout ----------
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

// ---------- host calls from the guest ----------
static std::vector<void*> g_calls;      // index -> function in our Windows layer
static uint64_t g_unknown = 0;

static uint64_t HostCall(FEXCore::Core::CpuStateFrame* Frame, uint64_t N) {
  auto& g = Frame->State.gregs;
  uint64_t a = g[FEXCore::X86State::REG_R10], b = g[FEXCore::X86State::REG_RDX];
  uint64_t c = g[FEXCore::X86State::REG_R8], d = g[FEXCore::X86State::REG_R9];
  if (N >= g_calls.size() || !g_calls[N]) { g_unknown++; return 0; }
  const uint64_t* sp = (const uint64_t*)g[FEXCore::X86State::REG_RSP];   // [0]=return address, [1..4]=shadow space
  return ((WL_API uint64_t(*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))g_calls[N])(a, b, c, d, sp[5], sp[6], sp[7]);
}

// ---------- stop when the guest runs 'hlt' ----------
static thread_local jmp_buf g_jump;
static bool g_fault = false;
[[noreturn]] static void SyncHandler(FEXCore::Context::Context*, FEXCore::Core::CpuStateFrame* Frame) {
  auto T = FEX::HLE::ThreadManager::GetStateObjectFromCPUState(Frame);
  auto& F = T->Thread->CurrentFrame->SynchronousFaultData;
  g_fault = F.Signal != FEXCore::Core::FAULT_SIGSEGV || reinterpret_cast<uint8_t*>(T->Thread->CurrentFrame->State.rip)[0] != 0xF4;
  longjmp(g_jump, 1);
}


// ---------- shared state for stubs and extra guest threads ----------
static FEXCore::Context::Context* g_ctx = nullptr;
static FEX::HLE::SyscallHandler* g_sys = nullptr;
static FEX::HLE::SignalDelegator* g_sig = nullptr;
static uint8_t* g_stubs = nullptr;
static size_t g_used = 16;
static std::mutex g_stub_mu;

static uint8_t* GuestMap(uint64_t addr, size_t size) {
  void* r = g_sys->GuestMmap(nullptr, (void*)addr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANONYMOUS | MAP_PRIVATE | (addr ? MAP_FIXED : 0), -1, 0);
  return (r == MAP_FAILED || (addr && r != (void*)addr)) ? nullptr : (uint8_t*)r;
}

// Makes a guest-callable stub for one layer function and returns the stub's address.
static void* MakeStub(void* fn) {
  std::lock_guard<std::mutex> lk(g_stub_mu);
  if (g_used + 16 > 0x10000) return nullptr;
  uint32_t n = (uint32_t)g_calls.size(); g_calls.push_back(fn);
  uint32_t num = 0x10000 + n;
  uint8_t* s = g_stubs + g_used; g_used += 16;
  const uint8_t code[] = {0x49, 0x89, 0xCA, 0xB8, (uint8_t)num, (uint8_t)(num >> 8), (uint8_t)(num >> 16), (uint8_t)(num >> 24), 0x0F, 0x05, 0xC3};
  memcpy(s, code, sizeof code);
  return s;
}

// Starts another guest thread: its own FEX thread running on its own host thread.
static void SpawnThread(uint64_t entry, uint64_t param, void* token) {
  std::thread([=] {
    uint8_t* stack = GuestMap(0, 0x100000);
    if (!stack) { wl_thread_done(token, 0xFFFFFFFFu); return; }
    auto T = g_sys->TM.CreateThread();
    auto* F = T->Thread->CurrentFrame;
    F->Pointers.SynchronousExceptionHandler = reinterpret_cast<uintptr_t>(&SyncHandler);
    uint64_t sp = (uint64_t)(uintptr_t)(stack + 0x100000) - 0x108;
    *(uint64_t*)sp = (uint64_t)(uintptr_t)g_stubs;                 // return address -> hlt
    F->State.rip = entry;
    F->State.gregs[FEXCore::X86State::REG_RSP] = sp;
    F->State.gregs[FEXCore::X86State::REG_RCX] = param;           // first argument (Windows convention)
    g_sys->TM.TrackThread(T);
    g_sig->RegisterTLSState(T);
    if (!setjmp(g_jump)) g_ctx->ExecuteThread(T->Thread);
    uint32_t code = (uint32_t)T->Thread->CurrentFrame->State.gregs[FEXCore::X86State::REG_RAX];
    g_sig->UninstallTLSState(T);
    g_sys->TM.DestroyThread(T, true);
    wl_thread_done(token, code);
  }).detach();
}

int main(int argc, char** argv, char** const envp) {
  STEP("start");
  void* SBRKPointer = reinterpret_cast<void*>(~0ULL); (void)SBRKPointer;
  LogMan::Throw::InstallHandler(AssertHandler);
  LogMan::Msg::InstallHandler(MsgHandler);
  if (argc < 2) { fprintf(stderr, "usage: %s program.exe\n", argv[0]); return 100; }

  // Read the exe.
  FILE* f = fopen(argv[1], "rb");
  if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 100; }
  std::vector<uint8_t> d; fseek(f, 0, SEEK_END); d.resize(ftell(f)); fseek(f, 0, SEEK_SET);
  if (fread(d.data(), 1, d.size(), f) != d.size()) return 100;
  fclose(f);
  if (d.size() < sizeof(DosHdr) || ((DosHdr*)d.data())->magic != 0x5a4d) { fprintf(stderr, "not an exe\n"); return 100; }
  auto* dos = (DosHdr*)d.data();
  if (dos->lfanew + 4 + sizeof(FileHdr) + sizeof(OptHdr64) > d.size() || memcmp(d.data() + dos->lfanew, "PE\0\0", 4)) { fprintf(stderr, "bad PE\n"); return 100; }
  auto* fh = (FileHdr*)(d.data() + dos->lfanew + 4);
  auto* oh = (OptHdr64*)(fh + 1);
  if (fh->machine != 0x8664 || oh->magic != 0x20b) { fprintf(stderr, "not 64-bit\n"); return 100; }
  auto* secs = (SecHdr*)((uint8_t*)oh + fh->optsize);

  // Start FEX.
  FEX::Config::InitializeConfigs(FEX::Config::PortableInformation {});
  FEXCore::Config::Initialize();
  FEXCore::Config::AddLayer(FEX::Config::CreateEnvironmentLayer(envp));
  FEXCore::Config::Load();
  FEXCore::Config::Set(FEXCore::Config::CONFIG_IS64BIT_MODE, "1");
  STEP("config loaded");
  auto HostFeatures = FEX::FetchHostFeatures(true);
  auto CTX = FEXCore::Context::Context::CreateNewContext(HostFeatures);
  auto Signals = FEX::HLE::CreateSignalDelegator(CTX.get(), {}, HostFeatures.SupportsAVX(), HostFeatures.SupportsSVE256());
  auto Sys = FEX::HLE::x64::CreateHandler(CTX.get(), Signals.get(), nullptr);
  CTX->SetSignalDelegator(Signals.get());
  CTX->SetSyscallHandler(Sys.get());
  FEX::HLE::HybridHostCall = HostCall;
  if (!CTX->InitCore()) return 1;
  STEP("core initialized");
  g_ctx = CTX.get(); g_sys = Sys.get(); g_sig = Signals.get();

  auto Map = [&](uint64_t addr, size_t size) -> uint8_t* { return GuestMap(addr, size); };

  // Map the program at its wanted address (no relocations needed then).
  uint8_t* base = Map(oh->imagebase, oh->imagesz);
  if (!base) { fprintf(stderr, "cannot map exe at its image base\n"); return 100; }
  memcpy(base, d.data(), oh->hdrsz < d.size() ? oh->hdrsz : d.size());
  for (int i = 0; i < fh->nsec; i++) {
    if ((uint64_t)secs[i].rawptr + secs[i].rawsize > d.size() || (uint64_t)secs[i].va + secs[i].rawsize > oh->imagesz) { fprintf(stderr, "bad section\n"); return 100; }
    memcpy(base + secs[i].va, d.data() + secs[i].rawptr, secs[i].rawsize);
  }
  STEP("exe mapped");

  wl_set_image_base((uint64_t)(uintptr_t)base);
  // Stubs + stack + the 'hlt' the program returns to.
  uint8_t* stubs = Map(0, 0x10000);
  uint8_t* stack = Map(0, 0x100000);
  if (!stubs || !stack) { fprintf(stderr, "cannot map stubs/stack\n"); return 100; }
  stubs[0] = 0xF4;  // hlt: where main returns to
  g_stubs = stubs;
  g_calls.reserve(4000);   // never reallocate while other guest threads read it
  wl_set_stub_maker(MakeStub);
  wl_set_thread_spawner(SpawnThread);

  int total = 0, missing = 0;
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
        if (!fn) { missing++; continue; }
        uint8_t* s = (uint8_t*)MakeStub(fn);
        if (!s) { fprintf(stderr, "out of stub space\n"); return 100; }
        *thunk = (uint64_t)(uintptr_t)s;
      }
    }
  }
  fprintf(stderr, "runner: %d imports, %d missing\n", total, missing);
  for (size_t i = 0; i < wl_missing_count(); i++) fprintf(stderr, "  missing: %s\n", wl_missing_at(i));
  if (missing) return 101;

  auto Thread = Sys->TM.CreateThread();
  Thread->Thread->CurrentFrame->Pointers.SynchronousExceptionHandler = reinterpret_cast<uintptr_t>(&SyncHandler);
  uint64_t sp = (uint64_t)(uintptr_t)(stack + 0x100000) - 0x108;   // sp%16==8 at function entry (extra room so stack arguments can be read)
  *(uint64_t*)sp = (uint64_t)(uintptr_t)stubs;                     // return address -> hlt
  Thread->Thread->CurrentFrame->State.rip = (uint64_t)(uintptr_t)(base + oh->entry);
  Thread->Thread->CurrentFrame->State.gregs[FEXCore::X86State::REG_RSP] = sp;
  Sys->TM.TrackThread(Thread);
  Signals->RegisterTLSState(Thread);

  if (!setjmp(g_jump)) {
    STEP("running guest code");
    CTX->ExecuteThread(Thread->Thread);
  }
  uint64_t rax = Thread->Thread->CurrentFrame->State.gregs[FEXCore::X86State::REG_RAX];
  fprintf(stderr, "runner: faulted=%s, unknown host calls=%llu, program returned %d\n", g_fault ? "YES" : "no", (unsigned long long)g_unknown, (int)rax);
  fflush(nullptr);
  _exit(g_fault ? 102 : (int)(rax & 0xff));   // skip slow shutdown
}
