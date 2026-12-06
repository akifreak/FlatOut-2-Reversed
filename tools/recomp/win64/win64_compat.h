/* Force-included into every host unit of the Windows x64 build (tools/recomp/build-win64.sh).
 * Small POSIX pieces MinGW-w64 lacks; the bigger ones are headers in compat/ (sys/mman.h, dlfcn.h, ...). */
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#define _POSIX_THREAD_SAFE_FUNCTIONS 200112L   /* gmtime_r, localtime_r */
#define _FILE_OFFSET_BITS 64                   /* 64-bit st_size and lseek: data.bfs is 2.47 GB */

#ifdef __cplusplus
#include <cstdlib>   /* std::getenv: the Linux headers pull it in transitively */
#include <cstdint>
#endif
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <direct.h>
#include <io.h>
#include <unistd.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* mkdir(path, mode): MinGW's takes the path only */
static inline int fo2_mkdir(const char* path, int mode) { (void)mode; return _mkdir(path); }
#define mkdir(path, ...) fo2_mkdir((path), 0)

/* syscall(SYS_gettid): the only syscall the runtime makes on its main paths */
#define SYS_gettid 186
static inline long fo2_syscall(long number, ...) { return number == SYS_gettid ? (long)GetCurrentThreadId() : -1; }
#define syscall fo2_syscall

/* pread / pwrite at a 64-bit offset (data.bfs is over 2 GB); the file position is not used by the runtime */
static inline ssize_t fo2_pio(int fd, void* buf, size_t count, int64_t offset, int write) {
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) { errno = EBADF; return -1; }
    OVERLAPPED ov = {0};
    ov.Offset = (DWORD)offset;
    ov.OffsetHigh = (DWORD)((uint64_t)offset >> 32);
    DWORD done = 0;
    BOOL ok = write ? WriteFile(h, buf, (DWORD)count, &done, &ov) : ReadFile(h, buf, (DWORD)count, &done, &ov);
    if (!ok) {
        if (!write && GetLastError() == ERROR_HANDLE_EOF) return 0;
        errno = EIO;
        return -1;
    }
    return (ssize_t)done;
}
static inline ssize_t pread(int fd, void* buf, size_t count, int64_t offset) { return fo2_pio(fd, buf, count, offset, 0); }
static inline ssize_t pwrite(int fd, const void* buf, size_t count, int64_t offset) { return fo2_pio(fd, (void*)buf, count, offset, 1); }

static inline int fsync(int fd) { return _commit(fd); }
static inline void sync(void) { _flushall(); }
#define timegm _mkgmtime

/* sysconf: the page size (guest commit granularity) and the clock tick (a /proc reader the Windows build
 * leaves out). The allocation granularity is not what Linux calls the page size: dwPageSize is. */
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_CLK_TCK 2
#define _SC_NPROCESSORS_ONLN 84
static inline long sysconf(int name) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if (name == _SC_PAGESIZE) return (long)si.dwPageSize;
    if (name == _SC_NPROCESSORS_ONLN) return (long)si.dwNumberOfProcessors;
    if (name == _SC_CLK_TCK) return 100;
    return -1;
}

/* At the first start (no fo2-firewall.txt in the game folder naming this exe): an inbound firewall rule for
 * the LAN game, after one UAC prompt. In win64_compat.c. */
void fo2FirewallFirstStart(const char* gameDir);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
/* std::filesystem::path::c_str() is wchar_t on Windows: the runtime passes it straight to the POSIX calls.
 * These overloads take it to the CRT's wide functions, which also keeps non-ASCII paths intact. */
inline int open(const wchar_t* path, int flags, int mode = 0) { return _wopen(path, flags, mode); }
inline int stat(const wchar_t* path, struct stat* status) { return wstat(path, status); }
inline int fo2_mkdir(const wchar_t* path, int mode) { (void)mode; return _wmkdir(path); }
inline int unlink(const wchar_t* path) { return _wunlink(path); }
inline int rmdir(const wchar_t* path) { return _wrmdir(path); }
inline int rename(const wchar_t* from, const wchar_t* to) { return _wrename(from, to); }
#endif
