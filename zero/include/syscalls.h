// The system call numbers, shared by the kernel and the programs.
//
// To make a system call, a program puts the number in r7 and up to four arguments
// in r0 to r3, and runs the instruction "svc #0". The result comes back in r0: zero
// or more on success, or a negative error number (see kerrno.h).
#pragma once

#define SYS_EXIT   1 // (status)
#define SYS_READ   2 // (fd, buffer, size) -> bytes read
#define SYS_WRITE  3 // (fd, buffer, size) -> bytes written
#define SYS_GETPID 4 // () -> pid
#define SYS_SLEEP  5 // (milliseconds)
#define SYS_UPTIME 6 // (uint64_t *microseconds)
#define SYS_CRASH  7 // (how) crashes the kernel on purpose, to test its reports
