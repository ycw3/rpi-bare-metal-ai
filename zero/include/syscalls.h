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

// Files. The flags and structures are in files.h.
#define SYS_OPEN           10 // (path, flags) -> fd
#define SYS_CLOSE          11 // (fd)
#define SYS_LSEEK          12 // (fd, offset, from) -> new position
#define SYS_FILE_INFO      13 // (path, struct file_info *info)
#define SYS_OPEN_FILE_INFO 14 // (fd, struct file_info *info)
#define SYS_READ_DIRECTORY 15 // (fd, struct directory_entry *entry) -> 1, or 0 at the end
#define SYS_MAKE_DIRECTORY 16 // (path)
#define SYS_REMOVE         17 // (path) a file or an empty directory
#define SYS_RENAME         18 // (from, to)
#define SYS_CHDIR          19 // (path)
#define SYS_GETCWD         20 // (buffer, size) -> length of the path
