// The functions that ask the kernel to do something. Their names, arguments and
// results are the ones POSIX prescribes, so the declarations come from the standard
// headers.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "syscalls.h"
#include "user.h"

static int system_call(int number, int a, int b, int c)
{
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r7 __asm__("r7") = number;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

// The kernel returns errors as negative numbers. POSIX functions return -1 and put
// the error number in errno.
static int result(int value)
{
    if (value >= 0)
        return value;
    errno = -value;
    return -1;
}

int *__errno(void) // the standard headers define errno as *__errno()
{
    static int number;
    return &number;
}

void _exit(int status)
{
    system_call(SYS_EXIT, status, 0, 0);
    for (;;)
        ; // not reached, but the compiler doesn't know that
}

ssize_t read(int fd, void *buffer, size_t size)
{
    return result(system_call(SYS_READ, fd, (int)buffer, size));
}

ssize_t write(int fd, const void *buffer, size_t size)
{
    return result(system_call(SYS_WRITE, fd, (int)buffer, size));
}

int open(const char *path, int flags, ...)
{
    return result(system_call(SYS_OPEN, (int)path, flags, 0));
}

int close(int fd)
{
    return result(system_call(SYS_CLOSE, fd, 0, 0));
}

off_t lseek(int fd, off_t offset, int from)
{
    return result(system_call(SYS_LSEEK, fd, offset, from));
}

static int convert_info(int error, const struct file_info *info, struct stat *stat)
{
    if (result(error) < 0)
        return -1;
    memset(stat, 0, sizeof *stat);
    stat->st_mode = info->type | 0755; // everyone may do everything
    stat->st_size = info->size;
    stat->st_nlink = 1;
    return 0;
}

int stat(const char *path, struct stat *stat)
{
    struct file_info info;
    int error = system_call(SYS_FILE_INFO, (int)path, (int)&info, 0);
    return convert_info(error, &info, stat);
}

int fstat(int fd, struct stat *stat)
{
    struct file_info info;
    int error = system_call(SYS_OPEN_FILE_INFO, fd, (int)&info, 0);
    return convert_info(error, &info, stat);
}

int read_directory(int fd, struct directory_entry *entry)
{
    return result(system_call(SYS_READ_DIRECTORY, fd, (int)entry, 0));
}

int mkdir(const char *path, mode_t mode)
{
    (void)mode; // there are no permissions
    return result(system_call(SYS_MAKE_DIRECTORY, (int)path, 0, 0));
}

int unlink(const char *path)
{
    return result(system_call(SYS_REMOVE, (int)path, 0, 0));
}

int rmdir(const char *path)
{
    return result(system_call(SYS_REMOVE, (int)path, 0, 0));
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

pid_t getpid(void)
{
    return system_call(SYS_GETPID, 0, 0, 0);
}

unsigned sleep(unsigned seconds)
{
    system_call(SYS_SLEEP, seconds * 1000, 0, 0);
    return 0;
}

uint64_t uptime_us(void)
{
    uint64_t time;
    system_call(SYS_UPTIME, (int)&time, 0, 0);
    return time;
}

void crash_kernel(int how)
{
    system_call(SYS_CRASH, how, 0, 0);
}
