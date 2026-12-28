// Processes: running programs, and switching between them.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "file.h"

#define MAX_FDS 16

enum process_state {
    PROCESS_UNUSED,  // this slot in the table is free
    PROCESS_READY,   // running, or waiting for its turn
    PROCESS_WAITING, // waiting for something to happen
};

struct process {
    int pid;
    enum process_state state;
    char name[16];

    uint32_t *page_table;

    // Every process has a second stack, for when the kernel is working for it. This
    // is where that stack was when the CPU switched to another process.
    uint32_t *kernel_sp;

    const void *waiting_for; // see process_wait()

    // A file descriptor is an index into this array. NULL means it's not in use.
    struct file *files[MAX_FDS];
    char directory[PATH_SIZE]; // where relative paths start
};

// The process that is running. Never NULL: when there is nothing to do, this is the
// idle process.
extern struct process *current;

// Starts the program in this file, with the console as its input and output. Returns
// its pid, or a negative error number.
int process_create(const char *path);

// Runs all processes. Whatever called this becomes the idle process.
_Noreturn void process_run(void);

// Ends the current process.
_Noreturn void process_exit(int status);

// Waiting. An "event" is any address that both sides agree on; it's only used for
// comparing. Waking up doesn't mean that the event is still true, since another
// process may have got there first. So always wait in a loop, with interrupts
// blocked, or the event could happen between the check and the wait:
//
//     uint32_t before = cpu_interrupts_block();
//     while (nothing_to_read)
//         process_wait(&buffer);
//     ...
//     cpu_interrupts_restore(before);
void process_wait(const void *event);
void process_wake(const void *event); // may be called from an interrupt

// Called for each timer tick, from the interrupt.
void process_tick(void);

// Lets another process run if this one has had its turn. Interrupts must be blocked.
void process_yield_if_due(void);

// Waits until timer_us() reaches this time.
void process_sleep_until(uint64_t time_us);
