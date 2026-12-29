// The system calls that take more than a line, by topic. system_call() in syscall.c calls
// these with what the program put in its registers, and gives the program what they
// return: zero or more on success, or a negative error number.
//
// Every uintptr_t is an address in the program, which can be anything. See user_memory.h
// for how to use them.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "arch/trap.h"
#include "file.h"

// file_calls.c
struct file *get_file(int fd); // the file behind a descriptor of this process, or NULL
// Gives an open file a descriptor. If there is none left, it closes the file.
int add_file(struct file *file, bool close_on_exec);
int sys_sendto(int fd, uintptr_t buffer, size_t size, int flags);
int sys_recvfrom(int fd, uintptr_t buffer, size_t size, int flags);
int sys_read(int fd, uintptr_t buffer, size_t size);
int sys_write(int fd, uintptr_t buffer, size_t size);
int sys_readv(int fd, uintptr_t parts, size_t count);
int sys_writev(int fd, uintptr_t parts, size_t count);
int sys_pread64(int fd, uintptr_t buffer, size_t size, int64_t position);
int sys_pwrite64(int fd, uintptr_t buffer, size_t size, int64_t position);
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
int sys_ftruncate64(int fd, int64_t size);
int sys_fsync(int fd);
int sys_statx(int fd, uintptr_t path, int flags, uintptr_t result);
int sys_getdents64(int fd, uintptr_t buffer, size_t size);
int sys_unlink(uintptr_t path);
int sys_rmdir(uintptr_t path);
int sys_mkdir(uintptr_t path);
int sys_rename(uintptr_t from, uintptr_t to);
int sys_chdir(uintptr_t path);
int sys_getcwd(uintptr_t buffer, size_t size);
int sys_access(uintptr_t path);
int sys_readlink(uintptr_t path);

// poll.c
int sys_poll(uintptr_t requests, unsigned count, int milliseconds);
int sys_select(int count, uintptr_t readable, uintptr_t writable, uintptr_t unusual,
               uintptr_t time);
int sys_pselect6(int count, uintptr_t readable, uintptr_t writable, uintptr_t unusual,
                 uintptr_t time, uintptr_t set);

// socket.c
int sys_socket(int domain, int type);
int sys_socketpair(int domain, int type, uintptr_t result);
int sys_bind(int fd, uintptr_t address, size_t size);
int sys_listen(int fd);
int sys_connect(int fd, uintptr_t address, size_t size);
int sys_accept4(int fd, uintptr_t address, uintptr_t size_address, int flags);
int sys_shutdown(int fd, int how);

// memory_calls.c
int sys_brk(uintptr_t end);
int sys_mmap2(uintptr_t address, size_t size, unsigned protection, int flags, int fd,
              uint32_t first_page);
int sys_munmap(uintptr_t address, size_t size);
int sys_mprotect(uintptr_t address, size_t size, unsigned protection);
int sys_cacheflush(uintptr_t start, uintptr_t end, int flags);

// signals.c
void sys_sigreturn(struct trap_frame *frame);
int sys_rt_sigaction(int signal, uintptr_t new, uintptr_t old, size_t set_size);
int sys_rt_sigprocmask(int how, uintptr_t new, uintptr_t old, size_t set_size);
int sys_rt_sigpending(uintptr_t result, size_t set_size);
int sys_rt_sigsuspend(uintptr_t set, size_t set_size);
int sys_rt_sigtimedwait(uintptr_t set, uintptr_t info, uintptr_t time, size_t set_size);
int sys_pause(void);
int sys_tkill(int id, int signal);

// futex.c
int sys_futex(uintptr_t address, int operation, uint32_t value, uintptr_t time_or_count,
              uintptr_t other_address);
int futex_wake(uintptr_t address, int count); // returns how many threads it has woken

// time_calls.c

// Reads a struct time32 that says for how long to wait, and turns it into the time when
// that is over.
int get_end_time(uintptr_t address, uint64_t *end);
int sys_clock_gettime64(int clock, uintptr_t result);
int sys_clock_getres(int clock, uintptr_t result);
int sys_nanosleep(uintptr_t request, uintptr_t remaining);
int sys_clock_nanosleep(int clock, int flags, uintptr_t request, uintptr_t remaining);
int sys_clock_nanosleep_time64(int clock, int flags, uintptr_t request, uintptr_t remaining);
int sys_setitimer(int kind, uintptr_t new, uintptr_t old);
int sys_getitimer(int kind, uintptr_t result);
