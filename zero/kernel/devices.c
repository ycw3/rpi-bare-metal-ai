// The filesystem at /dev. Its files are devices: reading from /dev/console waits for
// the user to type a line, and writing to it prints.

#include "console.h"
#include "file.h"
#include "kerrno.h"
#include "kstring.h"
#include "tty.h"

static int console_read(struct file *file, void *buffer, size_t size)
{
    (void)file;
    return tty_read(buffer, size);
}

static int console_write(struct file *file, const void *buffer, size_t size)
{
    (void)file;
    for (size_t i = 0; i < size; i++)
        console_putc(((const char *)buffer)[i]);
    return size;
}

// /dev/null is empty, and forgets whatever is written to it.
static int null_read(struct file *file, void *buffer, size_t size)
{
    (void)file, (void)buffer, (void)size;
    return 0;
}

static int null_write(struct file *file, const void *buffer, size_t size)
{
    (void)file, (void)buffer;
    return size;
}

static int device_info(struct file *file, struct file_info *info)
{
    (void)file;
    *info = (struct file_info){ .type = FILE_DEVICE };
    return 0;
}

static const struct device {
    const char *name;
    struct file_operations operations;
} devices[] = {
    { "console", { .read = console_read, .write = console_write, .info = device_info,
                   .is_terminal = true } },
    { "null", { .read = null_read, .write = null_write, .info = device_info } },
};
#define DEVICE_COUNT (sizeof devices / sizeof devices[0])

static int directory_info(struct file *file, struct file_info *info)
{
    (void)file;
    *info = (struct file_info){ .type = FILE_DIRECTORY };
    return 0;
}

static int directory_read(struct file *file, struct directory_entry *entry)
{
    if (file->position >= DEVICE_COUNT)
        return 0;
    entry->type = FILE_DEVICE;
    kstrlcpy(entry->name, devices[file->position].name, sizeof entry->name);
    file->position++;
    return 1;
}

static int directory_seek(struct file *file, uint32_t position)
{
    file->position = position;
    return 0;
}

static const struct file_operations directory_operations = {
    .info = directory_info,
    .seek = directory_seek,
    .read_directory = directory_read,
};

static const struct file_operations *find(const char *path)
{
    if (kstrcmp(path, "/") == 0)
        return &directory_operations;
    for (size_t i = 0; i < DEVICE_COUNT; i++) {
        if (kstrcmp(path + 1, devices[i].name) == 0)
            return &devices[i].operations;
    }
    return NULL;
}

static int open(const char *path, int flags, struct file *file)
{
    file->operations = find(path);
    if (!file->operations)
        return -ENOENT;
    if (file->operations == &directory_operations && (flags & O_ACCMODE) != O_RDONLY)
        return -EISDIR;
    return 0;
}

static int info(const char *path, struct file_info *info)
{
    const struct file_operations *operations = find(path);
    return operations ? operations->info(NULL, info) : -ENOENT;
}

static int not_allowed(const char *path)
{
    (void)path;
    return -EROFS;
}

static int rename_not_allowed(const char *from, const char *to)
{
    (void)from, (void)to;
    return -EROFS;
}

const struct filesystem device_filesystem = {
    .open = open,
    .info = info,
    .remove = not_allowed,
    .make_directory = not_allowed,
    .rename = rename_not_allowed,
};
