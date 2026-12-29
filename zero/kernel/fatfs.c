// The filesystem on the SD card, at /sd. The FatFs library does the real work. This
// file connects it to our SD card driver on one side, and to our file interface on
// the other.

#include "third_party/fatfs/ff.h"

#include <stdbool.h>

#include "card_cache.h"
#include "file.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "third_party/fatfs/diskio.h"

// FatFs calls these five functions to use a disk.

DSTATUS disk_initialize(BYTE drive)
{
    (void)drive;
    card_cache_empty();
    return sdcard_init() ? 0 : STA_NOINIT;
}

DSTATUS disk_status(BYTE drive)
{
    (void)drive;
    return 0;
}

DRESULT disk_read(BYTE drive, BYTE *buffer, LBA_t block, UINT count)
{
    (void)drive;
    for (UINT i = 0; i < count; i++) {
        if (!card_cache_read(block + i, buffer + i * SDCARD_BLOCK_SIZE))
            return RES_ERROR;
    }
    return RES_OK;
}

DRESULT disk_write(BYTE drive, const BYTE *buffer, LBA_t block, UINT count)
{
    (void)drive;
    for (UINT i = 0; i < count; i++) {
        if (!card_cache_write(block + i, buffer + i * SDCARD_BLOCK_SIZE))
            return RES_ERROR;
    }
    return RES_OK;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *buffer)
{
    (void)drive, (void)buffer;
    // "Finish all writes" is easy: ours are finished before disk_write() returns.
    return command == CTRL_SYNC ? RES_OK : RES_PARERR;
}

static int error_number(FRESULT result)
{
    switch (result) {
    case FR_OK:                  return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:             return -ENOENT;
    case FR_INVALID_NAME:        return -EINVAL;
    case FR_DENIED:              return -EACCES;
    case FR_EXIST:               return -EEXIST;
    case FR_WRITE_PROTECTED:     return -EROFS;
    case FR_NOT_READY:
    case FR_NOT_ENABLED:
    case FR_NO_FILESYSTEM:       return -ENODEV;
    case FR_LOCKED:              return -EBUSY;
    case FR_TOO_MANY_OPEN_FILES: return -ENFILE;
    default:                     return -EIO;
    }
}

// FatFs keeps its own information about each open file or directory.
#define MAX_OPEN 16
static struct open_file {
    bool used;
    union {
        FIL file;
        DIR directory;
    };
} open_files[MAX_OPEN];

static struct open_file *find_unused(void)
{
    for (size_t i = 0; i < MAX_OPEN; i++) {
        if (!open_files[i].used)
            return &open_files[i];
    }
    return NULL;
}

// Open files

static int read(struct file *file, void *buffer, size_t size)
{
    FIL *fat_file = &((struct open_file *)file->data)->file;
    if (file->position >= f_size(fat_file))
        return 0;

    UINT count = 0;
    FRESULT result = f_lseek(fat_file, file->position);
    if (result == FR_OK)
        result = f_read(fat_file, buffer, size, &count);
    file->position += count;
    return result == FR_OK ? (int)count : error_number(result);
}

// If the program moved past the end of the file before writing, the part in between
// has to read as zeros. FatFs would leave whatever was on the card.
static FRESULT fill_gap(FIL *fat_file, uint32_t position)
{
    static const uint8_t zeros[SDCARD_BLOCK_SIZE];
    FRESULT result = f_lseek(fat_file, f_size(fat_file));
    while (result == FR_OK && f_size(fat_file) < position) {
        size_t left = position - f_size(fat_file);
        UINT wanted = left < sizeof zeros ? left : sizeof zeros;
        UINT count;
        result = f_write(fat_file, zeros, wanted, &count);
        if (result == FR_OK && count < wanted)
            return FR_DENIED; // the card is full
    }
    return result;
}

static int write(struct file *file, const void *buffer, size_t size)
{
    FIL *fat_file = &((struct open_file *)file->data)->file;
    if (file->flags & O_APPEND)
        file->position = f_size(fat_file);

    FRESULT result = FR_OK;
    if (file->position > f_size(fat_file))
        result = fill_gap(fat_file, file->position);
    if (result == FR_OK)
        result = f_lseek(fat_file, file->position);

    UINT count = 0;
    if (result == FR_OK)
        result = f_write(fat_file, buffer, size, &count);
    file->position += count;
    if (result != FR_OK)
        return error_number(result);
    return count == 0 && size > 0 ? -ENOSPC : (int)count;
}

static int seek(struct file *file, uint32_t position)
{
    file->position = position; // FatFs only moves there when it's needed
    return 0;
}

static int resize(struct file *file, uint32_t size)
{
    FIL *fat_file = &((struct open_file *)file->data)->file;
    if (size > f_size(fat_file))
        return error_number(fill_gap(fat_file, size));
    FRESULT result = f_lseek(fat_file, size);
    if (result == FR_OK)
        result = f_truncate(fat_file);
    return error_number(result);
}

static int sync(struct file *file)
{
    return error_number(f_sync(&((struct open_file *)file->data)->file));
}

static int open_file_info(struct file *file, struct file_info *info)
{
    FIL *fat_file = &((struct open_file *)file->data)->file;
    *info = (struct file_info){ .type = FILE_REGULAR, .size = f_size(fat_file) };
    return 0;
}

