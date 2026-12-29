// Threads: what the CPU can be busy with, and switching between them.
//
// Every process has at least one thread. All of them use the process's memory and files,
// but each has its own registers and stack, so they are at different points in the
// program. The kernel only ever switches between threads. That may or may not mean that
// the memory changes too.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/floats.h"
#include "arch/trap.h"

struct process;

enum thread_state {
    THREAD_UNUSED,  // this slot in the table is free
    THREAD_READY,   // running, or waiting for its turn
    THREAD_WAITING, // waiting for something to happen
};

struct thread {
    int id; // the first one in each process has the same number as the process
    enum thread_state state;
    struct process *process;

    // Every thread has a second stack, for when the kernel is working for it. This is
    // where that stack was when the CPU switched to another thread.
    uint32_t *kernel_sp;
    struct floats floats; // the same for the floating-point unit
    uint32_t pointer;     // see sys_set_tls()

    uint64_t cpu_time; // see thread_count_time()

    const void *waiting_for; // see thread_wait(). NULL once that has happened
    uint64_t wake_at;        // or 0 if it waits for as long as it takes

    // Signals. The sets have one bit for each signal. See signals.c.
    uint64_t pending_signals; // have been sent to this thread, not to the whole process
    uint64_t blocked_signals; // have to wait, because the program wants them to
    uint64_t awaited_signals; // sys_rt_sigtimedwait() is waiting for these
    uint64_t blocked_before;  // what sys_rt_sigsuspend() has replaced for now...
    bool in_sigsuspend;       // ...if it has

    // An address in the program, or 0. When this thread ends, the number there becomes 0,
    // and one thread that waits for that with futex() continues.
    uintptr_t clear_at_end;
};

// The thread that is running. Never NULL: when there is nothing to do, this is the idle
// thread. The process that it belongs to is current, in process.h.
extern struct thread *current_thread;

// Makes a thread that starts with these registers, as soon as it gets its turn. Returns
// NULL if there are too many.
struct thread *thread_new(struct process *process, const struct trap_frame *frame);

// The same, but it runs a function in the kernel, which must never return.
struct thread *thread_new_in_kernel(struct process *process, void (*function)(void));

struct thread *thread_find(int id); // or NULL

// Goes through the threads of a process. Start with NULL. Returns NULL after the last.
struct thread *thread_next(const struct process *process, struct thread *previous);

// Runs all threads. Whatever called this becomes the idle thread.
_Noreturn void threads_run(void);

// Switches to another thread for good. This one's slot is free from now on. Interrupts
// must be blocked.
_Noreturn void thread_disappear(void);

// Waiting. An "event" is any address that both sides agree on; it's only used for
// comparing. Waking up doesn't mean that the event is still true, since another
// thread may have got there first, so always wait in a loop.
//
// This returns false if there is a signal, or if the thread has to end. Then clean up and
// return from the system call, so that this can happen.
//
//     while (nothing_to_read) {
//         if (!thread_wait(&buffer))
//             return -ERESTART;
//     }
//
// If the event comes from an interrupt, keep interrupts blocked from before the check
// until after the loop. Otherwise it could happen just before the wait.
bool thread_wait(const void *event);

// The same, but also stops waiting when timer_us() reaches this time, unless it is 0.
bool thread_wait_until(const void *event, uint64_t time_us);

// The same as thread_wait(), but nothing except the event ends it. Only for things that are
// certain to happen soon.
void thread_wait_for_sure(const void *event);

void threads_wake(const void *event); // may be called from an interrupt

// Wakes up to this many of the threads that wait for an event. Returns how many it was.
int threads_wake_some(const void *event, int count);

// Makes up to this many threads that wait for one event wait for another one instead.
int threads_move(const void *event, const void *other, int count);

// Waits until timer_us() reaches this time. Returns -EINTR if a signal arrives first.
int thread_sleep_until(uint64_t time_us);

// The same for a number of milliseconds. This one also works while the kernel starts,
// when there is no other thread to switch to.
void thread_sleep_ms(uint32_t milliseconds);

// Counts for how long programs keep the CPU busy, in microseconds. This adds the time since
// the last call to cpu_time in current_thread and in current. It happens whenever the CPU
// switches to another thread. Call it before you look at one of the two.
void thread_count_time(void);

// Called for each timer tick, from the interrupt.
void threads_tick(void);

// Lets another thread have the next turn, as if this one's time was over.
void thread_yield(void);

// Called on the way back to a program, with interrupts blocked. Lets another thread run if
// this one has had its turn.
void thread_before_resuming(void);
