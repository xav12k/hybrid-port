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
    JNIEnv* env, jclass, jstring jwork, jstring jexe, jstring jlog, jstring jlibdir, jobject surface) {
  const char* work = env->GetStringUTFChars(jwork, nullptr);
  const char* exe = env->GetStringUTFChars(jexe, nullptr);
  const char* log = env->GetStringUTFChars(jlog, nullptr);
  const char* libdir = env->GetStringUTFChars(jlibdir, nullptr);
  std::string w = work, e = exe, l = log, d = libdir;
  env->ReleaseStringUTFChars(jwork, work); env->ReleaseStringUTFChars(jexe, exe); env->ReleaseStringUTFChars(jlog, log); env->ReleaseStringUTFChars(jlibdir, libdir);

  if (surface) hybrid_set_window(ANativeWindow_fromSurface(env, surface));   // kept for the whole run
  int fd = open(l.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);   // everything the program and the runner print goes to this file; the app shows it
  if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
  if (chdir(w.c_str()) != 0) { fprintf(stderr, "cannot enter %s\n", w.c_str()); return 120; }
  setenv("HOME", w.c_str(), 1);
  setenv("HYBRID_HOOK_DIR", d.c_str(), 1);
  setvbuf(stderr, nullptr, _IONBF, 0);
  install_crash_handlers();
  std::vector<char*> argv = {strdup("hybrid"), strdup(e.c_str()), nullptr};
  int rc = hybrid_main(2, argv.data(), environ);
  fprintf(stderr, "== program finished, code %d ==\n", rc);
  fflush(nullptr);
  return rc;
}
