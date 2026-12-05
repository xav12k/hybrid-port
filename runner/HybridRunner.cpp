// Our own runner on top of FEXCore. Loads a Windows x64 .exe (and its dlls), connects imports to our
// Windows layer, and runs it through FEX (x86-64 -> ARM64). Windows calls reach our layer through a tiny stub:
//   mov r10,rcx ; mov eax,0x10000+N ; syscall ; ret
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
#include <mutex>
#include <atomic>
#include <thread>
#include <sys/mman.h>
#include <unistd.h>
#include "pe.h"

#if defined(__x86_64__)
#define WL_API __attribute__((ms_abi))
#else
#define WL_API
#endif

#define STEP(x) do { fprintf(stderr, "STEP: %s\n", x); fflush(stderr); } while (0)

static void MsgHandler(LogMan::DebugLevels Level, const char* Message) { fprintf(stderr, "%s %s\n", LogMan::DebugLevelStr(Level), Message); }
static void AssertHandler(const char* Message) { fprintf(stderr, "A %s\n", Message); fflush(nullptr); }

static FEXCore::Context::Context* g_ctx = nullptr;
static FEX::HLE::SyscallHandler* g_sys = nullptr;
static FEX::HLE::SignalDelegator* g_sig = nullptr;
static uint8_t* g_stubs = nullptr;       // stub area: [0] = 'hlt' (guest threads return here), then call stubs
static size_t g_used = 16;
static uint8_t* g_peb = nullptr;
static std::mutex g_stub_mu;
static std::vector<void*> g_calls;       // stub number -> function in our Windows layer
static std::vector<const char*> g_names;    // stub number -> Vulkan function name (for tracing)
static bool g_vktrace = getenv("HYBRID_VK_TRACE") != nullptr;
static std::vector<const char*> g_sigs;     // stub number -> parameter signature (generic Vulkan forwarders)
static std::vector<uint8_t> g_kinds;       // stub number -> 0 integer result, 1 float result, 2 double result
static bool g_avx = false;
static uint64_t g_unknown = 0;
static bool g_fault = false;

