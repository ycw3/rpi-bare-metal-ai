#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "syscalls.h"
#include "user.h"

// What the kernel puts in the buffer for each entry. See struct directory_record in
// linux.h.
struct record {
    uint64_t number;
    int64_t position;
    uint16_t size;
    uint8_t type;
    char name[];
};

struct directory {
    int fd;
    int used, length; // of the buffer
    char buffer[1024] __attribute__((aligned(8)));
    struct dirent entry;
};

DIR *opendir(const char *path)
{
    DIR *directory = calloc(1, sizeof *directory);
    if (!directory)
        return NULL;
    directory->fd = open(path, O_RDONLY);
    if (directory->fd < 0) {
        free(directory);
        return NULL;
    }
    return directory;
}

struct dirent *readdir(DIR *directory)
{
    if (directory->used == directory->length) {
        directory->used = 0;
        directory->length = raw_system_call(SYS_GETDENTS64, directory->fd,
                                            (int)directory->buffer,
                                            sizeof directory->buffer, 0, 0, 0);
        if (directory->length <= 0) {
            directory->length = 0;
            return NULL;
        }
    }
    struct record *record = (struct record *)(directory->buffer + directory->used);
    directory->used += record->size;
    directory->entry.d_type = record->type;
    strcpy(directory->entry.d_name, record->name);
    return &directory->entry;
}

int closedir(DIR *directory)
{
    int result = close(directory->fd);
    free(directory);
    return result;
}
