// Constants and structures for files, shared by the kernel and the programs. The
// constants have the same values as in newlib, the C library.
#pragma once

#include <stdint.h>

// Flags for SYS_OPEN. The first three are values of one two-bit field.
#ifndef O_RDONLY
#define O_RDONLY  0x0000
#define O_WRONLY  0x0001
#define O_RDWR    0x0002
#define O_ACCMODE 0x0003
#define O_APPEND  0x0008 // always write at the end
#define O_CREAT   0x0200 // create the file if it doesn't exist
#define O_TRUNC   0x0400 // throw away what was in it
#define O_EXCL    0x0800 // with O_CREAT: fail if it does exist
#endif

// Starting points for SYS_LSEEK.
#ifndef SEEK_SET
#define SEEK_SET 0 // the start of the file
#define SEEK_CUR 1 // the current position
#define SEEK_END 2 // the end of the file
#endif

#define FILE_PIPE      0010000
#define FILE_DEVICE    0020000
#define FILE_DIRECTORY 0040000
#define FILE_REGULAR   0100000

struct file_info {
    uint32_t type; // one of the above
    uint32_t size; // in bytes
};

#define FILE_NAME_SIZE 256 // including the \0 at the end

struct directory_entry {
    uint32_t type;
    char name[FILE_NAME_SIZE];
};
