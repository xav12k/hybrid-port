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
size_t wl_missing_count(void);
const char* wl_missing_at(size_t i);

#ifdef __cplusplus
}
#endif