static void close_file(struct file *file)
{
    struct open_file *open = file->data;
    f_close(&open->file);
    open->used = false;
}

static const struct file_operations file_operations = {
    .read = read,
    .write = write,
    .info = open_file_info,
    .seek = seek,
    .resize = resize,
    .sync = sync,
    .close = close_file,
};

static int directory_info(struct file *file, struct file_info *info)
{
    (void)file;
    *info = (struct file_info){ .type = FILE_DIRECTORY };
    return 0;
}

static int read_directory(struct file *file, struct directory_entry *entry)
{
    static FILINFO found;
    FRESULT result = f_readdir(&((struct open_file *)file->data)->directory, &found);
    if (result != FR_OK)
        return error_number(result);
    if (found.fname[0] == '\0')
        return 0;
    entry->type = found.fattrib & AM_DIR ? FILE_DIRECTORY : FILE_REGULAR;
    kstrlcpy(entry->name, found.fname, sizeof entry->name);
    file->position++;
    return 1;
}

// FatFs can only go back to the start, so read everything before the new position again.
static int seek_directory(struct file *file, uint32_t position)
{
    FRESULT result = f_readdir(&((struct open_file *)file->data)->directory, NULL);
    if (result != FR_OK)
        return error_number(result);
    file->position = 0;
    while (file->position < position) {
        struct directory_entry skipped;
        int found = read_directory(file, &skipped);
        if (found != 1)
            return found;
    }
    return 0;
}

static void close_directory(struct file *file)
{
    struct open_file *open = file->data;
    f_closedir(&open->directory);
    open->used = false;
}

static const struct file_operations directory_operations = {
    .info = directory_info,
    .seek = seek_directory,
    .read_directory = read_directory,
    .close = close_directory,
};

// Paths

static int info(const char *path, struct file_info *info)
{
    if (kstrcmp(path, "/") == 0) { // f_stat() can't do this one
        *info = (struct file_info){ .type = FILE_DIRECTORY };
        return 0;
    }

    static FILINFO found;
    FRESULT result = f_stat(path, &found);
    if (result == FR_OK) {
        info->type = found.fattrib & AM_DIR ? FILE_DIRECTORY : FILE_REGULAR;
        info->size = found.fsize;
    }
    // Without a card, /sd is there but nothing is in it.
    int error = error_number(result);
    return error == -ENODEV ? -ENOENT : error;
}

static BYTE fatfs_mode(int flags)
{
    static const BYTE access[] = { FA_READ, FA_WRITE, FA_READ | FA_WRITE, 0 };
    BYTE mode = access[flags & O_ACCMODE];
    if (!(flags & O_CREAT))
        return mode | FA_OPEN_EXISTING;
    return mode | (flags & O_EXCL ? FA_CREATE_NEW : FA_OPEN_ALWAYS);
}

static int open(const char *path, int flags, struct file *file)
{
    struct open_file *open = find_unused();
    if (!open)
        return -ENFILE;

    struct file_info existing;
    FRESULT result;
    if (info(path, &existing) == 0 && existing.type == FILE_DIRECTORY) {
        if ((flags & O_ACCMODE) != O_RDONLY)
            return -EISDIR;
        result = f_opendir(&open->directory, path);
        file->operations = &directory_operations;
    } else {
        result = f_open(&open->file, path, fatfs_mode(flags));
        if (result == FR_OK && (flags & O_TRUNC) && (flags & O_ACCMODE) != O_RDONLY)
            result = f_truncate(&open->file);
        file->operations = &file_operations;
    }
    if (result != FR_OK)
        return error_number(result);
    open->used = true;
    file->data = open;
    return 0;
}

static int remove(const char *path)
{
    struct file_info existing;
    int error = info(path, &existing);
    if (error)
        return error;
    if (kstrcmp(path, "/") == 0)
        return -EBUSY;
    error = error_number(f_unlink(path));
    if (error == -EACCES && existing.type == FILE_DIRECTORY)
        return -ENOTEMPTY;
    return error;
}

static int make_directory(const char *path)
{
    return kstrcmp(path, "/") == 0 ? -EEXIST : error_number(f_mkdir(path));
}

static char lower_case(char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

// FAT doesn't tell upper and lower case apart, so /A/b is inside /a.
static bool is_inside(const char *directory, const char *path)
{
    while (*directory && lower_case(*directory) == lower_case(*path))
        directory++, path++;
    return *directory == '\0' && *path == '/';
}

static int rename(const char *from, const char *to)
{
    // FatFs doesn't check for this. The directory would disappear, along with everything
    // in it, but still take up space on the card.
    if (is_inside(from, to))
        return -EINVAL;

    FRESULT result = f_rename(from, to);
    if (result == FR_EXIST) { // POSIX says that this replaces the other file
        struct file_info source, target;
        int error = info(from, &source);
        if (!error)
            error = info(to, &target);
        if (error)
            return error;
        if (source.type != target.type)
            return target.type == FILE_DIRECTORY ? -EISDIR : -ENOTDIR;
        error = remove(to);
        if (error)
            return error;
        result = f_rename(from, to);
    }
    return error_number(result);
}

const struct filesystem fat_filesystem = {
    .open = open,
    .info = info,
    .remove = remove,
    .make_directory = make_directory,
    .rename = rename,
};

int fatfs_mount(void)
{
    static FATFS filesystem;
    return error_number(f_mount(&filesystem, "", 1));
}
