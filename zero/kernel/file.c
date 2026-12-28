#include "file.h"

#include "kerrno.h"
#include "kstring.h"

#define MAX_OPEN_FILES 256

static struct file files[MAX_OPEN_FILES];

// This is where the C library puts the files that shm_open() makes. They have no contents
// outside of memory, so they belong in the RAM filesystem, although /dev is another one.
#define MEMORY_PATH "/dev/shm"

// Which filesystem is where. The first match counts, so the root comes last.
static const struct mount {
    const char *path;
    const struct filesystem *filesystem;
} mounts[] = {
    { MEMORY_PATH, &ram_filesystem },
    { "/dev", &device_filesystem },
    { "/sd", &fat_filesystem },
    { "", &ram_filesystem },
};

void files_init(void)
{
    // Listing / shows what is in the RAM filesystem. It needs a directory for each of
    // the other filesystems, or they would be there but not show up. /dev/shm comes last,
    // because it is inside another one.
    for (const struct mount *mount = mounts + 1; mount->path[0]; mount++)
        ram_filesystem.make_directory(mount->path);
    ram_filesystem.make_directory(MEMORY_PATH);
}

// Finds the filesystem for a path, and the rest of the path inside it.
static const struct filesystem *find_filesystem(const char *path, const char **rest)
{
    const struct mount *mount = mounts;
    for (;; mount++) {
        size_t length = kstrlen(mount->path);
        if (memcmp(path, mount->path, length) == 0
            && (path[length] == '/' || path[length] == '\0')) {
            // The RAM filesystem has everything where it seems to be.
            *rest = mount->filesystem == &ram_filesystem ? path
                  : path[length] ? path + length : "/";
            return mount->filesystem;
        }
    }
}

struct file *file_new(const struct file_operations *operations, int flags, void *data)
{
    for (struct file *file = files; file < files + MAX_OPEN_FILES; file++) {
        if (file->users == 0) {
            *file = (struct file){
                .operations = operations, .users = 1, .flags = flags, .data = data,
            };
            return file;
        }
    }
    return NULL;
}

int file_open(const char *path, int flags, struct file **result)
{
    struct file *file = file_new(NULL, flags, NULL);
    if (!file)
        return -ENFILE;

    const char *rest;
    int error = find_filesystem(path, &rest)->open(rest, flags, file);
    if (error) {
        file->users = 0;
        return error;
    }
    *result = file;
    return 0;
}

int file_info(const char *path, struct file_info *info)
{
    const char *rest;
    return find_filesystem(path, &rest)->info(rest, info);
}

int file_remove(const char *path)
{
    const char *rest;
    return find_filesystem(path, &rest)->remove(rest);
}

int file_make_directory(const char *path)
{
    const char *rest;
    return find_filesystem(path, &rest)->make_directory(rest);
}

int file_rename(const char *from, const char *to)
{
    const char *from_rest, *to_rest;
    const struct filesystem *filesystem = find_filesystem(from, &from_rest);
    if (find_filesystem(to, &to_rest) != filesystem)
        return -EXDEV;
    return filesystem->rename(from_rest, to_rest);
}

void file_share(struct file *file)
{
    file->users++;
}

void file_close(struct file *file)
{
    if (file->users == 1 && file->operations->close)
        file->operations->close(file);
    file->users--;
}

int file_read(struct file *file, void *buffer, size_t size)
{
    if ((file->flags & O_ACCMODE) == O_WRONLY)
        return -EBADF;
    if (!file->operations->read)
        return file->operations->read_directory ? -EISDIR : -EINVAL;
    return file->operations->read(file, buffer, size);
}

int file_write(struct file *file, const void *buffer, size_t size)
{
    if ((file->flags & O_ACCMODE) == O_RDONLY)
        return -EBADF;
    if (!file->operations->write)
        return -EINVAL;
    return file->operations->write(file, buffer, size);
}

int file_seek(struct file *file, int64_t offset, int from)
{
    if (!file->operations->seek)
        return -ESPIPE;

    if (offset > INT32_MAX || offset < -INT32_MAX)
        return -EINVAL;
    int64_t position = offset;
    if (from == SEEK_CUR) {
        position += file->position;
    } else if (from == SEEK_END) {
        struct file_info info;
        int error = file->operations->info(file, &info);
        if (error)
            return error;
        position += info.size;
    } else if (from != SEEK_SET) {
        return -EINVAL;
    }

    if (position < 0 || position > INT32_MAX)
        return -EINVAL;
    int error = file->operations->seek(file, position);
    return error ? error : (int)position;
}
