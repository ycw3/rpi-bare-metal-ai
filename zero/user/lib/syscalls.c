// The functions that ask the kernel to do something.
//
// The C library, newlib, is in two parts. Most of it doesn't need an operating system.
// What does, such as printf() and malloc(), is built on about twenty functions that the
// system has to provide. Their names start with an underscore, and newlib has a function
// without one for each, such as write() for _write(). The functions further down are
// ones that newlib declares, or that POSIX describes, but that it doesn't have.

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "syscalls.h"
#include "user.h"

// The kernel's side of the interface is Linux's, and newlib isn't written for Linux. Where
// the two use different numbers for the same thing, the functions below translate. These
// have the same names in both, so get the kernel's under other names.
enum { NEWLIB_APPEND = O_APPEND, NEWLIB_CREAT = O_CREAT, NEWLIB_TRUNC = O_TRUNC,
       NEWLIB_EXCL = O_EXCL };
#undef O_RDONLY
#undef O_WRONLY
#undef O_RDWR
#undef O_ACCMODE
#undef O_APPEND
#undef O_CREAT
#undef O_TRUNC
#undef O_EXCL
#undef O_NONBLOCK
#undef O_CLOEXEC
#undef O_DIRECTORY
#undef AT_FDCWD
#undef F_DUPFD_CLOEXEC
#undef CLOCK_REALTIME
#undef CLOCK_MONOTONIC
#include "linux.h"

