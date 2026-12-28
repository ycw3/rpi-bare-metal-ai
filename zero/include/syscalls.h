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
#define SYS_DUP2           21 // (fd, new fd) -> new fd
#define SYS_PIPE           22 // (int fds[2])

// Processes. Signals are in signals.h.
#define SYS_FORK           30 // () -> pid of the child, or 0 in the child
#define SYS_EXECUTE        31 // (path, argv, environment) only returns if it fails
#define SYS_WAIT           32 // (pid, int *status, don't wait) -> pid
#define SYS_GETPPID        33 // () -> pid of the parent
#define SYS_KILL           34 // (pid, signal)
#define SYS_IGNORE_SIGNAL  35 // (signal, ignore or not) -> how it was before
#define SYS_SET_GROUP      36 // (pid, group)
#define SYS_SET_FOREGROUND 37 // (group) which one Ctrl-C stops
#define SYS_PROCESS_INFO   38 // (slot, struct process_info *info) -> 1, or 0 at the end
#define SYS_FREE_PAGES     39 // () -> how many pages of memory are available
#define SYS_SET_HEAP_END   40 // (address, or 0 to ask) -> where the heap ends
