/* dlfcn.h for MinGW-w64 on LoadLibrary / GetProcAddress.
 *
 * The runtime dlopens FFmpeg by its Linux sonames ("libavcodec.so.63"); those are mapped to the Windows DLL
 * names of the same major ("avcodec-63.dll"). RTLD_NOLOAD looks only at modules already loaded. */
#pragma once
#include <string.h>
#include <stdio.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define RTLD_LAZY   0x001
#define RTLD_NOW    0x002
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL  0
#define RTLD_NOLOAD 0x004
#define RTLD_DEFAULT ((void*)0)

#ifdef __cplusplus
extern "C" {
#endif

/* "libNAME.so.N" -> "NAME-N.dll"; "libNAME.so" -> "NAME.dll"; anything else unchanged. */
static inline void fo2_dl_name(const char* in, char* out, size_t size) {
    const char* so = strstr(in, ".so");
    if (strncmp(in, "lib", 3) != 0 || !so) { snprintf(out, size, "%s", in); return; }
    const char* major = so[3] == '.' ? so + 4 : NULL;
    if (major) snprintf(out, size, "%.*s-%s.dll", (int)(so - in - 3), in + 3, major);
    else snprintf(out, size, "%.*s.dll", (int)(so - in - 3), in + 3);
}

static inline void* dlopen(const char* file, int mode) {
    char name[MAX_PATH];
    if (!file) return GetModuleHandleA(NULL);
    fo2_dl_name(file, name, sizeof name);
    return (mode & RTLD_NOLOAD) ? (void*)GetModuleHandleA(name) : (void*)LoadLibraryA(name);
}

static inline void* dlsym(void* handle, const char* symbol) {
    if (!handle) handle = GetModuleHandleA(NULL);
    return (void*)GetProcAddress((HMODULE)handle, symbol);
}

static inline int dlclose(void* handle) { return FreeLibrary((HMODULE)handle) ? 0 : -1; }

static inline char* dlerror(void) {
    static char msg[64];
    DWORD e = GetLastError();
    if (!e) return NULL;
    snprintf(msg, sizeof msg, "Windows error %lu", (unsigned long)e);
    SetLastError(0);
    return msg;
}

#ifdef __cplusplus
}
#endif