// ---------- calls from the guest into our layer (up to 7 arguments) ----------
static uint64_t* XmmLow(FEXCore::Core::CpuStateFrame* F, int i) { return g_avx ? &F->State.xmm.avx.data[i][0] : &F->State.xmm.sse.data[i][0]; }
static uint64_t HostCallImpl(FEXCore::Core::CpuStateFrame* Frame, uint64_t N);
// Optional ring buffer of the last calls into our layer (HYBRID_CALL_RING=1); dumped when the program aborts or exits.
static bool g_ring_on = getenv("HYBRID_CALL_RING") != nullptr;
struct RingEnt { uint32_t n; uint64_t a, b, res; };
static RingEnt g_ring[96]; static std::atomic<uint64_t> g_ring_pos{0};
static void RingDump() {
  uint64_t end = g_ring_pos.load(), start = end > 96 ? end - 96 : 0;
  fprintf(stderr, "== last calls into the layer ==\n");
  for (uint64_t i = start; i < end; i++) { auto& e = g_ring[i % 96]; fprintf(stderr, "  %s(0x%llx, 0x%llx) -> 0x%llx\n", e.n < g_names.size() && g_names[e.n] ? g_names[e.n] : "?", (unsigned long long)e.a, (unsigned long long)e.b, (unsigned long long)e.res); }
}
static uint64_t HostCall(FEXCore::Core::CpuStateFrame* Frame, uint64_t N) {
  if (!g_ring_on) return HostCallImpl(Frame, N);
  auto& g = Frame->State.gregs;
  uint64_t a = g[FEXCore::X86State::REG_R10], b = g[FEXCore::X86State::REG_RDX];
  const char* nm = N < g_names.size() ? g_names[N] : nullptr;
  if (nm && (strstr(nm, "!abort") || strstr(nm, "!exit") || strstr(nm, "!_exit") || strstr(nm, "!exitprocess") || strstr(nm, "!terminateprocess"))) RingDump();
  uint64_t r = HostCallImpl(Frame, N);
  uint64_t pos = g_ring_pos.fetch_add(1); g_ring[pos % 96] = {(uint32_t)N, a, b, r};
  return r;
}
static uint64_t HostCallImpl(FEXCore::Core::CpuStateFrame* Frame, uint64_t N) {
  auto& g = Frame->State.gregs;
  uint64_t a = g[FEXCore::X86State::REG_R10], b = g[FEXCore::X86State::REG_RDX];
  uint64_t c = g[FEXCore::X86State::REG_R8], d = g[FEXCore::X86State::REG_R9];
  if (N >= g_calls.size() || !g_calls[N]) { g_unknown++; return 0; }
  const uint64_t* sp = (const uint64_t*)g[FEXCore::X86State::REG_RSP];   // [0]=return address, [1..4]=shadow space, [5..]=extra arguments
  // Floating-point arguments travel in xmm0..3 (by position). On ARM the callee reads them from v0..v3 in order.
  double x[4]; for (int i = 0; i < 4; i++) memcpy(&x[i], XmmLow(Frame, i), 8);
  void* fn = g_calls[N];
  if (g_kinds[N] == 3) {   // generic forwarder: move arguments from the Windows convention to the phone's convention
    const char* sig = g_sigs[N];
    uint64_t ints[8] = {0}, over[10] = {0}; uint64_t fl[8] = {0}; int ni = 0, nf = 0, no = 0;
    uint64_t reg[4] = {a, b, c, d};
    for (int i = 0; sig[i]; i++) {
      bool isf = sig[i] == 'f';
      uint64_t v = i < 4 ? (isf ? *XmmLow(Frame, i) : reg[i]) : sp[1 + i];
      if (isf) { if (nf < 8) fl[nf++] = v; else if (no < 10) over[no++] = v; }
      else     { if (ni < 8) ints[ni++] = v; else if (no < 10) over[no++] = v; }
    }
    double dd[8]; for (int i = 0; i < 8; i++) memcpy(&dd[i], &fl[i], 8);
    uint64_t res = ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                          double, double, double, double, double, double, double, double,
                          uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))fn)(
        ints[0], ints[1], ints[2], ints[3], ints[4], ints[5], ints[6], ints[7], dd[0], dd[1], dd[2], dd[3], dd[4], dd[5], dd[6], dd[7],
        over[0], over[1], over[2], over[3], over[4], over[5], over[6], over[7], over[8], over[9]);
    if (g_vktrace) fprintf(stderr, "vk> %s -> %d\n", g_names[N] ? g_names[N] : "?", (int)(int32_t)res);
    return res;
  }
  switch (g_kinds[N]) {
  case 1: {
    float r = ((WL_API float (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double))fn)(a, b, c, d, sp[5], sp[6], sp[7], x[0], x[1], x[2], x[3]);
    uint64_t bits = 0; memcpy(&bits, &r, 4);
    static int shown = 0;
    if (shown++ < 4) { uint64_t x0, x1; memcpy(&x0, &x[0], 8); memcpy(&x1, &x[1], 8); fprintf(stderr, "== fpcall: xmm0=0x%llx xmm1=0x%llx avx_layout=%d result=0x%llx\n", (unsigned long long)x0, (unsigned long long)x1, (int)g_avx, (unsigned long long)bits); }
    XmmLow(Frame, 0)[0] = bits; return g[FEXCore::X86State::REG_RAX];
  }
  case 2: {
    double r = ((WL_API double (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double))fn)(a, b, c, d, sp[5], sp[6], sp[7], x[0], x[1], x[2], x[3]);
    memcpy(XmmLow(Frame, 0), &r, 8); return g[FEXCore::X86State::REG_RAX];
  }
  default:
    return ((WL_API uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double))fn)(a, b, c, d, sp[5], sp[6], sp[7], x[0], x[1], x[2], x[3]);
  }
}

// ---------- stop when the guest runs 'hlt' ----------
static thread_local jmp_buf g_jump;
[[noreturn]] static void SyncHandler(FEXCore::Context::Context*, FEXCore::Core::CpuStateFrame* Frame) {
  auto T = FEX::HLE::ThreadManager::GetStateObjectFromCPUState(Frame);
  auto& F = T->Thread->CurrentFrame->SynchronousFaultData;
  if (F.Signal != FEXCore::Core::FAULT_SIGSEGV || reinterpret_cast<uint8_t*>(T->Thread->CurrentFrame->State.rip)[0] != 0xF4) {
    g_fault = true;
    fprintf(stderr, "runner: guest fault at rip=%p signal=%d\n", (void*)T->Thread->CurrentFrame->State.rip, (int)F.Signal);
  }
  longjmp(g_jump, 1);
}

// ---------- memory ----------
static uint8_t* GuestMap(uint64_t addr, size_t size, bool exact) {
  void* r = g_sys->GuestMmap(nullptr, (void*)addr, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                             MAP_ANONYMOUS | MAP_PRIVATE | ((addr && exact) ? MAP_FIXED : 0), -1, 0);
  if (r == MAP_FAILED) return nullptr;
  if (addr && exact && r != (void*)addr) return nullptr;
  return (uint8_t*)r;
}
static uint8_t* PeMap(uint64_t wanted, size_t size) { return GuestMap(wanted, size, false); }   // wanted address is only a hint

