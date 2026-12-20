/* MinGW CRT flags used by the runtime. Guest handles track write access at open. */
#pragma once
#include_next <fcntl.h>
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x800
#endif