int raw_system_call(int number, int a, int b, int c, int d, int e, int f)
{
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int r4 __asm__("r4") = e;
    register int r5 __asm__("r5") = f;
    register int r7 __asm__("r7") = number;
    __asm__ volatile("svc #0" : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

static int system_call(int number, int a, int b, int c)
{
    return raw_system_call(number, a, b, c, 0, 0, 0);
}

// The kernel returns errors as negative numbers. POSIX functions return -1 and put
// the error number in errno.
static int result(int value)
{
    if (value >= 0)
        return value;
    switch (-value) {
    case 36:  errno = ENAMETOOLONG; break;
    case 38:  errno = ENOSYS; break;
    case 39:  errno = ENOTEMPTY; break;
    case 110: errno = ETIMEDOUT; break;
    default:  errno = -value; break; // the others are the same
    }
    return -1;
}

// What newlib needs

void _exit(int status)
{
    system_call(SYS_EXIT_GROUP, status, 0, 0);
    for (;;)
        ; // not reached, but the compiler doesn't know that
}

int _read(int fd, void *buffer, size_t size)
{
    return result(system_call(SYS_READ, fd, (int)buffer, size));
}

int _write(int fd, const void *buffer, size_t size)
{
    return result(system_call(SYS_WRITE, fd, (int)buffer, size));
}

int _open(const char *path, int flags, int mode)
{
    int kernel_flags = (flags & O_ACCMODE) | (flags & NEWLIB_APPEND ? O_APPEND : 0)
                     | (flags & NEWLIB_CREAT ? O_CREAT : 0)
                     | (flags & NEWLIB_TRUNC ? O_TRUNC : 0)
                     | (flags & NEWLIB_EXCL ? O_EXCL : 0);
    return result(system_call(SYS_OPEN, (int)path, kernel_flags, mode));
}

int _close(int fd)
{
    return result(system_call(SYS_CLOSE, fd, 0, 0));
}

int _lseek(int fd, int offset, int from)
{
    return result(system_call(SYS_LSEEK, fd, offset, from));
}

static int get_info(int fd, const char *path, int flags, struct stat *stat)
{
    struct statx info;
    if (result(raw_system_call(SYS_STATX, fd, (int)path, flags, STATX_BASIC_STATS,
                               (int)&info, 0)) < 0)
        return -1;
    memset(stat, 0, sizeof *stat);
    stat->st_mode = info.mode;
    stat->st_size = info.size;
    stat->st_nlink = info.link_count;
    stat->st_blksize = 1024; // how much newlib reads and writes at once
    return 0;
}

int _stat(const char *path, struct stat *stat)
{
    return get_info(AT_FDCWD, path, 0, stat);
}

int _fstat(int fd, struct stat *stat)
{
    return get_info(fd, "", AT_EMPTY_PATH, stat);
}

int _isatty(int fd)
{
    struct window_size size; // only terminals have one
    return result(system_call(SYS_IOCTL, fd, TIOCGWINSZ, (int)&size)) == 0;
}

int _unlink(const char *path)
{
    return result(system_call(SYS_UNLINK, (int)path, 0, 0));
}

int _link(const char *from, const char *to)
{
    (void)from, (void)to;
    return result(-ENOSYS); // a file can only have one name here
}

// malloc() calls this to get more memory. It returns where the new part starts.
void *_sbrk(ptrdiff_t change)
{
    int end = system_call(SYS_BRK, 0, 0, 0);
    if (change != 0 && system_call(SYS_BRK, end + change, 0, 0) != end + change) {
        errno = ENOMEM;
        return (void *)-1;
    }
    return (void *)end;
}

int _fork(void)
{
    return result(system_call(SYS_FORK, 0, 0, 0));
}

int _execve(const char *path, char *const argv[], char *const environment[])
{
    return result(system_call(SYS_EXECVE, (int)path, (int)argv, (int)environment));
}

int _wait(int *status)
{
    return result(system_call(SYS_WAIT4, -1, (int)status, 0));
}

int _kill(int pid, int signal)
{
    return result(system_call(SYS_KILL, pid, signal, 0));
}

int _getpid(void)
{
    return system_call(SYS_GETPID, 0, 0, 0);
}

// The Pi has no clock that keeps running while it is off, so time starts at 0, which is
// 1970, each time it is turned on.
int _gettimeofday(struct timeval *time, void *zone)
{
    (void)zone;
    uint64_t now = uptime_us();
    time->tv_sec = now / 1000000;
    time->tv_usec = now % 1000000;
    return 0;
}

clock_t _times(struct tms *times)
{
    clock_t now = uptime_us() / (1000000 / CLOCKS_PER_SEC);
    *times = (struct tms){ .tms_utime = now }; // the kernel doesn't count it by process
    return now;
}

// What newlib leaves out

pid_t waitpid(pid_t pid, int *status, int options)
{
    return result(system_call(SYS_WAIT4, pid, (int)status, options));
}

// Like execve(), but looks for the program in the directories in PATH.
int execvp(const char *name, char *const argv[])
{
    if (strchr(name, '/'))
        return execve(name, argv, environ);

    const char *directory = getenv("PATH");
    if (!directory)
        directory = "/bin";
    while (*directory) {
        size_t length = strcspn(directory, ":");
        char path[256];
        if (length + 1 + strlen(name) < sizeof path) {
            memcpy(path, directory, length);
            path[length] = '/';
            strcpy(path + length + 1, name);
            execve(path, argv, environ);
            if (errno != ENOENT && errno != ENODEV)
                return -1;
        }
        directory += length;
        if (*directory == ':')
            directory++;
    }
    errno = ENOENT;
    return -1;
}

int dup2(int fd, int new_fd)
{
    return result(system_call(SYS_DUP2, fd, new_fd, 0));
}

int pipe(int fds[2])
{
    return result(system_call(SYS_PIPE, (int)fds, 0, 0));
}

int mkdir(const char *path, mode_t mode)
{
    return result(system_call(SYS_MKDIR, (int)path, mode, 0));
}

int rmdir(const char *path)
{
    return result(system_call(SYS_RMDIR, (int)path, 0, 0));
}

int rename(const char *from, const char *to)
{
    return result(system_call(SYS_RENAME, (int)from, (int)to, 0));
}

int chdir(const char *path)
{
    return result(system_call(SYS_CHDIR, (int)path, 0, 0));
}

char *getcwd(char *buffer, size_t size)
{
    return result(system_call(SYS_GETCWD, (int)buffer, size, 0)) < 0 ? NULL : buffer;
}

// A signal can only be ignored or have its normal effect, which is to end the program.
// Calling a function in the program isn't supported.
_sig_func_ptr signal(int signal, _sig_func_ptr action)
{
    if (action != SIG_IGN && action != SIG_DFL) {
        errno = EINVAL;
        return SIG_ERR;
    }
    struct signal_action new = { .handler = (uint32_t)action }, old;
    if (result(system_call(SYS_RT_SIGACTION, signal, (int)&new, (int)&old)) < 0)
        return SIG_ERR;
    return (_sig_func_ptr)old.handler;
}

int raise(int signal)
{
    return kill(getpid(), signal);
}

int setpgid(pid_t pid, pid_t group)
{
    return result(system_call(SYS_SETPGID, pid, group, 0));
}

int tcsetpgrp(int fd, pid_t group)
{
    int number = group;
    return result(system_call(SYS_IOCTL, fd, TIOCSPGRP, (int)&number));
}

pid_t getppid(void)
{
    return system_call(SYS_GETPPID, 0, 0, 0);
}

int usleep(useconds_t microseconds)
{
    struct time32 time = { microseconds / 1000000, microseconds % 1000000 * 1000 };
    return result(system_call(SYS_NANOSLEEP, (int)&time, 0, 0));
}

unsigned sleep(unsigned seconds)
{
    struct time32 time = { seconds, 0 };
    system_call(SYS_NANOSLEEP, (int)&time, 0, 0);
    return 0;
}

// What only this system has. See user.h.

int get_process_info(unsigned slot, struct process_info *info)
{
    return result(system_call(SYS_PROCESS_INFO, slot, (int)info, 0));
}

int free_pages(void)
{
    return system_call(SYS_FREE_PAGES, 0, 0, 0);
}

uint64_t uptime_us(void)
{
    struct time64 time;
    system_call(SYS_CLOCK_GETTIME64, CLOCK_MONOTONIC, (int)&time, 0);
    return time.seconds * 1000000 + time.nanoseconds / 1000;
}

void crash_kernel(int how)
{
    system_call(SYS_CRASH, how, 0, 0);
}
