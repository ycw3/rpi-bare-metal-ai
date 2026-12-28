#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "user.h"

struct directory {
    int fd;
    struct dirent entry;
};

DIR *opendir(const char *path)
{
    DIR *directory = malloc(sizeof *directory);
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
    struct directory_entry entry;
    if (read_directory(directory->fd, &entry) != 1)
        return NULL;
    directory->entry.d_type = entry.type >> 12;
    strcpy(directory->entry.d_name, entry.name);
    return &directory->entry;
}

int closedir(DIR *directory)
{
    int result = close(directory->fd);
    free(directory);
    return result;
}
