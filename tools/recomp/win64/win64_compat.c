/* Implementation of the Windows x64 compat layer (compat/fo2_net.h): BSD sockets on Winsock, getifaddrs on
 * GetAdaptersAddresses. Linked into the Windows build only. */
#define FO2_NET_IMPL
#include <fo2_net.h>
#include <iphlpapi.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>

/* ---- files ---------------------------------------------------------------------------------------- */

/* POSIX has no text mode: every open() and fopen() without an explicit mode is binary, or the CRT would turn
 * CR LF into LF in the game's archives. */
__attribute__((constructor)) static void binary_files(void) { _set_fmode(_O_BINARY); }

/* ---- the log without a console window ------------------------------------------------------------- */

/* The exe is a GUI program (build-win64.sh: -mwindows), so a double click opens no console. Its log (stdout, stderr)
 * still goes to a redirect (run-win.ps1, a pipe); started from a terminal without one, it is written to that
 * terminal's console. */
__attribute__((constructor)) static void attach_parent_console(void) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;   /* redirected */
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;                                       /* double click */
    if (freopen("CONOUT$", "w", stdout)) setvbuf(stdout, NULL, _IONBF, 0);
    if (freopen("CONOUT$", "w", stderr)) setvbuf(stderr, NULL, _IONBF, 0);
}

/* ---- the guest window ---------------------------------------------------------------------------- */

/* The lifted code adds NFS_FIXED_GUEST_BASE to every guest address, so GuestMemory must get exactly
 * 0x1000000000..0x1100000000. The exe has no ASLR (build-win64.sh), so Windows hands out address space
 * bottom-up from low addresses, and a big early reservation can land on that window: AMD's Vulkan driver
 * reserves 256 GB when DXVK creates its instance, at 0x7FFF0000..0x407FFF0000, before main() reaches
 * GuestMemory. So the window is reserved here, before main() and before any driver loads; mmap takes it over
 * and munmap gives it back (decommitted, still reserved), so the self-test's GuestMemory and the real one
 * get the same window with no gap in between. */
#define FO2_GUEST_WINDOW_BASE ((void*)(uintptr_t)0x1000000000ULL)
#define FO2_GUEST_WINDOW_SIZE ((size_t)0x100000000ULL)
static void* g_guest_window;          /* the early reservation; NULL if it could not be made */
static volatile LONG g_guest_window_taken;

__attribute__((constructor(101))) static void reserve_guest_window(void) {
    g_guest_window = VirtualAlloc(FO2_GUEST_WINDOW_BASE, FO2_GUEST_WINDOW_SIZE, MEM_RESERVE, PAGE_NOACCESS);
}

void* fo2GuestWindowTake(void* addr, size_t len) {
    if (!g_guest_window || addr != g_guest_window || len != FO2_GUEST_WINDOW_SIZE) return NULL;
    return InterlockedCompareExchange(&g_guest_window_taken, 1, 0) == 0 ? g_guest_window : NULL;
}

int fo2GuestWindowGiveBack(void* addr) {
    if (!g_guest_window || addr != g_guest_window || !g_guest_window_taken) return 0;
    VirtualFree(addr, FO2_GUEST_WINDOW_SIZE, MEM_DECOMMIT);   /* uncommitted pages in the range are fine */
    InterlockedExchange(&g_guest_window_taken, 0);
    return 1;
}

/* ---- descriptor table ---------------------------------------------------------------------------- */

#define FO2_SOCKET_FD_MAX 4096
static SOCKET g_sockets[FO2_SOCKET_FD_MAX];
static SRWLOCK g_lock = SRWLOCK_INIT;
static INIT_ONCE g_wsa_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK wsa_start(PINIT_ONCE once, PVOID param, PVOID* context) {
    (void)once; (void)param; (void)context;
    WSADATA data;
    for (int i = 0; i < FO2_SOCKET_FD_MAX; ++i) g_sockets[i] = INVALID_SOCKET;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}
static void wsa_init(void) { InitOnceExecuteOnce(&g_wsa_once, wsa_start, NULL, NULL); }

static int is_socket_fd(int fd) { return fd >= FO2_SOCKET_FD_BASE && fd < FO2_SOCKET_FD_BASE + FO2_SOCKET_FD_MAX; }

static SOCKET real_socket(int fd) {
    if (!is_socket_fd(fd)) return INVALID_SOCKET;
    AcquireSRWLockShared(&g_lock);
    SOCKET s = g_sockets[fd - FO2_SOCKET_FD_BASE];
    ReleaseSRWLockShared(&g_lock);
    return s;
}

