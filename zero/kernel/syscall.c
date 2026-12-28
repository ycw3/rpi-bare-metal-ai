#include "syscall.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/mmu.h"
#include "file.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "process.h"
#include "syscalls.h"

// Programs pass us addresses, and may pass wrong ones, by mistake or on purpose.
// If we used them unchecked, any program could crash the kernel, or have it read
// and write memory that the program itself can't. So this checks that the program
// could access every page of the range.
static bool user_can_access(uintptr_t start, size_t size, bool for_writing)
{
    if (size == 0)
        return true;
    if (start < USER_START || start >= USER_END || size > USER_END - start)
        return false;
    for (uintptr_t page = PAGE_ROUND_DOWN(start); page < start + size; page += PAGE_SIZE) {
        if (!mmu_find(current->page_table, page, for_writing))
            return false;
    }
    return true;
}

// Copies a path from the program, and turns it into its absolute form.
static int get_path(uintptr_t address, char *result)
{
    char path[PATH_SIZE];
    for (size_t i = 0; i < sizeof path; i++) {
        if (!user_can_access(address + i, 1, false))
            return -EFAULT;
        path[i] = *(const char *)(address + i);
        if (path[i] == '\0')
            return path_resolve(current->directory, path, result);
    }
    return -ENAMETOOLONG;
}

static struct file *get_file(int fd)
{
    return fd >= 0 && fd < MAX_FDS ? current->files[fd] : NULL;
}

static int sys_read(int fd, uintptr_t buffer, size_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!user_can_access(buffer, size, true))
        return -EFAULT;
    return file_read(file, (void *)buffer, size);
}

static int sys_write(int fd, uintptr_t buffer, size_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!user_can_access(buffer, size, false))
        return -EFAULT;
    return file_write(file, (const void *)buffer, size);
}

static int sys_open(uintptr_t path_address, int flags)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;

    int fd = 0; // POSIX promises the lowest number that is free
    while (fd < MAX_FDS && current->files[fd])
        fd++;
    if (fd == MAX_FDS)
        return -EMFILE;
    error = file_open(path, flags, &current->files[fd]);
    return error ? error : fd;
}

static int sys_close(int fd)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    current->files[fd] = NULL;
    file_close(file);
    return 0;
}

static int sys_lseek(int fd, int offset, int from)
{
    struct file *file = get_file(fd);
    return file ? file_seek(file, offset, from) : -EBADF;
}

static int sys_file_info(uintptr_t path_address, uintptr_t info)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;
    if (!user_can_access(info, sizeof(struct file_info), true))
        return -EFAULT;
    return file_info(path, (struct file_info *)info);
}

static int sys_open_file_info(int fd, uintptr_t info)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!user_can_access(info, sizeof(struct file_info), true))
        return -EFAULT;
    return file->operations->info(file, (struct file_info *)info);
}

static int sys_read_directory(int fd, uintptr_t entry)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!file->operations->read_directory)
        return -ENOTDIR;
    if (!user_can_access(entry, sizeof(struct directory_entry), true))
        return -EFAULT;
    return file->operations->read_directory(file, (struct directory_entry *)entry);
}

// For the calls that need only a path.
static int with_path(uintptr_t path_address, int (*function)(const char *path))
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    return error ? error : function(path);
}

static int sys_rename(uintptr_t from_address, uintptr_t to_address)
{
    char from[PATH_SIZE], to[PATH_SIZE];
    int error = get_path(from_address, from);
    if (!error)
        error = get_path(to_address, to);
    return error ? error : file_rename(from, to);
}

static int change_directory(const char *path)
{
    struct file_info info;
    int error = file_info(path, &info);
    if (error)
        return error;
    if (info.type != FILE_DIRECTORY)
        return -ENOTDIR;
    kstrlcpy(current->directory, path, sizeof current->directory);
    return 0;
}

static int sys_getcwd(uintptr_t buffer, size_t size)
{
    size_t length = kstrlen(current->directory);
    if (size < length + 1)
        return -EINVAL;
    if (!user_can_access(buffer, length + 1, true))
        return -EFAULT;
    memcpy((void *)buffer, current->directory, length + 1);
    return length;
}

static int sys_uptime(uintptr_t result)
{
    if (!user_can_access(result, sizeof(uint64_t), true))
        return -EFAULT;
    *(uint64_t *)result = timer_us();
    return 0;
}

static int sys_crash(int how)
{
    volatile uintptr_t address = how == 3 ? (uintptr_t)sys_crash : 0;

    if (how == 1)
        __builtin_trap(); // an instruction that is guaranteed to be undefined
    else if (how == 2)
        (void)*(volatile uint32_t *)address; // read through a null pointer
    else if (how == 3)
        *(volatile uint32_t *)address = 0; // overwrite the kernel's code
    return -EINVAL;
}

int system_call(struct trap_frame *frame)
{
    uint32_t *r = frame->r;

    switch (r[7]) {
    case SYS_EXIT:   process_exit(r[0]);
    case SYS_READ:   return sys_read(r[0], r[1], r[2]);
    case SYS_WRITE:  return sys_write(r[0], r[1], r[2]);
    case SYS_GETPID: return current->pid;
    case SYS_SLEEP:  process_sleep_until(timer_us() + r[0] * 1000ull); return 0;
    case SYS_UPTIME: return sys_uptime(r[0]);
    case SYS_CRASH:  return sys_crash(r[0]);

    case SYS_OPEN:           return sys_open(r[0], r[1]);
    case SYS_CLOSE:          return sys_close(r[0]);
    case SYS_LSEEK:          return sys_lseek(r[0], r[1], r[2]);
    case SYS_FILE_INFO:      return sys_file_info(r[0], r[1]);
    case SYS_OPEN_FILE_INFO: return sys_open_file_info(r[0], r[1]);
    case SYS_READ_DIRECTORY: return sys_read_directory(r[0], r[1]);
    case SYS_MAKE_DIRECTORY: return with_path(r[0], file_make_directory);
    case SYS_REMOVE:         return with_path(r[0], file_remove);
    case SYS_RENAME:         return sys_rename(r[0], r[1]);
    case SYS_CHDIR:          return with_path(r[0], change_directory);
    case SYS_GETCWD:         return sys_getcwd(r[0], r[1]);

    default: return -ENOSYS;
    }
}
