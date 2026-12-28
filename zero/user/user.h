// What this system offers programs beyond the standard headers.
#pragma once

#include <unistd.h>

#include "process_info.h"
#include "syscalls.h"

// Describes the process in this slot of the kernel's table. Returns 1, or 0 after the
// last slot.
static inline int get_process_info(unsigned slot, struct process_info *info)
{
    return syscall(SYS_PROCESS_INFO, slot, info);
}

// How many 4 KB pages of memory are available.
static inline int free_pages(void)
{
    return syscall(SYS_FREE_PAGES);
}

// Crashes the kernel on purpose, to test its crash reports. how is 1, 2 or 3.
static inline void crash_kernel(int how)
{
    syscall(SYS_CRASH, how);
}
