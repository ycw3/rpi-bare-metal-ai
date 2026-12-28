// Processes: running programs, and switching between them.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/mmu.h"
#include "arch/trap.h"
#include "file.h"
#include "process_info.h"
#include "signals.h"

#define MAX_FDS 16

// A program's memory, from USER_START up: its code and variables, the heap, free space,
// what it got from mmap(), and its stack. The heap grows up and mmap() hands out memory
// from the top down, so they share the free space. Between mmap() and the stack is a gap,
// so that a program that uses too much stack is stopped instead of overwriting something.
#define USER_STACK_SIZE (64 * 1024)
#define MAPPINGS_END    (USER_END - USER_STACK_SIZE - 0x100000)

struct process {
    int pid;
    enum process_state state;
    char name[PROCESS_NAME_SIZE];
    struct process *parent;

    // Ctrl-C stops all processes in a group. A shell puts each command line in a
    // group of its own. The number is the pid of the first process in it.
    int group;

    uint32_t *page_table;
    uint32_t thread_pointer; // see sys_set_tls()
    uintptr_t heap_start, heap_end; // memory for malloc(), right after the program

    // Every process has a second stack, for when the kernel is working for it. This
    // is where that stack was when the CPU switched to another process.
    uint32_t *kernel_sp;

    const void *waiting_for; // see process_wait()
    uint64_t wake_at;        // or 0 if it waits for as long as it takes

    // Signals. The sets have one bit for each signal. See signals.c.
    bool is_protected;        // signals don't end it
    uint64_t pending_signals; // have arrived, but nothing has been done about them yet
    uint64_t blocked_signals; // have to wait, because the program wants them to
    uint64_t awaited_signals; // sys_rt_sigtimedwait() is waiting for these
    uint64_t blocked_before;  // what sys_rt_sigsuspend() has replaced for now...
    bool in_sigsuspend;       // ...if it has
    struct signal_action signal_actions[SIGNAL_COUNT];
    uint64_t alarm_at, alarm_interval; // when to send SIGALRM, or 0

    int wait_status; // once it has ended: why, in the format of waitpid()

    // A file descriptor is an index into this array. NULL means it's not in use.
    struct file *files[MAX_FDS];
    uint32_t close_on_exec; // one bit for each: close it in process_execute()
    char directory[PATH_SIZE]; // where relative paths start
};

// The process that is running. Never NULL: when there is nothing to do, this is the
// idle process.
extern struct process *current;

// The arguments and environment for a new program, collected in the page that will
// become the top of its stack.
#define MAX_ARGUMENTS 128
struct arguments {
    uint8_t *page;
    size_t start; // the strings go from here to the end of the page
    size_t count;
    uint32_t addresses[MAX_ARGUMENTS]; // where the program will see each string
};

bool arguments_init(struct arguments *arguments); // false if there is no memory
void arguments_free(struct arguments *arguments); // only if they won't be used
int arguments_add(struct arguments *arguments, const char *string);
int arguments_end_list(struct arguments *arguments); // adds the NULL

// Starts the first process, which becomes the ancestor of all others. Its input and
// output are the console.
int process_start_first(const char *path);

// Starts a process that runs a function in the kernel, which must never return. It has
// no program and can't be stopped.
void process_start_kernel(const char *name, void (*function)(void));

// Runs all processes. Whatever called this becomes the idle process.
_Noreturn void process_run(void);

// Makes a copy of the current process. Returns the copy's pid. The copy itself sees 0
// as the result of the same system call. It continues on the same stack, or on this one
// if that isn't 0.
int process_fork(const struct trap_frame *frame, uint32_t stack);

// Replaces the current process's program. The arguments are two lists: argv and the
// environment. They are used up unless there is an error.
int process_execute(const char *path, struct arguments *arguments, struct trap_frame *frame);

// Ends the current process. The status is in the format of waitpid(): an exit code
// shifted left by 8, or the number of the signal that ended it.
_Noreturn void process_end(int wait_status);

// Waits until a child has ended. pid says which, as for waitpid(). Returns its pid,
// or 0 if none has ended yet and dont_wait is set.
int process_wait_for_child(int pid, int *wait_status, bool dont_wait);

// Sends a signal to a process, or to a group if pid is negative. Returns how many
// processes don't ignore it, or a negative error number. May be called from an interrupt.
int process_signal(int pid, int signal);

// For both, a pid of 0 means the current process.
int process_set_group(int pid, int group);
int process_get_group(int pid);

// Fills in what is in this slot of the process table. Returns false after the last.
bool process_get_info(unsigned slot, struct process_info *info);

// Waiting. An "event" is any address that both sides agree on; it's only used for
// comparing. Waking up doesn't mean that the event is still true, since another
// process may have got there first, so always wait in a loop.
//
// This returns false if there is a signal, which may even end the process. Then clean up
// and return from the system call, so that the program can deal with it.
//
//     while (nothing_to_read) {
//         if (!process_wait(&buffer))
//             return -ERESTART;
//     }
//
// If the event comes from an interrupt, keep interrupts blocked from before the check
// until after the loop. Otherwise it could happen just before the wait.
bool process_wait(const void *event);
void process_wake(const void *event); // may be called from an interrupt

// The same, but also stops waiting when timer_us() reaches this time.
bool process_wait_until(const void *event, uint64_t time_us);

// Called for each timer tick, from the interrupt.
void process_tick(void);

// Called on the way back to a program, with interrupts blocked. Lets another process run
// if this one has had its turn.
void process_before_resuming(void);

// Waits until timer_us() reaches this time. Returns -EINTR if a signal arrives first.
int process_sleep_until(uint64_t time_us);

// The same for a number of milliseconds. This one also works while the kernel starts,
// when there is no other process to switch to.
void process_sleep_ms(uint32_t milliseconds);
