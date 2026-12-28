// The filesystem at /dev. Its files are devices: reading from /dev/console waits for
// the user to type a line, and writing to it prints.

#include "console.h"
#include "file.h"
#include "input.h"
#include "kerrno.h"
#include "kstring.h"
#include "screen.h"
#include "tty.h"

static int console_read(struct file *file, void *buffer, size_t size)
{
    (void)file;
    return tty_read(buffer, size);
}

static int console_poll(struct file *file)
{
    (void)file;
    return tty_poll();
}

static int console_control(struct file *file, unsigned request, uintptr_t argument)
{
    (void)file;
    return tty_control(request, argument);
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
    int (*open)(struct file *file); // for the ones that have to know
} devices[] = {
    {
        .name = "console",
        .operations = { .read = console_read, .write = console_write, .info = device_info,
                        .poll = console_poll, .control = console_control },
    },
    {
        .name = "null",
        .operations = { .read = null_read, .write = null_write, .info = device_info },
    },
    {
        .name = "input",
        .operations = { .read = input_read, .close = input_close, .poll = input_poll,
                        .info = device_info },
        .open = input_open,
    },
    {
        .name = "screen",
        .operations = { .control = screen_control, .page = screen_page, .close = screen_close,
                        .info = device_info, .is_uncached = true },
        .open = screen_open,
    },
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

static const struct device *find(const char *path)
{
    for (size_t i = 0; i < DEVICE_COUNT; i++) {
        if (kstrcmp(path + 1, devices[i].name) == 0)
            return &devices[i];
    }
    return NULL;
}

static int open(const char *path, int flags, struct file *file)
{
    if (kstrcmp(path, "/") == 0) {
        file->operations = &directory_operations;
        return (flags & O_ACCMODE) == O_RDONLY ? 0 : -EISDIR;
    }
    const struct device *device = find(path);
    if (!device)
        return -ENOENT;
    file->operations = &device->operations;
    return device->open ? device->open(file) : 0;
}

static int info(const char *path, struct file_info *info)
{
    if (kstrcmp(path, "/") == 0)
        return directory_info(NULL, info);
    const struct device *device = find(path);
    return device ? device->operations.info(NULL, info) : -ENOENT;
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
