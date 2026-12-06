/* fcntl.h for MinGW-w64: the CRT's, plus the fcntl() the runtime calls once (F_GETFL on its open files, to
 * find the writable ones to flush at exit). Access modes are not tracked: every file reads as O_RDWR. */
#pragma once
#include_next <fcntl.h>
#define F_GETFL 3
#define F_SETFL 4
#ifndef O_ACCMODE
#define O_ACCMODE (O_RDONLY | O_WRONLY | O_RDWR)
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x800
#endif
static inline int fo2_fcntl(int fd, int cmd, ...) { (void)fd; return cmd == F_GETFL ? O_RDWR : 0; }
#define fcntl fo2_fcntl
