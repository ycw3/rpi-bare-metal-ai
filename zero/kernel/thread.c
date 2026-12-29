#include "thread.h"

#include "arch/cpu.h"
#include "arch/floats.h"
#include "arch/mmu.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "panic.h"
#include "process.h"
#include "signals.h"

#define MAX_THREADS       64
#define KERNEL_STACK_SIZE 8192

// Slot 0 is the idle thread, which runs when no other can.
static struct thread threads[MAX_THREADS];
struct thread *current_thread = &threads[0];
static uint8_t kernel_stacks[MAX_THREADS][KERNEL_STACK_SIZE] __attribute__((aligned(8)));

// Written at the far end of each kernel stack. If it changes, the stack was too
// small.
#define STACK_GUARD 0x57AC6A2Du

static int last_id;
static bool turn_is_over;

// Making threads

// Makes a new thread look as if it had been in a trap, and had then been switched
// away from. At the top of its kernel stack goes the trap frame, and below it what
// cpu_switch_stack() would have pushed, returning to trap_return().
static void prepare_kernel_stack(struct thread *thread, const struct trap_frame *frame)
{
    uint8_t *stack = kernel_stacks[thread - threads];
    *(uint32_t *)stack = STACK_GUARD;

    struct trap_frame *copy = (struct trap_frame *)(stack + KERNEL_STACK_SIZE) - 1;
    *copy = *frame;

    thread->kernel_sp = (uint32_t *)copy - SWITCH_REGISTERS;
    memset(thread->kernel_sp, 0, SWITCH_REGISTERS * sizeof(uint32_t));
    thread->kernel_sp[SWITCH_REGISTERS - 1] = (uintptr_t)trap_return; // lr
}

struct thread *thread_new(struct process *process, const struct trap_frame *frame)
{
    for (struct thread *thread = threads + 1; thread < threads + MAX_THREADS; thread++) {
        if (thread->state != THREAD_UNUSED)
            continue;
        *thread = (struct thread){ .id = ++last_id, .process = process };
        prepare_kernel_stack(thread, frame);
        floats_save(&thread->floats); // it starts with a copy of this thread's
        thread->state = THREAD_READY;
        return thread;
    }
    return NULL;
}

struct thread *thread_new_in_kernel(struct process *process, void (*function)(void))
{
    // cpu_switch_stack() returns to whatever is in lr, so that can just as well be the
    // start of a function.
    struct trap_frame unused = { 0 };
    struct thread *thread = thread_new(process, &unused);
    if (thread)
        thread->kernel_sp[SWITCH_REGISTERS - 1] = (uintptr_t)function;
    return thread;
}

struct thread *thread_next(const struct process *process, struct thread *previous)
{
    struct thread *thread = previous ? previous + 1 : threads + 1;
    for (; thread < threads + MAX_THREADS; thread++) {
        if (thread->state != THREAD_UNUSED && thread->process == process)
            return thread;
    }
    return NULL;
}

struct thread *thread_find(int id)
{
    for (struct thread *thread = threads + 1; thread < threads + MAX_THREADS; thread++) {
        if (thread->state != THREAD_UNUSED && thread->id == id)
            return thread;
    }
    return NULL;
}

// Switching

void thread_count_time(void)
{
    static uint64_t last_call;
    uint64_t now = timer_us();
    current_thread->cpu_time += now - last_call;
    current->cpu_time += now - last_call;
    last_call = now;
}