void* MakeStub(void* fn) {
  std::lock_guard<std::mutex> lk(g_stub_mu);
  if (g_used + 16 > 0x10000) return nullptr;
  uint32_t n = (uint32_t)g_calls.size(); g_calls.push_back(fn); g_kinds.push_back((uint8_t)wl_fp_kind(fn)); g_sigs.push_back(nullptr); g_names.push_back(g_ring_on ? wl_name_of(fn) : nullptr);
  uint32_t num = 0x10000 + n;
  uint8_t* s = g_stubs + g_used; g_used += 16;
  const uint8_t code[] = {0x49, 0x89, 0xCA, 0xB8, (uint8_t)num, (uint8_t)(num >> 8), (uint8_t)(num >> 16), (uint8_t)(num >> 24), 0x0F, 0x05, 0xC3};
  memcpy(s, code, sizeof code);
  return s;
}

// Generic forwarder to a host function: 'sig' has one letter per parameter ('i' integer/pointer, 'f' float/double).
void* MakeVkStub(void* fn, const char* sig, const char* name) {
  std::lock_guard<std::mutex> lk(g_stub_mu);
  if (g_used + 16 > 0x10000) return nullptr;
  uint32_t n = (uint32_t)g_calls.size(); g_calls.push_back(fn); g_kinds.push_back(3); g_sigs.push_back(sig); g_names.push_back(name);
  uint32_t num = 0x10000 + n;
  uint8_t* s = g_stubs + g_used; g_used += 16;
  const uint8_t code[] = {0x49, 0x89, 0xCA, 0xB8, (uint8_t)num, (uint8_t)(num >> 8), (uint8_t)(num >> 16), (uint8_t)(num >> 24), 0x0F, 0x05, 0xC3};
  memcpy(s, code, sizeof code);
  return s;
}

static uint64_t MakeCode(const uint8_t* code, size_t len) {
  std::lock_guard<std::mutex> lk(g_stub_mu);
  size_t need = (len + 15) & ~15ull;
  if (g_used + need > 0x10000) return 0;
  uint8_t* s = g_stubs + g_used; g_used += need;
  memcpy(s, code, len);
  return (uint64_t)(uintptr_t)s;
}

// ---------- running guest code on its own FEX thread ----------
// Runs entry(a,b,c) on a fresh FEX thread (with its own Windows thread info block) and returns RAX.
static uint64_t RunGuestBody(uint64_t entry, uint64_t a, uint64_t b, uint64_t c) {
  const size_t kStack = 0x100000;
  uint8_t* stack = GuestMap(0, kStack, true);
  uint8_t* teb = GuestMap(0, 0x4000, true);
  if (!stack || !teb) return 0xFFFFFFFFu;
  memset(teb, 0, 0x4000);
  *(uint64_t*)(teb + 0x08) = (uint64_t)(uintptr_t)(stack + kStack);   // stack base (top)
  *(uint64_t*)(teb + 0x10) = (uint64_t)(uintptr_t)stack;              // stack limit (bottom)
  *(uint64_t*)(teb + 0x30) = (uint64_t)(uintptr_t)teb;                // TEB points to itself
  *(uint64_t*)(teb + 0x00) = ~0ull;                                   // no exception chain
  *(uint64_t*)(teb + 0x40) = (uint64_t)getpid();
  *(uint64_t*)(teb + 0x48) = (uint64_t)(uint32_t)gettid();            // must match GetCurrentThreadId
  *(uint64_t*)(teb + 0x60) = (uint64_t)(uintptr_t)g_peb;
  auto T = g_sys->TM.CreateThread();
  auto* F = T->Thread->CurrentFrame;
  F->Pointers.SynchronousExceptionHandler = reinterpret_cast<uintptr_t>(&SyncHandler);
  uint64_t sp = (uint64_t)(uintptr_t)(stack + kStack) - 0x108;        // sp%16==8 at function entry, room for stack arguments
  *(uint64_t*)sp = (uint64_t)(uintptr_t)g_stubs;                      // return address -> hlt
  F->State.rip = entry;
  F->State.gregs[FEXCore::X86State::REG_RSP] = sp;
  F->State.gregs[FEXCore::X86State::REG_RCX] = a;                     // Windows argument registers
  F->State.gregs[FEXCore::X86State::REG_RDX] = b;
  F->State.gregs[FEXCore::X86State::REG_R8] = c;
  F->State.gs_cached = (uint64_t)(uintptr_t)teb;                      // gs:[..] is the thread info block
  g_sys->TM.TrackThread(T);
  g_sig->RegisterTLSState(T);
  if (!setjmp(g_jump)) g_ctx->ExecuteThread(T->Thread);
  uint64_t rax = T->Thread->CurrentFrame->State.gregs[FEXCore::X86State::REG_RAX];
  g_sig->UninstallTLSState(T);
  g_sys->TM.DestroyThread(T, true);
  return rax;
}
static uint64_t RunGuestSync(uint64_t entry, uint64_t a, uint64_t b, uint64_t c) {
  uint64_t rax = 0;
  std::thread t([&] { rax = RunGuestBody(entry, a, b, c); });
  t.join();
  return rax;
}
static void SpawnThread(uint64_t entry, uint64_t param, void* token) {
  std::thread([=] { uint64_t rax = RunGuestBody(entry, param, 0, 0); wl_thread_done(token, (uint32_t)rax); }).detach();
}
static WL_API uint64_t HostRtLookup(uint64_t pc, uint64_t* base, uint64_t) {
  uint64_t r = pe_find_function(pc, base);
  static bool trace = getenv("HYBRID_EXC_TRACE") != nullptr;
  if (trace) fprintf(stderr, "exc: frame %s %s\n", pe_describe_address(pc).c_str(), r ? "" : "(no unwind info)");
  return r;
}
static WL_API void HostRtUnhandled(uint64_t code, uint64_t rip) {
  fprintf(stderr, "program raised unhandled exception 0x%08llX at %s\n", (unsigned long long)code, pe_describe_address(rip).c_str());
  fflush(nullptr); _exit(5);
}
extern "C" uint64_t vkbridge_load(const char*);
extern "C" void* vkbridge_getproc(uint64_t, const char*);

