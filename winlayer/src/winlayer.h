// Our own tiny Windows layer. Written from scratch, no Windows code copied.
// Each function is added only when a log shows the program needs it.
#pragma once
#include <cstdint>
#include <cstddef>

#ifdef __cplusplus
extern "C" {
#endif

// Table the loader uses to patch a program's imports: "KERNEL32.dll!GetTickCount64" -> address.
void* wl_resolve(const char* dll, const char* name);

// Logs every import the program asked for that we do not have yet.
// The app exports this list, so the next stage knows what to write.
void wl_set_image_base(uint64_t base);   // so GetModuleHandle(NULL) works
// The program that runs us gives the layer two helpers:
//  - a "stub maker": turns a layer function into an address the program can call (identity when running natively)
//  - a "thread spawner": starts a program thread at entry(param); it must call wl_thread_done(token, exit code) when it ends
typedef void* (*wl_stub_maker_t)(void* fn);
typedef void (*wl_thread_spawner_t)(uint64_t entry, uint64_t param, void* token);
void wl_set_stub_maker(wl_stub_maker_t f);
void wl_set_thread_spawner(wl_thread_spawner_t f);
void wl_thread_done(void* token, uint32_t exit_code);
// Game dlls (from the game folder): the loader gives the layer a way to load them and look up their functions.
typedef uint64_t (*wl_dll_load_t)(const char* name);               // returns a module handle, 0 on failure
typedef void* (*wl_dll_getproc_t)(uint64_t module, const char* name);
void wl_set_dll_hooks(wl_dll_load_t load, wl_dll_getproc_t getproc);
// Small pieces of program-side machine code (for functions that must run inside the program, like _initterm).
const char* wl_name_of(void* fn);
const uint8_t* wl_resolve_code(const char* dll, const char* name, size_t* len);
uint64_t wl_resolve_module_handle(const char* name);   // 0x7000 for system dlls, image base for NULL, 0 if unknown
void wl_set_last_error(uint32_t e);
int wl_fp_kind(void* fn);   // 0 = integer result, 1 = returns float in xmm0, 2 = returns double in xmm0
size_t wl_missing_count(void);
const char* wl_missing_at(size_t i);

#ifdef __cplusplus
}
#endif
