// Reads tar archives. The build puts one inside the kernel, with the files that the
// RAM filesystem starts with. The format is about as simple as it gets: for each
// file, a 512-byte header, then its contents, padded to a multiple of 512.

#include "file.h"
#include "panic.h"

#define BLOCK_SIZE 512

struct tar_header {
    char name[100];
    char mode[8], owner[8], group[8];
    char size[12]; // in octal, as text
    char time[12];
    char checksum[8];
    char type; // '0' is a file and '5' a directory
    char unused[355];
};

static size_t parse_octal(const char *text)
{
    size_t value = 0;
    for (; *text >= '0' && *text <= '7'; text++)
        value = value * 8 + (*text - '0');
    return value;
}

void tar_unpack(const char *start, const char *end)
{
    for (const char *at = start; at + BLOCK_SIZE <= end && *at;) {
        const struct tar_header *header = (const struct tar_header *)at;
        size_t size = parse_octal(header->size);
        at += BLOCK_SIZE;

        char path[PATH_SIZE];
        int error = path_resolve("/", header->name, path);
        if (!error && header->type == '5') {
            error = file_make_directory(path);
        } else if (!error) {
            struct file *file;
            error = file_open(path, O_WRONLY | O_CREAT, &file);
            if (!error) {
                int written = file_write(file, at, size);
                if (written != (int)size)
                    error = written < 0 ? written : -1;
                file_close(file);
            }
        }
        if (error)
            panic("could not unpack %s: error %d", header->name, -error);

        at += (size + BLOCK_SIZE - 1) / BLOCK_SIZE * BLOCK_SIZE;
    }
}
