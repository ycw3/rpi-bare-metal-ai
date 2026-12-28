// What this system offers programs beyond the standard headers.
#pragma once

#include <stdint.h>

#include "files.h"
#include "process_info.h"

// Time since power-on, in microseconds.
uint64_t uptime_us(void);

// Reads the next entry of an open directory. Returns 1, or 0 at the end. readdir() in
// dirent.h is the standard way to do this.
int read_directory(int fd, struct directory_entry *entry);

// Describes the process in this slot of the kernel's table. Returns 1, or 0 after the
// last slot.
int get_process_info(unsigned slot, struct process_info *info);

// How many 4 KB pages of memory are available.
int free_pages(void);

// Makes a system call without checking anything. The numbers are in syscalls.h.
int raw_system_call(int number, int a, int b, int c);

// Crashes the kernel on purpose, to test its crash reports. how is 1, 2 or 3.
void crash_kernel(int how);
