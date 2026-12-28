// The system call numbers. They are the ones that Linux uses on 32-bit ARM, because the C
// library is written for Linux. The structures that go with them are in linux.h.
//
// To make a system call, a program puts the number in r7 and up to six arguments in r0
// to r5, and runs the instruction "svc #0". The result comes back in r0: zero or more on
// success, or a negative error number (see kerrno.h).
#pragma once

#define SYS_EXIT            1   // (status)
#define SYS_FORK            2   // () -> pid of the child, or 0 in the child
#define SYS_READ            3   // (fd, buffer, size) -> bytes read
#define SYS_WRITE           4   // (fd, buffer, size) -> bytes written
#define SYS_OPEN            5   // (path, flags, mode) -> fd
#define SYS_CLOSE           6   // (fd)
#define SYS_UNLINK          10  // (path) removes a file
#define SYS_EXECVE          11  // (path, argv, environment) only returns if it fails
#define SYS_CHDIR           12  // (path)
#define SYS_LSEEK           19  // (fd, offset, from) -> new position
#define SYS_GETPID          20  // () -> pid
#define SYS_KILL            37  // (pid, signal)
#define SYS_RENAME          38  // (from, to)
#define SYS_MKDIR           39  // (path, mode)
#define SYS_RMDIR           40  // (path) removes an empty directory
#define SYS_DUP             41  // (fd) -> another fd for the same file
#define SYS_PIPE            42  // (int fds[2])
#define SYS_BRK             45  // (address, or 0 to ask) -> where the heap ends
#define SYS_IOCTL           54  // (fd, request, argument)
#define SYS_SETPGID         57  // (pid, group)
#define SYS_DUP2            63  // (fd, new fd) -> new fd
#define SYS_GETPPID         64  // () -> pid of the parent
#define SYS_WAIT4           114 // (pid, int *status, options, usage) -> pid
#define SYS_LLSEEK          140 // (fd, offset / 2^32, rest, int64_t *position, from)
#define SYS_READV           145 // (fd, struct buffer_part *parts, count) -> bytes read
#define SYS_WRITEV          146 // (fd, struct buffer_part *parts, count) -> bytes written
#define SYS_NANOSLEEP       162 // (struct time32 *time, struct time32 *remaining)
#define SYS_RT_SIGACTION    174 // (signal, new action, old action, size of a signal set)
#define SYS_GETCWD          183 // (buffer, size) -> size of the path, including the \0
#define SYS_GETDENTS64      217 // (fd, buffer, size) -> bytes, or 0 at the end
#define SYS_FCNTL64         221 // (fd, command, argument)
#define SYS_EXIT_GROUP      248 // (status)
#define SYS_SET_TID_ADDRESS 256 // (address) -> pid
#define SYS_DUP3            358 // (fd, new fd, flags) -> new fd
#define SYS_PIPE2           359 // (int fds[2], flags)
#define SYS_STATX           397 // (fd, path, flags, mask, struct statx *info)
#define SYS_CLOCK_GETTIME64 403 // (clock, struct time64 *time)

// On ARM, Linux has a few more of its own, far away from the others.
#define SYS_SET_TLS 0xF0005 // (value) sets the thread pointer

// These don't exist in Linux.
#define SYS_PROCESS_INFO 1000 // (slot, struct process_info *info) -> 1, or 0 at the end
#define SYS_FREE_PAGES   1001 // () -> how many pages of memory are available
#define SYS_CRASH        1002 // (how) crashes the kernel on purpose, to test its reports
