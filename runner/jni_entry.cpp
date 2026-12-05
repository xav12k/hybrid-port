// JNI entry for the Android app: runs a Windows program through the runner inside the app's own process.
#include <jni.h>
#include <android/native_window_jni.h>
#include <android/log.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <signal.h>
#include <dlfcn.h>
#include <ucontext.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>

// SIGSEGV/SIGBUS: FEX installs its own handler for guest faults. We wrap whatever handler is current (checked often), write a line when the fault
// is inside a real library (a crash in the driver, DXVK host side ...), then pass it on.
static struct sigaction g_prev_segv, g_prev_bus;
static void fault_wrap(int sig, siginfo_t* si, void* uc) {
  uintptr_t pc = 0;
#if defined(__aarch64__)
  pc = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.pc;
#endif
  Dl_info di{};
  if (dladdr((void*)pc, &di) && di.dli_fname) {
    char b[400];
    int n = snprintf(b, sizeof b, "\n!! FAULT: signal %d fault-addr %p pc %p (%s +0x%lx)\n", sig, si->si_addr, (void*)pc, di.dli_fname, (unsigned long)(pc - (uintptr_t)di.dli_fbase));
    write(2, b, n);
  }
  struct sigaction& pv = sig == SIGSEGV ? g_prev_segv : g_prev_bus;
  if ((pv.sa_flags & SA_SIGINFO) && pv.sa_sigaction) pv.sa_sigaction(sig, si, uc);
  else if (pv.sa_handler != SIG_DFL && pv.sa_handler != SIG_IGN) pv.sa_handler(sig);
  else { signal(sig, SIG_DFL); }   // nobody else wants it: let it crash normally
}
static void wrap_fault_handlers() {
  for (int sig : {SIGSEGV, SIGBUS}) {
    struct sigaction cur{};
    sigaction(sig, nullptr, &cur);
    if ((cur.sa_flags & SA_SIGINFO) && cur.sa_sigaction == fault_wrap) continue;
    struct sigaction& pv = sig == SIGSEGV ? g_prev_segv : g_prev_bus;
    pv = cur;
    struct sigaction sa{}; sa.sa_sigaction = fault_wrap; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, nullptr);
  }
}

// Watchdog: every 3 s writes one line per thread (name, state, current syscall) so a hang or a silent death can be told apart.
static void* watchdog(void*) {
  for (int tick = 1;; tick++) {
    for (int i = 0; i < 15; i++) { wrap_fault_handlers(); usleep(200000); }
    fprintf(stderr, "[watch %ds]", tick * 3);
    if (DIR* d = opendir("/proc/self/task")) {
      while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        char path[96], buf[256]; 
        snprintf(path, sizeof path, "/proc/self/task/%s/stat", e->d_name);
        char comm[64] = "?"; char st = '?';
        if (FILE* f = fopen(path, "r")) { if (fgets(buf, sizeof buf, f)) { char* a = strchr(buf, '('); char* b = strrchr(buf, ')'); if (a && b) { *b = 0; snprintf(comm, sizeof comm, "%s", a + 1); st = b[2]; } } fclose(f); }
        char sc[64] = ""; snprintf(path, sizeof path, "/proc/self/task/%s/syscall", e->d_name);
        if (FILE* f = fopen(path, "r")) { if (fgets(sc, sizeof sc, f)) { char* sp = strchr(sc, ' '); if (sp) *sp = 0; } fclose(f); }
        fprintf(stderr, " %s:%s:%c:%s", e->d_name, comm, st, sc);
      }
      closedir(d);
    }
    fprintf(stderr, "\n");
  }
  return nullptr;
}

// Crash reporter: writes what happened to the log (stderr is the log file) so a crash is not silent.
static void crash_handler(int sig, siginfo_t* si, void* uc) {
  char b[400];
  uintptr_t pc = 0;
#if defined(__aarch64__)
  pc = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.pc;
#endif
  Dl_info di{};
  const char* mod = "?"; uintptr_t off = 0;
  if (dladdr((void*)pc, &di) && di.dli_fname) { mod = di.dli_fname; off = pc - (uintptr_t)di.dli_fbase; }
  int n = snprintf(b, sizeof b, "\n!! CRASH: signal %d code %d fault-addr %p pc %p (%s +0x%lx)\n", sig, si->si_code, si->si_addr, (void*)pc, mod, (unsigned long)off);
  write(2, b, n);
  _exit(128 + sig);
}
static void install_crash_handlers() {
  struct sigaction sa{}; sa.sa_sigaction = crash_handler; sa.sa_flags = SA_SIGINFO;
  for (int s : {SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) sigaction(s, &sa, nullptr);
}

extern "C" int hybrid_main(int argc, char** argv, char** const envp);
extern "C" void hybrid_set_window(void* w);
extern char** environ;

extern "C" JNIEXPORT jint JNICALL Java_com_shadowxavier_hybrid_NativeRunner_run(
    JNIEnv* env, jclass, jstring jwork, jstring jexe, jstring jlog, jstring jlibdir, jobject surface, jstring jgame) {
  const char* work = env->GetStringUTFChars(jwork, nullptr);
  const char* exe = env->GetStringUTFChars(jexe, nullptr);
  const char* log = env->GetStringUTFChars(jlog, nullptr);
  const char* libdir = env->GetStringUTFChars(jlibdir, nullptr);
  const char* game = jgame ? env->GetStringUTFChars(jgame, nullptr) : nullptr;
  std::string w = work, e = exe, l = log, d = libdir, g = game ? game : "";
  if (game) env->ReleaseStringUTFChars(jgame, game);
  env->ReleaseStringUTFChars(jwork, work); env->ReleaseStringUTFChars(jexe, exe); env->ReleaseStringUTFChars(jlog, log); env->ReleaseStringUTFChars(jlibdir, libdir);

  if (surface) hybrid_set_window(ANativeWindow_fromSurface(env, surface));   // kept for the whole run
  int fd = open(l.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);   // everything the program and the runner print goes to this file; the app shows it
  if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
  setenv("HYBRID_RT_DIR", w.c_str(), 1);
  if (!g.empty()) e = g + "/" + e;     // the game runs from its own folder; our files stay in the work folder
  if (chdir(g.empty() ? w.c_str() : g.c_str()) != 0) { fprintf(stderr, "cannot enter %s\n", w.c_str()); return 120; }
  setenv("HOME", w.c_str(), 1);
  setenv("HYBRID_HOOK_DIR", d.c_str(), 1);
  setvbuf(stderr, nullptr, _IONBF, 0);
  install_crash_handlers();
  wrap_fault_handlers();
  { pthread_t t; pthread_create(&t, nullptr, watchdog, nullptr); pthread_detach(t); }
  std::vector<char*> argv = {strdup("hybrid"), strdup(e.c_str()), nullptr};
  int rc = hybrid_main(2, argv.data(), environ);
  fprintf(stderr, "== program finished, code %d ==\n", rc);
  fflush(nullptr);
  return rc;
}
