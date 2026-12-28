// System calls about files: from the number of a file descriptor to a struct file.

#include <stdbool.h>

#include "arch/mmu.h"
#include "file.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"
#include "pipe.h"
#include "process.h"
#include "screen.h"
#include "socket.h"
#include "system_calls.h"
#include "tty.h"
#include "user_memory.h"

struct file *get_file(int fd)
{
    return fd >= 0 && fd < MAX_FDS ? current->files[fd] : NULL;
}

// Finds the lowest descriptor that is free, as POSIX promises, starting from this one.
static int find_free_fd(int fd)
{
    while (fd < MAX_FDS && current->files[fd])
        fd++;
    return fd < MAX_FDS ? fd : -EMFILE;
}

// Whether to close this descriptor when the process starts another program.
static void set_close_on_exec(int fd, bool close)
{
    if (close)
        current->close_on_exec |= 1u << fd;
    else
        current->close_on_exec &= ~(1u << fd);
}

// Reading and writing

// Reading from a pipe or the terminal may have to wait. Meanwhile, another thread of the
// program can give the buffer back to the kernel, or close the file. So these two use a
// page of our own instead of the program's buffer, and count as one more user of the file.

// The flags are for sockets.

static int read_and_wait(struct file *file, uintptr_t buffer, size_t size, int flags)
{
    void *page = page_alloc();
    if (!page)
        return -ENOMEM;
    file_share(file);
    size_t count = size < PAGE_SIZE ? size : PAGE_SIZE;
    int result = flags ? socket_receive(file, page, count, flags) : file_read(file, page, count);
    if (result > 0 && copy_to_program(buffer, page, result) < 0)
        result = -EFAULT;
    file_close(file);
    page_free(page);
    return result;
}

static int write_and_wait(struct file *file, uintptr_t buffer, size_t size, int flags)
{
    void *page = page_alloc();
    if (!page)
        return -ENOMEM;
    file_share(file);
    size_t done = 0;
    int result = 0;
    size_t count;
    do {
        count = size - done < PAGE_SIZE ? size - done : PAGE_SIZE;
        result = copy_from_program(page, buffer + done, count);
        if (!result)
            result = flags ? socket_send(file, page, count, flags) : file_write(file, page, count);
        if (result > 0)
            done += result;
    } while (result > 0 && (size_t)result == count && done < size);
    file_close(file);
    page_free(page);
    return done ? (int)done : result;
}

int sys_read(int fd, uintptr_t buffer, size_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!user_can_access(buffer, size, true))
        return -EFAULT;
    return file->operations->seek ? file_read(file, (void *)buffer, size)
                                  : read_and_wait(file, buffer, size, 0);
}

int sys_write(int fd, uintptr_t buffer, size_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!user_can_access(buffer, size, false))
        return -EFAULT;
    return file->operations->seek ? file_write(file, (const void *)buffer, size)
                                  : write_and_wait(file, buffer, size, 0);
}

int sys_recvfrom(int fd, uintptr_t buffer, size_t size, int flags)
{
    struct file *file = get_file(fd);
    if (!file || !socket_is_one(file))
        return file ? -ENOTSOCK : -EBADF;
    if (flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL))
        return -EINVAL;
    return user_can_access(buffer, size, true) ? read_and_wait(file, buffer, size, flags)
                                               : -EFAULT;
}

int sys_sendto(int fd, uintptr_t buffer, size_t size, int flags)
{
    struct file *file = get_file(fd);
    if (!file || !socket_is_one(file))
        return file ? -ENOTSOCK : -EBADF;
    if (flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL))
        return -EINVAL;
    return user_can_access(buffer, size, false) ? write_and_wait(file, buffer, size, flags)
                                                : -EFAULT;
}

// Reads or writes several buffers, one after the other, until one of them is only done in
// part. The C library uses this to write what it has collected and what is new in one go.
static int for_each_part(int fd, uintptr_t parts, size_t count,
                         int (*function)(int fd, uintptr_t buffer, size_t size))
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (count > MAX_BUFFER_PARTS)
        return -EINVAL;

    int done = 0;
    for (size_t i = 0; i < count; i++) {
        struct buffer_part part;
        int result = copy_from_program(&part, parts + i * sizeof part, sizeof part);
        if (!result && part.size == 0)
            continue;
        if (!result)
            result = function(fd, part.address, part.size);
        if (result < 0)
            return done ? done : result;
        done += result;
        if ((size_t)result < part.size)
            break;
        // A pipe or the terminal may have nothing more right now. Don't wait for it when
        // there is already something to return.
        if (function == sys_read && !file->operations->seek)
            break;
    }
    return done;
}

int sys_readv(int fd, uintptr_t parts, size_t count)
{
    return for_each_part(fd, parts, count, sys_read);
}

int sys_writev(int fd, uintptr_t parts, size_t count)
{
    return for_each_part(fd, parts, count, sys_write);
}

