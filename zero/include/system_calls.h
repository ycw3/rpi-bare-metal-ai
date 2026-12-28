// The system calls that take more than a line, by topic. system_call() in syscall.c calls
// these with what the program put in its registers, and gives the program what they
// return: zero or more on success, or a negative error number.
//
// Every uintptr_t is an address in the program, which can be anything. See user_memory.h
// for how to use them.
#pragma once

#include <stddef.h>
#include <stdint.h>

// file_calls.c
int sys_read(int fd, uintptr_t buffer, size_t size);
int sys_write(int fd, uintptr_t buffer, size_t size);
int sys_readv(int fd, uintptr_t parts, size_t count);
int sys_writev(int fd, uintptr_t parts, size_t count);
int sys_lseek(int fd, int offset, int from);
int sys_llseek(int fd, uint32_t high, uint32_t low, uintptr_t result, int from);
int sys_open(uintptr_t path, int flags);
int sys_close(int fd);
int sys_dup(int fd);
int sys_dup2(int fd, int new_fd);
int sys_dup3(int fd, int new_fd, int flags);
int sys_pipe2(uintptr_t result, int flags);
int sys_fcntl64(int fd, int command, int argument);
int sys_ioctl(int fd, unsigned request, uintptr_t argument);
int sys_statx(int fd, uintptr_t path, int flags, uintptr_t result);
int sys_getdents64(int fd, uintptr_t buffer, size_t size);
int sys_unlink(uintptr_t path);
int sys_rmdir(uintptr_t path);
int sys_mkdir(uintptr_t path);
int sys_rename(uintptr_t from, uintptr_t to);
int sys_chdir(uintptr_t path);
int sys_getcwd(uintptr_t buffer, size_t size);

// time_calls.c
int sys_clock_gettime64(int clock, uintptr_t result);
int sys_nanosleep(uintptr_t request);
