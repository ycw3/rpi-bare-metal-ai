// Processes: running programs, with their memory and files. What the CPU does with them,
// and when, is in thread.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/mmu.h"
#include "arch/trap.h"
#include "file.h"
#include "process_info.h"
#include "signals.h"
#include "thread.h"

#define MAX_FDS 32

// A program's memory, from USER_START up: its code and variables, the heap, free space,
// what it got from mmap(), and its stack. The heap grows up and mmap() hands out memory
// from the top down, so they share the free space. Between mmap() and the stack is a gap,
// so that a program that uses too much stack is stopped instead of overwriting something.
//
// This is how large the stack can get. It starts with a single page, and gets the others when
// the program uses them.
#define USER_STACK_SIZE (8 * 1024 * 1024)
#define MAPPINGS_END    (USER_END - USER_STACK_SIZE - 0x100000)

struct process {
    int pid;
    enum process_state state; // never PROCESS_WAITING, which is only for process_info
    char name[PROCESS_NAME_SIZE];
    struct process *parent;

    // Ctrl-C stops all processes in a group. A shell puts each command line in a
    // group of its own. The number is the pid of the first process in it.
    int group;

    uint32_t *page_table;
    uintptr_t heap_start, heap_end; // memory for malloc(), right after the program

    // The only thread that will be left soon, because it is ending the process or starting
    // another program. All others have to end. Usually NULL.
    struct thread *survivor;

    // Signals. Each thread has some more about them.
    bool is_protected;        // signals don't end it
    uint64_t pending_signals; // have arrived, but no thread has dealt with them yet
    struct signal_action signal_actions[SIGNAL_COUNT];
    uint64_t alarm_at, alarm_interval; // when to send SIGALRM, or 0

    uint64_t cpu_time; // of all its threads together. See thread_count_time()

    int wait_status; // once it has ended: why, in the format of waitpid()

    // A file descriptor is an index into this array. NULL means it's not in use.
    struct file *files[MAX_FDS];
    uint32_t close_on_exec; // one bit for each: close it in process_execute()
    char directory[PATH_SIZE]; // where relative paths start
};

// The process that current_thread belongs to. Never NULL.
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

// Gives the current program the page of its stack that this address is in. Returns false if
// the address isn't in the stack, or it already has that page, or there is no memory left.
bool process_grow_stack(uintptr_t address);

// Starts a process that runs a function in the kernel, which must never return. It has
// no program and can't be stopped.
void process_start_kernel(const char *name, void (*function)(void));

// Makes a copy of the current process. Returns the copy's pid. The copy itself sees 0
// as the result of the same system call. It continues on the same stack, or on this one
// if that isn't 0.
int process_fork(const struct trap_frame *frame, uint32_t stack);

// Replaces the current process's program. All other threads end. The arguments are two lists: argv and the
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

// Ends the current thread. The process has to have others.
_Noreturn void process_end_thread(void);

// How many threads a process has.
int process_count_threads(const struct process *process);

// Whether the current thread has to end, because another one is ending the process or
// starting another program. That happens on the way back to the program.
bool process_has_to_end_thread(void);

// Called for each timer tick, from the interrupt. Sends the alarms.
void processes_tick(void);

// Called on the way back to a program, with interrupts blocked: everything that can happen
// to a thread before it continues. For was_interrupted, see signals_handle().
void process_before_resuming(struct trap_frame *frame, bool was_interrupted);