// Reads or writes somewhere else in the file, without moving there for good.
static int at_position(int fd, uintptr_t buffer, size_t size, int64_t position,
                       int (*function)(int fd, uintptr_t buffer, size_t size))
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    uint32_t before = file->position;
    int result = file_seek(file, position, SEEK_SET);
    if (result < 0)
        return result;
    result = function(fd, buffer, size);
    file->operations->seek(file, before);
    return result;
}

int sys_pread64(int fd, uintptr_t buffer, size_t size, int64_t position)
{
    return at_position(fd, buffer, size, position, sys_read);
}

int sys_pwrite64(int fd, uintptr_t buffer, size_t size, int64_t position)
{
    return at_position(fd, buffer, size, position, sys_write);
}

int sys_lseek(int fd, int offset, int from)
{
    struct file *file = get_file(fd);
    return file ? file_seek(file, offset, from) : -EBADF;
}

int sys_llseek(int fd, uint32_t high, uint32_t low, uintptr_t result, int from)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    int position = file_seek(file, (int64_t)((uint64_t)high << 32 | low), from);
    if (position < 0)
        return position;
    int64_t wide = position;
    return copy_to_program(result, &wide, sizeof wide);
}

// Descriptors

int sys_open(uintptr_t path_address, int flags)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;

    int fd = find_free_fd(0);
    if (fd < 0)
        return fd;
    error = file_open(path, flags, &current->files[fd]);
    if (error)
        return error;
    if ((flags & O_DIRECTORY) && !current->files[fd]->operations->read_directory) {
        sys_close(fd);
        return -ENOTDIR;
    }
    set_close_on_exec(fd, flags & O_CLOEXEC);
    return fd;
}

int add_file(struct file *file, bool close_on_exec)
{
    int fd = find_free_fd(0);
    if (fd < 0) {
        file_close(file);
        return fd;
    }
    current->files[fd] = file;
    set_close_on_exec(fd, close_on_exec);
    return fd;
}

int sys_close(int fd)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    current->files[fd] = NULL;
    file_close(file);
    return 0;
}

// Makes the lowest free descriptor, starting from this one, refer to the same file.
static int duplicate(int fd, int lowest, bool close_on_exec)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (lowest < 0 || lowest >= MAX_FDS)
        return -EINVAL;
    int new_fd = find_free_fd(lowest);
    if (new_fd < 0)
        return new_fd;
    file_share(file);
    current->files[new_fd] = file;
    set_close_on_exec(new_fd, close_on_exec);
    return new_fd;
}

int sys_dup(int fd)
{
    return duplicate(fd, 0, false);
}

int sys_dup2(int fd, int new_fd)
{
    if (fd == new_fd)
        return get_file(fd) ? fd : -EBADF;
    return sys_dup3(fd, new_fd, 0);
}

int sys_dup3(int fd, int new_fd, int flags)
{
    struct file *file = get_file(fd);
    if (fd == new_fd)
        return -EINVAL;
    if (!file || new_fd < 0 || new_fd >= MAX_FDS)
        return -EBADF;
    if (current->files[new_fd])
        sys_close(new_fd);
    file_share(file);
    current->files[new_fd] = file;
    set_close_on_exec(new_fd, flags & O_CLOEXEC);
    return new_fd;
}

int sys_pipe2(uintptr_t result, int flags)
{
    if (!user_can_access(result, 2 * sizeof(int), true))
        return -EFAULT;
    int read_fd = find_free_fd(0);
    int write_fd = read_fd < 0 ? read_fd : find_free_fd(read_fd + 1);
    if (write_fd < 0)
        return write_fd;

    int error = pipe_create(&current->files[read_fd], &current->files[write_fd],
                            flags & O_NONBLOCK);
    if (error) {
        current->files[read_fd] = current->files[write_fd] = NULL;
        return error;
    }
    set_close_on_exec(read_fd, flags & O_CLOEXEC);
    set_close_on_exec(write_fd, flags & O_CLOEXEC);
    int fds[2] = { read_fd, write_fd };
    return copy_to_program(result, fds, sizeof fds);
}

int sys_fcntl64(int fd, int command, int argument)
{
    const int changeable = O_APPEND | O_NONBLOCK;
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;

    switch (command) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        return duplicate(fd, argument, command == F_DUPFD_CLOEXEC);
    case F_GETFD:
        return current->close_on_exec & 1u << fd ? FD_CLOEXEC : 0;
    case F_SETFD:
        set_close_on_exec(fd, argument & FD_CLOEXEC);
        return 0;
    case F_GETFL:
        return file->flags & (O_ACCMODE | changeable);
    case F_SETFL:
        file->flags = (file->flags & ~changeable) | (argument & changeable);
        return 0;
    default:
        return -EINVAL;
    }
}

// What is particular to one kind of file. For us, that is only the terminal. The C library
// also uses this to find out whether something is a terminal.
int sys_ioctl(int fd, unsigned request, uintptr_t argument)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!file->operations->is_terminal)
        return -ENOTTY;

    int group = tty_get_foreground();
    unsigned columns, rows;
    screen_get_size(&columns, &rows); // both are 0 if there is no screen
    struct window_size size = { .rows = rows, .columns = columns };

    switch (request) {
    case TIOCGWINSZ:
        return copy_to_program(argument, &size, sizeof size);
    case TIOCGPGRP:
        return copy_to_program(argument, &group, sizeof group);
    case TIOCSPGRP:
        if (copy_from_program(&group, argument, sizeof group) < 0)
            return -EFAULT;
        tty_set_foreground(group);
        return 0;
    default:
        return -EINVAL;
    }
}

