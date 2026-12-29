// The constants and structures that programs and the kernel exchange. They have to be
// exactly as in Linux on 32-bit ARM, down to the last byte, because that is what the C
// library expects. Only the names are ours.
//
// The rest of that interface is in syscalls.h, signals.h and kerrno.h.
#pragma once

#include <stdint.h>

// Flags for opening files. The first three are values of one two-bit field.
#define O_RDONLY    0x0000
#define O_WRONLY    0x0001
#define O_RDWR      0x0002
#define O_ACCMODE   0x0003
#define O_CREAT     0x0040 // create the file if it doesn't exist
#define O_EXCL      0x0080 // with O_CREAT: fail if it does exist
#define O_TRUNC     0x0200 // throw away what was in it
#define O_APPEND    0x0400 // always write at the end
#define O_NONBLOCK  0x0800 // fail with EAGAIN instead of waiting
#define O_DIRECTORY 0x4000 // fail if it isn't a directory
#define O_CLOEXEC   0x80000 // close it when the process starts another program

// Starting points for moving around in a file.
#define SEEK_SET 0 // the start of the file
#define SEEK_CUR 1 // the current position
#define SEEK_END 2 // the end of the file

// The type of a file, in the upper bits of its mode.
#define FILE_PIPE      0010000
#define FILE_DEVICE    0020000
#define FILE_DIRECTORY 0040000
#define FILE_REGULAR   0100000
#define FILE_SOCKET    0140000

struct time32 { // struct timespec, in system calls from before 2038 was a worry
    int32_t seconds, nanoseconds;
};

struct time64 {
    int64_t seconds, nanoseconds;
};

// For statx(). Programs see it as struct stat.
struct statx {
    uint32_t mask; // which of the fields below are filled in
    uint32_t block_size;
    uint64_t attributes;
    uint32_t link_count, user, group;
    uint16_t mode, unused;
    uint64_t number, size, blocks, attributes_mask;
    struct {
        int64_t seconds;
        uint32_t nanoseconds, unused;
    } accessed, created, changed, modified;
    uint32_t device_major, device_minor, filesystem_major, filesystem_minor;
    uint64_t reserved[14];
};

#define STATX_BASIC_STATS 0x7FF

#define AT_FDCWD      (-100) // instead of a descriptor: start in the current directory
#define AT_EMPTY_PATH 0x1000 // the path is empty: it's about the descriptor itself

// For getdents64(). The next entry comes right after the \0 of the name, at a multiple
// of 8.
struct directory_record {
    uint64_t number;
    int64_t position; // of the next entry
    uint16_t size;    // from the start of this entry to the next one
    uint8_t type;     // the file type, shifted right by 12
    char name[];
};

// For readv() and writev(), which read and write several buffers in one go.
struct buffer_part {
    uint32_t address, size;
};

#define MAX_BUFFER_PARTS 1024

// For mmap2() and mprotect(). The first three are MAP_READ, MAP_WRITE and MAP_EXECUTE in
// arch/mmu.h.
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define PROT_ALL   7

#define MAP_SHARED    0x01 // other processes see the changes, and so does the file
#define MAP_PRIVATE   0x02 // nobody else does
#define MAP_FIXED     0x10 // at exactly this address
#define MAP_ANONYMOUS 0x20 // not from a file: empty

// For poll().
struct poll_request {
    int32_t fd;     // negative ones are skipped
    int16_t wanted; // what the program is waiting for
    int16_t found;  // what has happened
};

#define POLLIN   0x01 // there is something to read
#define POLLOUT  0x04 // there is room to write
#define POLLERR  0x08 // nobody reads what would be written
#define POLLHUP  0x10 // nobody will write any more
#define POLLNVAL 0x20 // not an open file

// For sockets. The type can also contain O_NONBLOCK and O_CLOEXEC.
#define AF_UNIX     1 // between programs on the same computer
#define SOCK_STREAM 1

#define SOCKET_NAME_SIZE 108
struct socket_address {
    uint16_t family;
    char name[SOCKET_NAME_SIZE];
};

#define MSG_DONTWAIT 0x0040
#define MSG_NOSIGNAL 0x4000 // no SIGPIPE if nobody reads this

#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2

// Commands for fcntl().
#define F_DUPFD         0
#define F_GETFD         1
#define F_SETFD         2
#define F_GETFL         3
#define F_SETFL         4
#define F_DUPFD_CLOEXEC 1030

#define FD_CLOEXEC 1

// How a terminal behaves: struct termios. There are many more settings, but most are for
// machines that are connected with a cable, or for paper.
struct terminal_settings {
    uint32_t input, output, control, local; // one bit for each setting
    uint8_t unused;
    uint8_t special[19]; // characters that do something, and two numbers
};

#define ICRNL  0x0100 // in input: the Enter key means \n
#define ISIG   0x0001 // in local: Ctrl-C stops the program
#define ICANON 0x0002 // the user edits a line, and the program gets it when it's complete
#define ECHO   0x0008 // what is typed shows up

// The two numbers are for when ICANON is off: how many characters a program wants at least, and
// how long to wait if it's 0, in tenths of a second.
#define VTIME 5
#define VMIN  6

