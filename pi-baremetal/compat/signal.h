// Wrapper around newlib's <signal.h>. There are no POSIX signals on bare metal (a crash is
// reported by Circle's exception handler with a stack trace); ft2-clone's crash handler only
// needs to compile.
#ifndef FT2_COMPAT_SIGNAL_H
#define FT2_COMPAT_SIGNAL_H

#include_next <signal.h>

#ifndef SA_RESETHAND
#define SA_RESETHAND 0x80000000
#endif

#endif