static int add_socket(SOCKET s) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < FO2_SOCKET_FD_MAX; ++i)
        if (g_sockets[i] == INVALID_SOCKET) { g_sockets[i] = s; ReleaseSRWLockExclusive(&g_lock); return FO2_SOCKET_FD_BASE + i; }
    ReleaseSRWLockExclusive(&g_lock);
    closesocket(s);
    errno = EMFILE;
    return -1;
}

/* ---- errors ---------------------------------------------------------------------------------------- */

static int errno_from_wsa(int e) {
    switch (e) {
    case 0: return 0;
    case WSAEINTR: return EINTR;
    case WSAEBADF: return EBADF;
    case WSAEACCES: return EACCES;
    case WSAEFAULT: return EFAULT;
    case WSAEINVAL: return EINVAL;
    case WSAEMFILE: return EMFILE;
    case WSAEWOULDBLOCK: return EWOULDBLOCK;
    case WSAEINPROGRESS: return EINPROGRESS;
    case WSAEALREADY: return EALREADY;
    case WSAENOTSOCK: return ENOTSOCK;
    case WSAEDESTADDRREQ: return EDESTADDRREQ;
    case WSAEMSGSIZE: return EMSGSIZE;
    case WSAEPROTOTYPE: return EPROTOTYPE;
    case WSAENOPROTOOPT: return ENOPROTOOPT;
    case WSAEPROTONOSUPPORT: return EPROTONOSUPPORT;
    case WSAEOPNOTSUPP: return EOPNOTSUPP;
    case WSAEAFNOSUPPORT: return EAFNOSUPPORT;
    case WSAEADDRINUSE: return EADDRINUSE;
    case WSAEADDRNOTAVAIL: return EADDRNOTAVAIL;
    case WSAENETDOWN: return ENETDOWN;
    case WSAENETUNREACH: return ENETUNREACH;
    case WSAENETRESET: return ENETRESET;
    case WSAECONNABORTED: return ECONNABORTED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAENOBUFS: return ENOBUFS;
    case WSAEISCONN: return EISCONN;
    case WSAENOTCONN: return ENOTCONN;
    case WSAETIMEDOUT: return ETIMEDOUT;
    case WSAECONNREFUSED: return ECONNREFUSED;
    case WSAEHOSTUNREACH: return EHOSTUNREACH;
    default: return EIO;
    }
}
static int fail_wsa(void) { errno = errno_from_wsa(WSAGetLastError()); return -1; }
static int bad_fd(void) { errno = ENOTSOCK; return -1; }

static int set_nonblocking(SOCKET s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on); }

/* ---- sockets ---------------------------------------------------------------------------------------- */

int fo2_socket(int domain, int type, int protocol) {
    wsa_init();
    const int nonblocking = type & SOCK_NONBLOCK;
    SOCKET s = socket(domain, type & ~(SOCK_NONBLOCK | SOCK_CLOEXEC), protocol);
    if (s == INVALID_SOCKET) return fail_wsa();
    if (nonblocking && set_nonblocking(s)) { int e = WSAGetLastError(); closesocket(s); errno = errno_from_wsa(e); return -1; }
    return add_socket(s);
}

int fo2_bind(int fd, const struct sockaddr* addr, socklen_t len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    return bind(s, addr, len) ? fail_wsa() : 0;
}

/* A non-blocking connect reports WSAEWOULDBLOCK where Linux reports EINPROGRESS. */
int fo2_connect(int fd, const struct sockaddr* addr, socklen_t len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    if (!connect(s, addr, len)) return 0;
    const int e = WSAGetLastError();
    errno = e == WSAEWOULDBLOCK ? EINPROGRESS : errno_from_wsa(e);
    return -1;
}

int fo2_listen(int fd, int backlog) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    return listen(s, backlog) ? fail_wsa() : 0;
}

int fo2_accept4(int fd, struct sockaddr* addr, socklen_t* len, int flags) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    SOCKET c = accept(s, addr, len);
    if (c == INVALID_SOCKET) return fail_wsa();
    if ((flags & SOCK_NONBLOCK) && set_nonblocking(c)) { int e = WSAGetLastError(); closesocket(c); errno = errno_from_wsa(e); return -1; }
    return add_socket(c);
}

static int strip_flags(int flags) { return flags & ~(MSG_NOSIGNAL | MSG_DONTWAIT | MSG_TRUNC); }

ssize_t fo2_send(int fd, const void* buf, size_t len, int flags) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    int n = send(s, (const char*)buf, (int)len, strip_flags(flags));
    return n == SOCKET_ERROR ? fail_wsa() : n;
}

