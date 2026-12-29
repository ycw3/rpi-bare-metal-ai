// The system call numbers. They are the ones that Linux uses on 32-bit ARM, because the C
// library is written for Linux. The structures that go with them are in linux.h.
//
// To make a system call, a program puts the number in r7 and up to six arguments in r0
// to r5, and runs the instruction "svc #0". The result comes back in r0: zero or more on
// success, or a negative error number (see kerrno.h).
#pragma once

#define SYS_EXIT            1   // (status) ends the thread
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
#define SYS_PAUSE           29  // () waits for a signal
#define SYS_ACCESS          33  // (path, mode) whether the file exists
#define SYS_KILL            37  // (pid, signal)
#define SYS_RENAME          38  // (from, to)
#define SYS_MKDIR           39  // (path, mode)
#define SYS_RMDIR           40  // (path) removes an empty directory
#define SYS_DUP             41  // (fd) -> another fd for the same file
#define SYS_PIPE            42  // (int fds[2])
#define SYS_BRK             45  // (address, or 0 to ask) -> where the heap ends
#define SYS_IOCTL           54  // (fd, request, argument)
#define SYS_SETPGID         57  // (pid, group)
#define SYS_UMASK           60  // (mode) -> the mode before
#define SYS_DUP2            63  // (fd, new fd) -> new fd
#define SYS_GETPPID         64  // () -> pid of the parent
#define SYS_READLINK        85  // (path, buffer, size) -> length
#define SYS_MUNMAP          91  // (address, size)
#define SYS_SETSID          66  // () starts a new group -> its number
#define SYS_SETITIMER       104 // (kind, struct alarm_time *new, struct alarm_time *old)
#define SYS_GETITIMER       105 // (kind, struct alarm_time *time)
#define SYS_WAIT4           114 // (pid, int *status, options, usage) -> pid
#define SYS_FSYNC           118 // (fd)
#define SYS_SIGRETURN       119 // () the end of a function that was called for a signal
#define SYS_CLONE           120 // (flags, stack, int *id, thread pointer, clear at end)
                                // -> pid or thread id, like fork
#define SYS_UNAME           122 // (struct system_name *name)
#define SYS_MPROTECT        125 // (address, size, protection)
#define SYS_GETPGID         132 // (pid) -> group
#define SYS_LLSEEK          140 // (fd, offset / 2^32, rest, int64_t *position, from)
#define SYS_SELECT          142 // (count, three sets of fds, struct { s, us } *time) -> ready
#define SYS_MSYNC           144 // (address, size, flags)
#define SYS_READV           145 // (fd, struct buffer_part *parts, count) -> bytes read
#define SYS_WRITEV          146 // (fd, struct buffer_part *parts, count) -> bytes written
#define SYS_SCHED_YIELD     158 // () lets another thread run
#define SYS_NANOSLEEP       162 // (struct time32 *time, struct time32 *remaining)
#define SYS_POLL            168 // (struct poll_request *list, count, milliseconds) -> ready
#define SYS_RT_SIGRETURN    173 // the same as SYS_SIGRETURN
#define SYS_RT_SIGACTION    174 // (signal, new action, old action, size of a signal set)
#define SYS_RT_SIGPROCMASK  175 // (how, new set, old set, size)
#define SYS_RT_SIGPENDING   176 // (set, size)
#define SYS_RT_SIGTIMEDWAIT 177 // (set, info, struct time32 *time, size) -> signal
#define SYS_RT_SIGSUSPEND   179 // (set, size)
#define SYS_PREAD64         180 // (fd, buffer, size, unused, position in r4 and r5)
#define SYS_PWRITE64        181 // (fd, buffer, size, unused, position in r4 and r5)
#define SYS_GETCWD          183 // (buffer, size) -> size of the path, including the \0
#define SYS_MMAP2           192 // (address, size, protection, flags, fd, page) -> address
#define SYS_FTRUNCATE64     194 // (fd, unused, size in r2 and r3)
#define SYS_GETUID32        199 // () -> 0
#define SYS_GETGID32        200 // () -> 0
#define SYS_GETEUID32       201 // () -> 0
#define SYS_GETEGID32       202 // () -> 0
#define SYS_GETDENTS64      217 // (fd, buffer, size) -> bytes, or 0 at the end
#define SYS_FCNTL64         221 // (fd, command, argument)
#define SYS_GETTID          224 // () -> thread id
#define SYS_TKILL           238 // (thread id, signal)
#define SYS_FUTEX           240 // (address, operation, value, time or count, address 2)
#define SYS_EXIT_GROUP      248 // (status) ends the process
#define SYS_SET_TID_ADDRESS 256 // (address) see clear_at_end in thread.h -> thread id
#define SYS_CLOCK_GETRES    264 // (clock, struct time32 *resolution)
#define SYS_CLOCK_NANOSLEEP 265 // (clock, flags, struct time32 *time, *remaining)
#define SYS_SOCKET          281 // (domain, type, protocol) -> fd
#define SYS_BIND            282 // (fd, struct socket_address *address, size)
#define SYS_CONNECT         283 // (fd, struct socket_address *address, size)
#define SYS_LISTEN          284 // (fd, how many may wait)
#define SYS_ACCEPT          285 // (fd, struct socket_address *address, size *) -> fd
#define SYS_SOCKETPAIR      288 // (domain, type, protocol, int fds[2])
#define SYS_SENDTO          290 // (fd, buffer, size, flags, address, size) -> bytes written
#define SYS_RECVFROM        292 // (fd, buffer, size, flags, address, size *) -> bytes read
#define SYS_SHUTDOWN        293 // (fd, how)
#define SYS_PSELECT6        335 // the same with struct time32 *, and signals to block
#define SYS_DUP3            358 // (fd, new fd, flags) -> new fd
#define SYS_PIPE2           359 // (int fds[2], flags)
#define SYS_ACCEPT4         366 // the same as SYS_ACCEPT, with flags for the new fd
#define SYS_STATX           397 // (fd, path, flags, mask, struct statx *info)
#define SYS_CLOCK_GETTIME64 403 // (clock, struct time64 *time)
#define SYS_CLOCK_NANOSLEEP_TIME64 407 // like 265, but with struct time64

// On ARM, Linux has a few more of its own, far away from the others.
#define SYS_CACHEFLUSH 0xF0002 // (start, end, 0) makes instructions that were changed work
#define SYS_SET_TLS    0xF0005 // (value) sets the thread pointer

// These don't exist in Linux.
#define SYS_PROCESS_INFO 1000 // (slot, struct process_info *info) -> 1, or 0 at the end
#define SYS_FREE_PAGES   1001 // () -> how many pages of memory are available
#define SYS_CRASH        1002 // (how) crashes the kernel on purpose, to test its reports
