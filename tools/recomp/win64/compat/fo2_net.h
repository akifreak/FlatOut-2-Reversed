/* BSD sockets on Winsock, for the runtime's guest Winsock layer (guest_network.inc, fo2_imports.inc), which
 * upstream wrote against Linux sockets. Included by every socket header in compat/ (sys/socket.h, poll.h,
 * netinet/in.h, ifaddrs.h, ...). Implementation: tools/recomp/win64/win64_compat.c.
 *
 * - Sockets are handed out as int descriptors of their own, from FO2_SOCKET_FD_BASE up, mapped to the real
 *   SOCKET. close() can then tell a socket from a CRT file descriptor, and poll() can translate.
 * - Every wrapper sets errno from WSAGetLastError(), as the callers read errno.
 * - The wrappers replace the BSD names through function-like macros. The C++ headers whose declarations
 *   share those names (std::bind, filebuf::close, ...) are included first, so the macros never reach them. */
#pragma once

#ifdef __cplusplus
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#endif

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <errno.h>
#include <stdint.h>
/* errno values Linux has and the UCRT lacks; picked clear of the UCRT's POSIX range (100-140) */
#ifndef ESHUTDOWN
#define ESHUTDOWN 200
#endif
#ifndef EHOSTDOWN
#define EHOSTDOWN 201
#endif
#include <sys/types.h>

#define FO2_SOCKET_FD_BASE 0x40000000

/* socket() type flags (Linux values); stripped by the wrapper, which makes the socket non-blocking itself */
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC  0x80000
/* send/recv flags Winsock lacks: stripped (the runtime's host sockets are always non-blocking), or handled */
#define MSG_NOSIGNAL  0
#define MSG_DONTWAIT  0x40
#define MSG_TRUNC     0x20000   /* recvfrom: report a truncated datagram as longer than the buffer */
#define SHUT_RD   SD_RECEIVE
#define SHUT_WR   SD_SEND
#define SHUT_RDWR SD_BOTH
typedef unsigned long nfds_t;
/* Winsock's struct pollfd has a 64-bit SOCKET fd, which the runtime fills from an int in braced
 * initialisers (a narrowing error). Outside the implementation, pollfd names a BSD layout instead. */
struct fo2_bsd_pollfd { int fd; short events; short revents; };

/* net/if.h: Winsock's ws2ipdef.h already has IFF_UP/BROADCAST/LOOPBACK/MULTICAST (other bit values than
 * Linux, used consistently here); the Linux-only names are added. */
#ifndef IFF_UP
#define IFF_UP        0x1
#define IFF_BROADCAST 0x2
#define IFF_LOOPBACK  0x4
#define IFF_MULTICAST 0x10
#endif
#ifndef IFF_POINTTOPOINT
#define IFF_POINTTOPOINT 0x8
#endif
#define IFF_POINTOPOINT IFF_POINTTOPOINT
#define IFF_RUNNING   0x40
#define IFNAMSIZ      64          /* Windows adapter names are GUIDs, 38 characters */
#define SIOCGIFHWADDR 0x8927
struct ifreq {
    char ifr_name[IFNAMSIZ];
    union { struct sockaddr ifr_hwaddr; struct sockaddr ifr_addr; int ifr_flags; } ifr_ifru;
};
#define ifr_hwaddr ifr_ifru.ifr_hwaddr

/* ifaddrs.h */
struct ifaddrs {
    struct ifaddrs* ifa_next;
    char* ifa_name;
    unsigned int ifa_flags;
    struct sockaddr* ifa_addr;
    struct sockaddr* ifa_netmask;
    struct sockaddr* ifa_broadaddr;
    void* ifa_data;
};
#define ifa_dstaddr ifa_broadaddr

#ifdef __cplusplus
extern "C" {
#endif
int fo2_socket(int domain, int type, int protocol);
int fo2_bind(int fd, const struct sockaddr* addr, socklen_t len);
int fo2_connect(int fd, const struct sockaddr* addr, socklen_t len);
int fo2_listen(int fd, int backlog);
int fo2_accept4(int fd, struct sockaddr* addr, socklen_t* len, int flags);
ssize_t fo2_send(int fd, const void* buf, size_t len, int flags);
ssize_t fo2_recv(int fd, void* buf, size_t len, int flags);
ssize_t fo2_sendto(int fd, const void* buf, size_t len, int flags, const struct sockaddr* to, socklen_t tolen);
ssize_t fo2_recvfrom(int fd, void* buf, size_t len, int flags, struct sockaddr* from, socklen_t* fromlen);
int fo2_getsockopt(int fd, int level, int name, void* value, socklen_t* len);
int fo2_setsockopt(int fd, int level, int name, const void* value, socklen_t len);
int fo2_getsockname(int fd, struct sockaddr* addr, socklen_t* len);
int fo2_getpeername(int fd, struct sockaddr* addr, socklen_t* len);
int fo2_shutdown(int fd, int how);
int fo2_poll(struct fo2_bsd_pollfd* fds, nfds_t count, int timeout);
int fo2_ioctl(int fd, unsigned long request, void* arg);
int fo2_close(int fd);
int getifaddrs(struct ifaddrs** list);
void freeifaddrs(struct ifaddrs* list);
#ifdef __cplusplus
}
#endif

#ifndef FO2_NET_IMPL
#define pollfd fo2_bsd_pollfd
#define socket(...)      fo2_socket(__VA_ARGS__)
#define bind(...)        fo2_bind(__VA_ARGS__)
#define connect(...)     fo2_connect(__VA_ARGS__)
#define listen(...)      fo2_listen(__VA_ARGS__)
#define accept4(...)     fo2_accept4(__VA_ARGS__)
#define send(...)        fo2_send(__VA_ARGS__)
#define recv(...)        fo2_recv(__VA_ARGS__)
#define sendto(...)      fo2_sendto(__VA_ARGS__)
#define recvfrom(...)    fo2_recvfrom(__VA_ARGS__)
#define getsockopt(fd, level, name, value, len) fo2_getsockopt((fd), (level), (name), (void*)(value), (len))
#define setsockopt(fd, level, name, value, len) fo2_setsockopt((fd), (level), (name), (const void*)(value), (len))
#define getsockname(...) fo2_getsockname(__VA_ARGS__)
#define getpeername(...) fo2_getpeername(__VA_ARGS__)
#define shutdown(...)    fo2_shutdown(__VA_ARGS__)
#define poll(...)        fo2_poll(__VA_ARGS__)
#define ioctl(fd, request, arg) fo2_ioctl((fd), (unsigned long)(request), (void*)(arg))
#define close(fd)        fo2_close(fd)
#endif
