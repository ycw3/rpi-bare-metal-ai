// What this system offers programs beyond the standard headers.
#pragma once

#include <stdint.h>

#include "files.h"

// Time since power-on, in microseconds.
uint64_t uptime_us(void);

// Reads the next entry of an open directory. Returns 1, or 0 at the end. readdir() in
// dirent.h is the standard way to do this.
int read_directory(int fd, struct directory_entry *entry);

// Crashes the kernel on purpose, to test its crash reports. how is 1, 2 or 3.
void crash_kernel(int how);
