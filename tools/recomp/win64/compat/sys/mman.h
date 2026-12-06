/* sys/mman.h for MinGW-w64: anonymous mappings on VirtualAlloc, as the runtime uses them.
 *
 * The runtime reserves its 4 GiB guest window with PROT_NONE + MAP_NORESERVE (address space only), commits
 * pages with mprotect(PROT_READ|PROT_WRITE), and releases the whole window with munmap. File mappings
 * (fd != -1) are not supported. */
#pragma once
#include <stddef.h>
#include <sys/types.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4

#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON      MAP_ANONYMOUS
#define MAP_NORESERVE 0x4000
#define MAP_FAILED    ((void*)-1)

#define MADV_NORMAL   0
#define MADV_DONTNEED 4
#define MADV_HUGEPAGE 14

#ifdef __cplusplus
extern "C" {
#endif

static inline DWORD fo2_win_protect(int prot) {
    if (prot & PROT_EXEC) return (prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
    if (prot & PROT_WRITE) return PAGE_READWRITE;
    if (prot & PROT_READ) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

/* PROT_NONE reserves address space only; anything else reserves and commits. addr is a hint, as on Linux
 * without MAP_FIXED: the caller checks the result. */
static inline void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t off) {
    (void)off;
    if (fd != -1 || !(flags & MAP_ANONYMOUS)) { SetLastError(ERROR_NOT_SUPPORTED); return MAP_FAILED; }
    DWORD type = prot == PROT_NONE ? MEM_RESERVE : (MEM_RESERVE | MEM_COMMIT);
    void* p = VirtualAlloc(addr, len, type, fo2_win_protect(prot));
    if (!p && addr && !(flags & MAP_FIXED)) p = VirtualAlloc(NULL, len, type, fo2_win_protect(prot));
    return p ? p : MAP_FAILED;
}

/* Only whole reservations, as the runtime releases them. */
static inline int munmap(void* addr, size_t len) {
    (void)len;
    return VirtualFree(addr, 0, MEM_RELEASE) ? 0 : -1;
}

/* Linux mprotect works on reserved-only pages too, and PROT_NONE keeps the contents. So: commit first
 * (a no-op on committed pages, contents kept), then set the protection. */
static inline int mprotect(void* addr, size_t len, int prot) {
    if (!len) return 0;
    if (prot == PROT_NONE) {
        DWORD old;
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.State != MEM_COMMIT) return 0;   /* reserved stays inaccessible */
        return VirtualProtect(addr, len, PAGE_NOACCESS, &old) ? 0 : -1;
    }
    if (!VirtualAlloc(addr, len, MEM_COMMIT, PAGE_READWRITE)) return -1;
    DWORD old;
    return VirtualProtect(addr, len, fo2_win_protect(prot), &old) ? 0 : -1;
}

static inline int madvise(void* addr, size_t len, int advice) { (void)addr; (void)len; (void)advice; return 0; }

#ifdef __cplusplus
}
#endif
