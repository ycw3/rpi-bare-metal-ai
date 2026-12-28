#include "syscall.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/mmu.h"
#include "file.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"
#include "pipe.h"
#include "process.h"
#include "signals.h"
#include "syscalls.h"
#include "tty.h"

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

// Checks a string of up to max_size bytes, including the \0. Returns 0 if it's fine.
static int check_string(uintptr_t address, size_t max_size)
{
    for (size_t i = 0; i < max_size; i++) {
        if (!user_can_access(address + i, 1, false))
            return -EFAULT;
        if (*(const char *)(address + i) == '\0')
            return 0;
    }
    return -ENAMETOOLONG;
}

// Turns a path from the program into its absolute form.
static int get_path(uintptr_t address, char *result)
{
    int error = check_string(address, PATH_SIZE);
    return error ? error : path_resolve(current->directory, (const char *)address, result);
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

// Finds the lowest descriptor that is free, as POSIX promises, starting from this one.
static int find_free_fd(int fd)
{
    while (fd < MAX_FDS && current->files[fd])
        fd++;
    return fd < MAX_FDS ? fd : -EMFILE;
}

static int sys_open(uintptr_t path_address, int flags)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;

    int fd = find_free_fd(0);
    if (fd < 0)
        return fd;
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

static int sys_dup2(int fd, int new_fd)
{
    struct file *file = get_file(fd);
    if (!file || new_fd < 0 || new_fd >= MAX_FDS)
        return -EBADF;
    if (new_fd != fd) {
        if (current->files[new_fd])
            sys_close(new_fd);
        file_share(file);
        current->files[new_fd] = file;
    }
    return new_fd;
}

static int sys_pipe(uintptr_t result)
{
    if (!user_can_access(result, 2 * sizeof(int), true))
        return -EFAULT;
    int read_fd = find_free_fd(0);
    int write_fd = read_fd < 0 ? read_fd : find_free_fd(read_fd + 1);
    if (write_fd < 0)
        return write_fd;

    int error = pipe_create(&current->files[read_fd], &current->files[write_fd]);
    if (error) {
        current->files[read_fd] = current->files[write_fd] = NULL;
        return error;
    }
    ((int *)result)[0] = read_fd;
    ((int *)result)[1] = write_fd;
    return 0;
}

// Copies a list of strings from the program: argv or the environment.
static int add_arguments(struct arguments *arguments, uintptr_t list)
{
    for (;; list += sizeof(uintptr_t)) {
        if (list % sizeof(uintptr_t) != 0 || !user_can_access(list, sizeof(uintptr_t), false))
            return -EFAULT;
        uintptr_t string = *(const uintptr_t *)list;
        if (string == 0)
            return arguments_end_list(arguments);

        int error = check_string(string, PAGE_SIZE);
        if (!error)
            error = arguments_add(arguments, (const char *)string);
        if (error)
            return error == -ENAMETOOLONG ? -E2BIG : error;
    }
}

static int sys_execute(uintptr_t path_address, uintptr_t argv, uintptr_t environment,
                       struct trap_frame *frame)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;

    struct arguments arguments;
    if (!arguments_init(&arguments))
        return -ENOMEM;
    error = add_arguments(&arguments, argv);
    if (!error)
        error = add_arguments(&arguments, environment);
    if (!error)
        error = process_execute(path, &arguments, frame);
    if (error) {
        arguments_free(&arguments);
        return error;
    }
    return frame->r[0]; // the result goes into r0, which now holds argc
}

static int sys_wait(int pid, uintptr_t status_address, bool dont_wait)
{
    if (status_address && !user_can_access(status_address, sizeof(int), true))
        return -EFAULT;
    int status;
    int result = process_wait_for_child(pid, &status, dont_wait);
    if (result > 0 && status_address)
        *(int *)status_address = status;
    return result;
}

static int sys_kill(int pid, int signal)
{
    if (pid == -1)
        return -EINVAL; // "everything", which we don't support
    int result = process_signal(pid == 0 ? -current->group : pid, signal);
    return result < 0 ? result : 0;
}

static int sys_ignore_signal(int signal, bool ignore)
{
    if (signal <= 0 || signal >= SIGNAL_COUNT || signal == SIGKILL)
        return -EINVAL;
    uint32_t bit = 1u << signal;
    bool before = current->ignored_signals & bit;
    if (ignore)
        current->ignored_signals |= bit;
    else
        current->ignored_signals &= ~bit;
    return before;
}

static int sys_process_info(unsigned slot, uintptr_t info)
{
    if (!user_can_access(info, sizeof(struct process_info), true))
        return -EFAULT;
    return process_get_info(slot, (struct process_info *)info);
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
    case SYS_EXIT:   process_end((r[0] & 0xFF) << 8);
    case SYS_READ:   return sys_read(r[0], r[1], r[2]);
    case SYS_WRITE:  return sys_write(r[0], r[1], r[2]);
    case SYS_GETPID: return current->pid;
    case SYS_SLEEP:  return process_sleep_until(timer_us() + r[0] * 1000ull);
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
    case SYS_DUP2:           return sys_dup2(r[0], r[1]);
    case SYS_PIPE:           return sys_pipe(r[0]);

    case SYS_FORK:           return process_fork(frame);
    case SYS_EXECUTE:        return sys_execute(r[0], r[1], r[2], frame);
    case SYS_WAIT:           return sys_wait(r[0], r[1], r[2]);
    case SYS_GETPPID:        return current->parent ? current->parent->pid : 0;
    case SYS_KILL:           return sys_kill(r[0], r[1]);
    case SYS_IGNORE_SIGNAL:  return sys_ignore_signal(r[0], r[1]);
    case SYS_SET_GROUP:      return process_set_group(r[0], r[1]);
    case SYS_SET_FOREGROUND: tty_set_foreground(r[0]); return 0;
    case SYS_PROCESS_INFO:   return sys_process_info(r[0], r[1]);
    case SYS_FREE_PAGES:     return pages_available();

    default: return -ENOSYS;
    }
}