#ifdef HYBRID_LIB
extern "C" __attribute__((visibility("default"))) int hybrid_main(int argc, char** argv, char** const envp) {   // in-process (Android app)
#else
int main(int argc, char** argv, char** const envp) {
#endif
  STEP("start");
  LogMan::Throw::InstallHandler(AssertHandler);
  LogMan::Msg::InstallHandler(MsgHandler);
  if (argc < 2) { fprintf(stderr, "usage: %s program.exe\n", argv[0]); return 100; }

  // FEX write-protects pages it has run code from; our own thread then crashes when it adds call stubs there. Programs here do not rewrite their own code after start.
  setenv("FEX_SMCCHECKS", "none", 0);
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

  // Stub area, process block (PEB), layer helpers.
  g_stubs = GuestMap(0, 0x10000, true);
  g_peb = GuestMap(0, 0x1000, true);
  if (!g_stubs || !g_peb) { fprintf(stderr, "cannot map stubs/peb\n"); return 100; }
  memset(g_peb, 0, 0x1000);
  g_stubs[0] = 0xF4;  // hlt: where guest threads return to
  g_avx = HostFeatures.SupportsSVE256();   // the wide (avx) register layout is only used when SVE256 emulates AVX
  g_calls.reserve(4000); g_kinds.reserve(4000); g_sigs.reserve(4000); g_names.reserve(4000);   // never reallocate while other guest threads read it
  wl_set_stub_maker(MakeStub);
  wl_set_thread_spawner(SpawnThread);

  // Load the program (and, through its imports, any game dlls next to it).
    static PeHost host{PeMap, MakeStub, RunGuestSync, MakeCode, "", vkbridge_load, vkbridge_getproc};
  std::string exe = argv[1];
  size_t slash = exe.find_last_of('/');
  host.dll_dir = slash == std::string::npos ? "." : exe.substr(0, slash);
  pe_install(&host);
  std::string err;
  { std::string d = (getenv("HYBRID_RT_DIR") ? std::string(getenv("HYBRID_RT_DIR")) : host.dll_dir) + "/hybridrt.dll"; pe_rt_setup(d.c_str(), (void*)&HostRtLookup, (void*)&HostRtUnhandled); }
  auto img = pe_load(exe, err);
  if (!img) { fprintf(stderr, "runner: %s\n", err.c_str()); return 101; }
  *(uint64_t*)(g_peb + 0x10) = (uint64_t)(uintptr_t)img->base;
  wl_set_image_base((uint64_t)(uintptr_t)img->base);
  STEP("exe loaded");

  STEP("running guest code");
  uint64_t rax = RunGuestSync(img->entry, 0, 0, 0);
  fprintf(stderr, "runner: faulted=%s, unknown host calls=%llu, program returned %d\n", g_fault ? "YES" : "no", (unsigned long long)g_unknown, (int)rax);
  fflush(nullptr);
#ifdef HYBRID_LIB
  return g_fault ? 102 : (int)(rax & 0xff);   // the app keeps running
#else
  _exit(g_fault ? 102 : (int)(rax & 0xff));   // skip slow shutdown
#endif
}