ssize_t fo2_recv(int fd, void* buf, size_t len, int flags) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    int n = recv(s, (char*)buf, (int)len, strip_flags(flags));
    return n == SOCKET_ERROR ? fail_wsa() : n;
}

ssize_t fo2_sendto(int fd, const void* buf, size_t len, int flags, const struct sockaddr* to, socklen_t tolen) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    int n = sendto(s, (const char*)buf, (int)len, strip_flags(flags), to, tolen);
    return n == SOCKET_ERROR ? fail_wsa() : n;
}

/* Linux MSG_TRUNC returns the datagram's full size; Winsock fails a short buffer with WSAEMSGSIZE (the buffer
 * and the sender's address are still filled). The caller only compares the size with its buffer, so a
 * truncated datagram is reported as one byte longer than the buffer. */
ssize_t fo2_recvfrom(int fd, void* buf, size_t len, int flags, struct sockaddr* from, socklen_t* fromlen) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    int n = recvfrom(s, (char*)buf, (int)len, strip_flags(flags), from, fromlen);
    if (n != SOCKET_ERROR) return n;
    if ((flags & MSG_TRUNC) && WSAGetLastError() == WSAEMSGSIZE) return (ssize_t)len + 1;
    return fail_wsa();
}

/* SO_ERROR comes back as a WSA code: turned into errno, as the caller expects. SO_RCVTIMEO / SO_SNDTIMEO are
 * a struct timeval on Linux and a DWORD of milliseconds on Windows. */
int fo2_getsockopt(int fd, int level, int name, void* value, socklen_t* len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO) && len && *len == (socklen_t)sizeof(struct timeval)) {
        DWORD ms = 0; int l = sizeof ms;
        if (getsockopt(s, level, name, (char*)&ms, &l)) return fail_wsa();
        struct timeval* tv = (struct timeval*)value;
        tv->tv_sec = (long)(ms / 1000); tv->tv_usec = (long)(ms % 1000) * 1000;
        return 0;
    }
    if (getsockopt(s, level, name, (char*)value, len)) return fail_wsa();
    if (level == SOL_SOCKET && name == SO_ERROR && len && *len >= (socklen_t)sizeof(int)) *(int*)value = errno_from_wsa(*(int*)value);
    return 0;
}

int fo2_setsockopt(int fd, int level, int name, const void* value, socklen_t len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO) && len == (socklen_t)sizeof(struct timeval)) {
        const struct timeval* tv = (const struct timeval*)value;
        DWORD ms = (DWORD)(tv->tv_sec * 1000 + tv->tv_usec / 1000);
        return setsockopt(s, level, name, (const char*)&ms, sizeof ms) ? fail_wsa() : 0;
    }
    return setsockopt(s, level, name, (const char*)value, len) ? fail_wsa() : 0;
}

int fo2_getsockname(int fd, struct sockaddr* addr, socklen_t* len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    return getsockname(s, addr, len) ? fail_wsa() : 0;
}

int fo2_getpeername(int fd, struct sockaddr* addr, socklen_t* len) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    return getpeername(s, addr, len) ? fail_wsa() : 0;
}

int fo2_shutdown(int fd, int how) {
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    return shutdown(s, how) ? fail_wsa() : 0;
}

/* WSAPoll on the real sockets. It refuses POLLPRI / POLLRDBAND in events (WSAEINVAL), so those are dropped;
 * a descriptor that is not one of ours reports POLLNVAL, as poll does. An empty set just sleeps. */
int fo2_poll(struct fo2_bsd_pollfd* fds, nfds_t count, int timeout) {
    if (!count) { Sleep(timeout < 0 ? INFINITE : (DWORD)timeout); return 0; }
    WSAPOLLFD stack[64];
    WSAPOLLFD* set = count <= 64 ? stack : (WSAPOLLFD*)malloc(count * sizeof *set);
    if (!set) { errno = ENOMEM; return -1; }
    int invalid = 0;
    for (nfds_t i = 0; i < count; ++i) {
        const int fd = (int)fds[i].fd;
        SOCKET s = fd < 0 ? INVALID_SOCKET : real_socket(fd);
        set[i].fd = s;
        set[i].events = fds[i].events & ~(POLLPRI | POLLRDBAND);
        set[i].revents = 0;
        if (fd >= 0 && s == INVALID_SOCKET) ++invalid;
    }
    int n;
    if (invalid) n = 0;
    else {
        n = WSAPoll(set, (ULONG)count, timeout);
        if (n == SOCKET_ERROR) { int r = fail_wsa(); if (set != stack) free(set); return r; }
    }
    for (nfds_t i = 0; i < count; ++i) {
        const int fd = (int)fds[i].fd;
        fds[i].revents = (fd >= 0 && set[i].fd == INVALID_SOCKET) ? POLLNVAL : set[i].revents;
    }
    if (invalid) { n = 0; for (nfds_t i = 0; i < count; ++i) n += fds[i].revents != 0; }
    if (set != stack) free(set);
    return n;
}