// Requests for ioctl(), all about terminals.
#define TCGETS     0x5401 // (struct terminal_settings *settings)
#define TCSETS     0x5402 // (const struct terminal_settings *settings) right away,
#define TCSETSW    0x5403 // after everything has been shown, which is the same here,
#define TCSETSF    0x5404 // and also forgets what has been typed but not read
#define TCFLSH     0x540B // (which) forgets what has been typed
#define TIOCSCTTY  0x540E // () the process belongs to this terminal from now on
#define TIOCGPGRP  0x540F // (int *group) which processes Ctrl-C stops
#define TIOCSPGRP  0x5410 // (const int *group)
#define TIOCGWINSZ 0x5413 // (struct window_size *size)
#define TIOCSWINSZ 0x5414 // (const struct window_size *size)
#define TIOCGPTN   0x80045430 // (int *number) for pseudo terminals
#define TIOCSPTLCK 0x40045431 // (const int *lock)

struct window_size {
    uint16_t rows, columns, width, height;
};

#define CLOCK_REALTIME    0
#define CLOCK_MONOTONIC   1
#define CLOCK_PROCESS_CPU 2 // for how long this process has kept the CPU busy
#define CLOCK_THREAD_CPU  3 // the same for this thread

#define TIMER_ABSTIME 1 // sleep until this time, instead of for this long

// For uname().
#define SYSTEM_NAME_SIZE 65
struct system_name {
    char system[SYSTEM_NAME_SIZE], computer[SYSTEM_NAME_SIZE], release[SYSTEM_NAME_SIZE],
         version[SYSTEM_NAME_SIZE], cpu[SYSTEM_NAME_SIZE], domain[SYSTEM_NAME_SIZE];
};

#define WNOHANG 1 // for wait4(): don't wait

// For clone(): what the new process shares with this one. With all of these, it is a thread.
#define CLONE_VM      0x00000100 // the memory
#define CLONE_FS      0x00000200 // the current directory
#define CLONE_FILES   0x00000400 // the file descriptors
#define CLONE_SIGHAND 0x00000800 // the functions for signals
#define CLONE_THREAD  0x00010000 // the number that getpid() returns
#define CLONE_ALL     (CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD)
// What to do besides.
#define CLONE_SETTLS         0x00080000 // set its thread pointer
#define CLONE_PARENT_SETTID  0x00100000 // store its number
#define CLONE_CHILD_CLEARTID 0x00200000 // see clear_at_end in thread.h

// Operations for futex().
#define FUTEX_WAIT    0
#define FUTEX_WAKE    1
#define FUTEX_REQUEUE 3
#define FUTEX_PRIVATE 128 // all of the threads are in the same process

// For sigaction(). SIG_DFL and SIG_IGN can take the place of a function.
struct signal_action {
    uint32_t handler; // the function in the program
    uint32_t flags;
    uint32_t restorer; // what it returns to
    uint64_t mask __attribute__((packed)); // which other signals have to wait meanwhile
};

#define SIG_DFL 0 // the usual effect
#define SIG_IGN 1 // none

#define SA_RESTART   0x10000000 // afterwards, continue the system call that was interrupted
#define SA_NODEFER   0x40000000 // don't block the signal itself meanwhile
#define SA_RESETHAND 0x80000000 // only once

// For sigprocmask().
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

// What a function for a signal gets as its second argument, siginfo_t...
struct signal_info {
    int32_t signal, error, reason;
    uint32_t address; // for the signals that are about one
    uint32_t unused[28];
};

#define ILL_ILLOPC  1 // reasons for SIGILL,
#define BUS_ADRALN  1 // SIGBUS
#define SEGV_MAPERR 1 // and SIGSEGV: nothing is there,
#define SEGV_ACCERR 2 // or it isn't allowed

// The registers of the floating-point unit, as part of the next structure. There is room for
// 32, but this CPU has only half of them.
struct signal_floats {
    uint32_t kind, size;
    uint64_t registers[32];
    uint32_t status, unused[4];
};

#define SIGNAL_FLOATS_KIND 0x56465001

// ...and as its third, ucontext_t.
struct signal_context {
    uint32_t flags, next, stack[3];
    uint32_t trap, error, old_mask;
    uint32_t r[13], sp, lr, pc, cpsr;
    uint32_t fault_address;
    uint64_t blocked;
    uint32_t unused[30];
    struct signal_floats floats;
    uint64_t unused_too[28];
};

// For setitimer(). An alarm goes off after the time in value, and then again and again if
// interval isn't 0.
struct alarm_time {
    int32_t interval_seconds, interval_microseconds, value_seconds, value_microseconds;
};

#define ITIMER_REAL 0

// What a new program finds on its stack, after its arguments and environment: a list of
// numbers, each followed by a value. It ends with FACT_END.
#define FACT_END          0
#define FACT_HEADERS      3  // where the program's list of segments is in memory
#define FACT_HEADER_SIZE  4  // the size of each entry in that list
#define FACT_HEADER_COUNT 5
#define FACT_PAGE_SIZE    6
#define FACT_PLATFORM     15 // a string that names the CPU's architecture
#define FACT_FEATURES     16 // what the CPU can do, one bit for each thing
#define FACT_RANDOM       25 // the address of 16 random bytes

#define FEATURE_FLOATS         (1u << 6)  // it has a floating-point unit
#define FEATURE_THREAD_POINTER (1u << 15) // it has a register for the thread pointer
