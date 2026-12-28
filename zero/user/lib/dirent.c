#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "user.h"

struct directory {
    int fd; // 0 means this one is free
    struct dirent entry;
};

static DIR directories[4]; // there is no malloc() yet

DIR *opendir(const char *path)
{
    DIR *directory = directories;
    while (directory < directories + 4 && directory->fd)
        directory++;
    if (directory == directories + 4) {
        errno = EMFILE;
        return NULL;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    directory->fd = fd;
    return directory;
}

struct dirent *readdir(DIR *directory)
{
    struct directory_entry entry;
    if (read_directory(directory->fd, &entry) != 1)
        return NULL;
    directory->entry.d_type = entry.type >> 12;
    memcpy(directory->entry.d_name, entry.name, sizeof entry.name);
    return &directory->entry;
}

int closedir(DIR *directory)
{
    int fd = directory->fd;
    directory->fd = 0;
    return close(fd);
}