/* The MAC address of the adapter whose name (AdapterName, a GUID) getifaddrs reported. */
static int adapter_mac(const char* name, unsigned char mac[6]) {
    ULONG size = 16 * 1024;
    for (int attempt = 0; attempt < 3; ++attempt) {
        IP_ADAPTER_ADDRESSES* list = (IP_ADAPTER_ADDRESSES*)malloc(size);
        if (!list) return -1;
        ULONG r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, list, &size);
        if (r == ERROR_BUFFER_OVERFLOW) { free(list); continue; }
        int found = -1;
        if (r == NO_ERROR)
            for (IP_ADAPTER_ADDRESSES* a = list; a; a = a->Next)
                if (!strcmp(a->AdapterName, name) && a->PhysicalAddressLength >= 6) { memcpy(mac, a->PhysicalAddress, 6); found = 0; break; }
        free(list);
        return found;
    }
    return -1;
}

int fo2_ioctl(int fd, unsigned long request, void* arg) {
    if (request == SIOCGIFHWADDR) {
        struct ifreq* r = (struct ifreq*)arg;
        memset(&r->ifr_hwaddr, 0, sizeof r->ifr_hwaddr);
        if (adapter_mac(r->ifr_name, (unsigned char*)r->ifr_hwaddr.sa_data)) { errno = ENODEV; return -1; }
        return 0;
    }
    SOCKET s = real_socket(fd);
    if (s == INVALID_SOCKET) return bad_fd();
    if (request == (unsigned long)FIONREAD || request == (unsigned long)FIONBIO) {
        u_long v = request == (unsigned long)FIONBIO ? (u_long)*(int*)arg : 0;
        if (ioctlsocket(s, (long)request, &v)) return fail_wsa();
        if (request == (unsigned long)FIONREAD) *(int*)arg = (int)v;
        return 0;
    }
    errno = EINVAL;
    return -1;
}

int fo2_close(int fd) {
    if (!is_socket_fd(fd)) return _close(fd);
    AcquireSRWLockExclusive(&g_lock);
    SOCKET s = g_sockets[fd - FO2_SOCKET_FD_BASE];
    g_sockets[fd - FO2_SOCKET_FD_BASE] = INVALID_SOCKET;
    ReleaseSRWLockExclusive(&g_lock);
    if (s == INVALID_SOCKET) { errno = EBADF; return -1; }
    return closesocket(s) ? fail_wsa() : 0;
}

/* ---- getifaddrs ------------------------------------------------------------------------------------- */

/* One allocation per IPv4 address: the entry, its name and its three addresses. Adapters that are not up
 * are left out, as the callers only look at IFF_UP ones. */
struct ifaddrs_block {
    struct ifaddrs entry;
    struct sockaddr_in addr, netmask, broadcast;
    char name[IFNAMSIZ];
};

int getifaddrs(struct ifaddrs** out) {
    *out = NULL;
    ULONG size = 16 * 1024;
    IP_ADAPTER_ADDRESSES* list = NULL;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && r == ERROR_BUFFER_OVERFLOW; ++attempt) {
        free(list);
        list = (IP_ADAPTER_ADDRESSES*)malloc(size);
        if (!list) { errno = ENOMEM; return -1; }
        r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, list, &size);
    }
    if (r != NO_ERROR) { free(list); errno = EIO; return -1; }
    struct ifaddrs** tail = out;
    for (IP_ADAPTER_ADDRESSES* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        const int loopback = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
        for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            struct ifaddrs_block* b = (struct ifaddrs_block*)calloc(1, sizeof *b);
            if (!b) { freeifaddrs(*out); *out = NULL; free(list); errno = ENOMEM; return -1; }
            snprintf(b->name, sizeof b->name, "%s", a->AdapterName);
            b->addr = *(const struct sockaddr_in*)u->Address.lpSockaddr;
            const ULONG bits = u->OnLinkPrefixLength > 32 ? 32 : u->OnLinkPrefixLength;
            const uint32_t mask = bits ? htonl(0xFFFFFFFFu << (32 - bits)) : 0;
            b->netmask.sin_family = AF_INET;
            b->netmask.sin_addr.s_addr = mask;
            b->broadcast.sin_family = AF_INET;
            b->broadcast.sin_addr.s_addr = b->addr.sin_addr.s_addr | ~mask;
            b->entry.ifa_name = b->name;
            b->entry.ifa_flags = IFF_UP | IFF_RUNNING | (loopback ? IFF_LOOPBACK : IFF_BROADCAST | IFF_MULTICAST);
            b->entry.ifa_addr = (struct sockaddr*)&b->addr;
            b->entry.ifa_netmask = (struct sockaddr*)&b->netmask;
            b->entry.ifa_broadaddr = loopback ? NULL : (struct sockaddr*)&b->broadcast;
            *tail = &b->entry;
            tail = &b->entry.ifa_next;
        }
    }
    free(list);
    return 0;
}

