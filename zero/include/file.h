// Open files, and the filesystems they come from.
//
// To a program, a file is a number that it can read from and write to. Behind the
// number is a struct file, and behind that is something that provides the data: a
// file in memory, a terminal, and so on. Each of those is a set of functions that
// follow the same interface, so the rest of the kernel doesn't need to know which one
// it is dealing with.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "linux.h"

#define PATH_SIZE      256 // including the \0 at the end
#define FILE_NAME_SIZE 256

struct file_info {
    uint32_t type; // one of the FILE_ constants in linux.h
    uint32_t size; // in bytes
};

struct directory_entry {
    uint32_t type;
    char name[FILE_NAME_SIZE];
};

struct file;

// What can be done with an open file. These return a negative error number if
// something goes wrong. A missing function means that it can't be done.
struct file_operations {
    // Return how many bytes were read or written. Reading returns 0 at the end.
    int (*read)(struct file *file, void *buffer, size_t size);
    int (*write)(struct file *file, const void *buffer, size_t size);
    int (*info)(struct file *file, struct file_info *info);
    // Moves to this position. It may be past the end. In a directory, it is a number of
    // entries.
    int (*seek)(struct file *file, uint32_t position);
    // What can be done without having to wait: POLLIN, POLLOUT and so on. Missing means
    // that it never has to wait.
    int (*poll)(struct file *file);
    // Reads the next entry. Returns 1, or 0 if there are no more.
    int (*read_directory)(struct file *file, struct directory_entry *entry);
    // Returns the page of memory that holds this part of the file, so that programs can
    // use it directly, or NULL if there is no such part.
    void *(*page)(struct file *file, uint32_t number);
    // Cuts off the end of the file, or adds zeros.
    int (*resize)(struct file *file, uint32_t size);
    // Makes sure that everything written so far survives turning off the power.
    int (*sync)(struct file *file);
    // What is particular to this kind of file. argument usually is an address in the
    // program. See ioctl().
    int (*control)(struct file *file, unsigned request, uintptr_t argument);
    void (*close)(struct file *file);
    bool is_uncached; // its pages are read by a device, which can't see the CPU's cache
};

struct file {
    const struct file_operations *operations;
    int users;         // how many file descriptors refer to it
    int flags;         // how it was opened
    uint32_t position; // where the next read or write happens
    void *data;        // for the filesystem to use
};

// A filesystem. The paths start at its own root, so the filesystem at /sd sees
// /sd/notes/a.txt as /notes/a.txt.
struct filesystem {
    // Fills in the file's operations, and its data if needed.
    int (*open)(const char *path, int flags, struct file *file);
    int (*info)(const char *path, struct file_info *info);
    int (*remove)(const char *path); // a file or an empty directory
    int (*make_directory)(const char *path);
    int (*rename)(const char *from, const char *to);
};

extern const struct filesystem ram_filesystem;
extern const struct filesystem device_filesystem;
extern const struct filesystem fat_filesystem;

// Looks for an SD card with a FAT filesystem. Without one, /sd is there, but
// can't be used.
int fatfs_mount(void);

// Prepares the root directory. Call this before using any files.
void files_init(void);

// Turns a path into its simplest absolute form: "../b/./c" in the directory "/a/d"
// becomes "/a/b/c". result has room for PATH_SIZE bytes.
int path_resolve(const char *directory, const char *path, char *result);

// These take absolute paths from path_resolve().
int file_open(const char *path, int flags, struct file **result);
int file_info(const char *path, struct file_info *info);
int file_remove(const char *path);
int file_make_directory(const char *path);
int file_rename(const char *from, const char *to);

// Makes an open file that has no path. Returns NULL if too many files are open.
struct file *file_new(const struct file_operations *operations, int flags, void *data);

void file_share(struct file *file); // one more descriptor refers to it
void file_close(struct file *file); // one fewer; really closes it after the last
int file_read(struct file *file, void *buffer, size_t size);
int file_write(struct file *file, const void *buffer, size_t size);
int file_seek(struct file *file, int64_t offset, int from);

// Creates the files and directories in a tar archive.
void tar_unpack(const char *start, const char *end);