// Picks the next thread that can run, going round the table so that each one gets
// its turn, and switches to it. Interrupts must be blocked.
static void switch_to_next(void)
{
    size_t start = current_thread - threads;
    struct thread *next = &threads[0];
    for (size_t i = 1; i <= MAX_THREADS; i++) {
        size_t slot = (start + i) % MAX_THREADS;
        if (slot != 0 && threads[slot].state == THREAD_READY) {
            next = &threads[slot];
            break;
        }
    }

    turn_is_over = false;
    if (next == current_thread)
        return;

    size_t slot = next - threads;
    if (slot != 0 && *(uint32_t *)kernel_stacks[slot] != STACK_GUARD)
        panic("%s[%d] ran out of kernel stack", next->process->name, next->id);

    thread_count_time();
    struct thread *previous = current_thread;
    current_thread = next;
    if (current != next->process) {
        current = next->process;
        mmu_use(current->page_table);
    }
    cpu_set_thread_pointer(next->pointer);
    floats_save(&previous->floats);
    floats_load(&next->floats);
    cpu_switch_stack(&previous->kernel_sp, next->kernel_sp);
    // By the time we get here, some other thread has switched back to this one.
}

void threads_run(void)
{
    current_thread->process = current;
    for (;;) {
        cpu_interrupts_block();
        switch_to_next();
        cpu_wait_for_interrupt(); // back here, so nothing can run for now
        cpu_interrupts_allow();
    }
}

void thread_disappear(void)
{
    // This thread is still using its kernel stack, although the slot is free. That is safe,
    // because nobody else can run, and take the slot, until we have left the stack.
    current_thread->state = THREAD_UNUSED;
    switch_to_next();
    panic("a thread that had ended was resumed");
}

void thread_yield(void)
{
    turn_is_over = true;
}

void thread_before_resuming(void)
{
    if (turn_is_over)
        switch_to_next();
}

// Waiting

static bool has_to_stop(void)
{
    return signal_is_waiting() || process_has_to_end_thread();
}

bool thread_wait(const void *event)
{
    return thread_wait_until(event, 0);
}

bool thread_wait_until(const void *event, uint64_t time_us)
{
    uint32_t before = cpu_interrupts_block();
    current_thread->waiting_for = event;
    if (!has_to_stop()) {
        current_thread->wake_at = time_us;
        current_thread->state = THREAD_WAITING;
        switch_to_next();
    }
    cpu_interrupts_restore(before);
    return !has_to_stop();
}

void thread_wait_for_sure(const void *event)
{
    uint32_t before = cpu_interrupts_block();
    current_thread->waiting_for = event;
    current_thread->wake_at = 0;
    current_thread->state = THREAD_WAITING;
    switch_to_next();
    cpu_interrupts_restore(before);
}

void threads_wake(const void *event)
{
    threads_wake_some(event, MAX_THREADS);
}

int threads_wake_some(const void *event, int count)
{
    int woken = 0;
    uint32_t before = cpu_interrupts_block();
    for (struct thread *thread = threads + 1; thread < threads + MAX_THREADS; thread++) {
        if (woken < count && thread->state == THREAD_WAITING && thread->waiting_for == event) {
            thread->waiting_for = NULL;
            thread->state = THREAD_READY;
            woken++;
        }
    }
    cpu_interrupts_restore(before);
    return woken;
}

int threads_move(const void *event, const void *other, int count)
{
    int moved = 0;
    uint32_t before = cpu_interrupts_block();
    for (struct thread *thread = threads + 1; thread < threads + MAX_THREADS; thread++) {
        if (moved < count && thread->state == THREAD_WAITING && thread->waiting_for == event) {
            thread->waiting_for = other;
            moved++;
        }
    }
    cpu_interrupts_restore(before);
    return moved;
}

void threads_tick(void)
{
    turn_is_over = true;
    uint64_t now = timer_us();
    for (struct thread *thread = threads + 1; thread < threads + MAX_THREADS; thread++) {
        if (thread->state == THREAD_WAITING && thread->wake_at && thread->wake_at <= now)
            thread->state = THREAD_READY;
    }
}

int thread_sleep_until(uint64_t time_us)
{
    static const char nothing; // only the time matters
    while (timer_us() < time_us) {
        if (!thread_wait_until(&nothing, time_us))
            return -EINTR;
    }
    return 0;
}

void thread_sleep_ms(uint32_t milliseconds)
{
    if (current_thread == &threads[0])
        delay_us(milliseconds * 1000);
    else
        thread_sleep_until(timer_us() + milliseconds * 1000ull);
}