void freeifaddrs(struct ifaddrs* list) {
    while (list) {
        struct ifaddrs* next = list->ifa_next;
        free(list);   /* the entry is the first member of its block */
        list = next;
    }
}

/* ---- firewall --------------------------------------------------------------------------------------- */

/* LAN games need inbound UDP: the search on port 23757 and the race on 23756 (online play through OpenSpy
 * has its own UDP ports). Windows' own prompt at the first bind allows the program on private networks only,
 * and a network taken as public, or a click on Cancel (which leaves block rules behind, and a block rule wins
 * over an allow rule), keeps every broadcast out without a word. So the first start replaces this exe's
 * inbound rules with one that allows it UDP on every network profile: one elevated netsh run, after a UAC
 * prompt, before the window opens. fo2-firewall.txt in the game folder then holds the exe's path; the prompt
 * comes back only for an exe somewhere else, also when it was declined (the game runs either way, and the
 * rule can be added later by deleting the file). FO2_LAN=0 (no LAN) asks nothing. */
void fo2FirewallFirstStart(const char* gameDir) {
    const char* lan = getenv("FO2_LAN");
    if (lan && lan[0] == '0') return;
    wchar_t exe[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(NULL, exe, sizeof exe / sizeof *exe);
    if (!length || length >= sizeof exe / sizeof *exe) return;
    char exeUtf8[MAX_PATH * 12];
    if (!WideCharToMultiByte(CP_UTF8, 0, exe, -1, exeUtf8, sizeof exeUtf8, NULL, NULL)) return;

    char marker[MAX_PATH * 4];
    snprintf(marker, sizeof marker, "%s/fo2-firewall.txt", gameDir && *gameDir ? gameDir : ".");
    FILE* f = fopen(marker, "r");
    if (f) {
        char known[sizeof exeUtf8] = "";
        const int same = fgets(known, sizeof known, f) && !strcmp(strtok(known, "\r\n") ? known : "", exeUtf8);
        fclose(f);
        if (same) return;
    }

    /* cmd strips the outer quotes of the /c string; the program path stays quoted for netsh, so spaces and
     * '&' in it are taken literally. The rule's name and keywords are the same in every Windows language. */
    wchar_t system[MAX_PATH], cmd[MAX_PATH + 16], params[MAX_PATH * 12];
    if (!GetSystemDirectoryW(system, MAX_PATH)) return;
    swprintf(cmd, sizeof cmd / sizeof *cmd, L"%ls\\cmd.exe", system);
    swprintf(params, sizeof params / sizeof *params,
             L"/c \"netsh advfirewall firewall delete rule name=all dir=in program=\"%ls\""
             L" & netsh advfirewall firewall add rule name=\"FlatOut 2\" dir=in action=allow program=\"%ls\""
             L" protocol=UDP profile=any enable=yes"
             L" description=\"LAN games: search on UDP 23757, race on UDP 23756\"\"",
             exe, exe);
    printf("[FO2 NET] first start: asking for the firewall rule (UAC)\n");
    SHELLEXECUTEINFOW run = {0};
    run.cbSize = sizeof run;
    run.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    run.lpVerb = L"runas";
    run.lpFile = cmd;
    run.lpParameters = params;
    run.nShow = SW_HIDE;
    if (!ShellExecuteExW(&run)) {
        const DWORD e = GetLastError();
        printf("[FO2 NET] firewall rule not added: %s (%lu)\n", e == ERROR_CANCELLED ? "declined" : "could not run netsh", (unsigned long)e);
    } else if (run.hProcess) {
        DWORD code = 1;
        if (WaitForSingleObject(run.hProcess, 30000) == WAIT_OBJECT_0) GetExitCodeProcess(run.hProcess, &code);
        CloseHandle(run.hProcess);
        printf("[FO2 NET] firewall rule %s (netsh exit %lu)\n", code ? "may be missing" : "added", (unsigned long)code);
    }
    f = fopen(marker, "w");
    if (f) { fprintf(f, "%s\n", exeUtf8); fclose(f); }
}
