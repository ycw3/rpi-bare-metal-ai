// Reading directories. newlib leaves this header to the operating system.
#pragma once

#include "files.h"

struct dirent {
    unsigned char d_type; // one of the DT_ values
    char d_name[FILE_NAME_SIZE];
};

#define DT_CHR (FILE_DEVICE >> 12)
#define DT_DIR (FILE_DIRECTORY >> 12)
#define DT_REG (FILE_REGULAR >> 12)

typedef struct directory DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *directory); // NULL at the end
int closedir(DIR *directory);