int sys_ftruncate64(int fd, int64_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if ((file->flags & O_ACCMODE) == O_RDONLY || !file->operations->resize || size < 0)
        return -EINVAL;
    return size > INT32_MAX ? -EFBIG : file->operations->resize(file, size);
}

int sys_fsync(int fd)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    return file->operations->sync ? file->operations->sync(file) : 0;
}

// Information about files

int sys_statx(int fd, uintptr_t path_address, int flags, uintptr_t result)
{
    char first;
    if (copy_from_program(&first, path_address, 1) < 0)
        return -EFAULT;

    struct file_info info;
    int error;
    if (first == '\0' && (flags & AT_EMPTY_PATH)) {
        struct file *file = get_file(fd);
        error = file ? file->operations->info(file, &info) : -EBADF;
    } else if (fd != AT_FDCWD && first != '/') {
        error = -ENOSYS; // relative to an open directory, whose path we don't know
    } else {
        char path[PATH_SIZE];
        error = get_path(path_address, path);
        if (!error)
            error = file_info(path, &info);
    }
    if (error)
        return error;

    struct statx statx = {
        .mask = STATX_BASIC_STATS,
        .block_size = 4096, // how much to read and write at once
        .link_count = 1,
        .mode = info.type | 0755, // everyone may do everything
        .size = info.size,
        .blocks = (info.size + 511) / 512,
    };
    return copy_to_program(result, &statx, sizeof statx);
}

// Everyone may do everything, so all that matters is whether the file exists.
int sys_access(uintptr_t path_address)
{
    char path[PATH_SIZE];
    struct file_info info;
    int error = get_path(path_address, path);
    return error ? error : file_info(path, &info);
}

// Returns where a symbolic link points. There are none, but programs ask, to find out
// whether something is one.
int sys_readlink(uintptr_t path)
{
    int error = sys_access(path);
    return error ? error : -EINVAL;
}

// Fills the buffer with as many entries as fit.
int sys_getdents64(int fd, uintptr_t buffer, size_t size)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!file->operations->read_directory)
        return -ENOTDIR;

    struct {
        struct directory_record record;
        char space[FILE_NAME_SIZE + 8]; // for the name, and to end at a multiple of 8
    } next;
    if (size < sizeof next)
        return -EINVAL;

    // Reading an entry also moves past it, so make sure that there is room for any entry
    // before reading it.
    size_t done = 0;
    while (size - done >= sizeof next) {
        struct directory_entry entry;
        int found = file->operations->read_directory(file, &entry);
        if (found < 0)
            return done ? (int)done : found;
        if (found == 0)
            break;

        size_t name_size = kstrlen(entry.name) + 1;
        memset(&next, 0, sizeof next);
        next.record.number = 1; // some programs skip entries that have the number 0
        next.record.position = file->position;
        next.record.size = (offsetof(struct directory_record, name) + name_size + 7) & ~7u;
        next.record.type = entry.type >> 12;
        memcpy(next.record.name, entry.name, name_size);
        if (copy_to_program(buffer + done, &next, next.record.size) < 0)
            return -EFAULT;
        done += next.record.size;
    }
    return done;
}

// Changing what is in directories

static int remove(uintptr_t path_address, bool is_directory)
{
    char path[PATH_SIZE];
    struct file_info info;
    int error = get_path(path_address, path);
    if (!error)
        error = file_info(path, &info);
    if (error)
        return error;
    if ((info.type == FILE_DIRECTORY) != is_directory)
        return is_directory ? -ENOTDIR : -EISDIR;
    return file_remove(path);
}

int sys_unlink(uintptr_t path)
{
    return remove(path, false);
}

int sys_rmdir(uintptr_t path)
{
    return remove(path, true);
}

int sys_mkdir(uintptr_t path_address)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    return error ? error : file_make_directory(path);
}

int sys_rename(uintptr_t from_address, uintptr_t to_address)
{
    char from[PATH_SIZE], to[PATH_SIZE];
    int error = get_path(from_address, from);
    if (!error)
        error = get_path(to_address, to);
    return error ? error : file_rename(from, to);
}

int sys_chdir(uintptr_t path_address)
{
    char path[PATH_SIZE];
    struct file_info info;
    int error = get_path(path_address, path);
    if (!error)
        error = file_info(path, &info);
    if (error)
        return error;
    if (info.type != FILE_DIRECTORY)
        return -ENOTDIR;
    kstrlcpy(current->directory, path, sizeof current->directory);
    return 0;
}

int sys_getcwd(uintptr_t buffer, size_t size)
{
    size_t length = kstrlen(current->directory) + 1;
    if (size < length)
        return -ERANGE;
    int error = copy_to_program(buffer, current->directory, length);
    return error ? error : (int)length;
}
