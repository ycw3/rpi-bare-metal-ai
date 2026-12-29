// Creates and reads SD card images, using the same FatFs library as the kernel. This
// runs on your computer.
//
//   make_card create <image> <name on the card>=<file> ...
//   make_card add <image> <name on the card>=<file> ...
//   make_card print <image> <name on the card>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/fatfs/ff.h"
#include "third_party/fatfs/diskio.h"

#define BLOCK_SIZE  512
#define BLOCK_COUNT (64 * 1024 * 1024 / BLOCK_SIZE) // QEMU wants a power of two

static FILE *image;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "make_card: %s failed\n", what);
        exit(1);
    }
}

DSTATUS disk_initialize(BYTE drive) { (void)drive; return 0; }
DSTATUS disk_status(BYTE drive) { (void)drive; return 0; }

DRESULT disk_read(BYTE drive, BYTE *buffer, LBA_t block, UINT count)
{
    (void)drive;
    fseek(image, (long)block * BLOCK_SIZE, SEEK_SET);
    return fread(buffer, BLOCK_SIZE, count, image) == count ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE drive, const BYTE *buffer, LBA_t block, UINT count)
{
    (void)drive;
    fseek(image, (long)block * BLOCK_SIZE, SEEK_SET);
    return fwrite(buffer, BLOCK_SIZE, count, image) == count ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *buffer)
{
    (void)drive;
    if (command == GET_SECTOR_COUNT)
        *(LBA_t *)buffer = BLOCK_COUNT;
    else if (command == GET_BLOCK_SIZE)
        *(DWORD *)buffer = 1;
    return RES_OK;
}

static void add_file(char *item)
{
    char *path = strchr(item, '=');
    check(path != NULL, "finding = in the arguments");
    *path++ = '\0';

    for (char *slash = strchr(item, '/'); slash; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        FRESULT result = f_mkdir(item);
        check(result == FR_OK || result == FR_EXIST, item);
        *slash = '/';
    }

    FILE *from = fopen(path, "rb");
    check(from != NULL, path);
    FIL to;
    check(f_open(&to, item, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, item);
    char buffer[4096];
    size_t size;
    while ((size = fread(buffer, 1, sizeof buffer, from)) > 0) {
        UINT written;
        check(f_write(&to, buffer, size, &written) == FR_OK && written == size, item);
    }
    check(f_close(&to) == FR_OK, item);
    fclose(from);
}

static void print_file(const char *name)
{
    FIL file;
    check(f_open(&file, name, FA_READ) == FR_OK, name);
    char buffer[4096];
    UINT size;
    while (f_read(&file, buffer, sizeof buffer, &size) == FR_OK && size > 0)
        fwrite(buffer, 1, size, stdout);
}

int main(int argc, char **argv)
{
    check(argc >= 3, "reading the arguments");
    int create = strcmp(argv[1], "create") == 0;
    int add = strcmp(argv[1], "add") == 0;
    image = fopen(argv[2], create ? "wb+" : add ? "rb+" : "rb");
    check(image != NULL, argv[2]);

    if (create) {
        // Writing only the last byte leaves the rest of the file empty, so it takes
        // up hardly any space.
        fseek(image, (long)BLOCK_COUNT * BLOCK_SIZE - 1, SEEK_SET);
        fputc(0, image);
        static BYTE work[64 * BLOCK_SIZE];
        MKFS_PARM options = { .fmt = FM_FAT32 };
        check(f_mkfs("", &options, work, sizeof work) == FR_OK, "formatting");
    }

    static FATFS filesystem;
    check(f_mount(&filesystem, "", 1) == FR_OK, "mounting");
    for (int i = 3; i < argc; i++) {
        if (create || add)
            add_file(argv[i]);
        else
            print_file(argv[i]);
    }
    return fclose(image) == 0 ? 0 : 1;
}
