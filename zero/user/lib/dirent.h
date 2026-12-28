// Reading directories. newlib leaves this header to the operating system.
#pragma once

struct dirent {
    unsigned char d_type; // one of the DT_ values
    char d_name[256];
};

#define DT_CHR 2
#define DT_DIR 4
#define DT_REG 8

typedef struct directory DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *directory); // NULL at the end
int closedir(DIR *directory);
