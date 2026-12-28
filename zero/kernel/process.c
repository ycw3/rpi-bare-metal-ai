#include "process.h"

#include "arch/cache.h"
#include "arch/cpu.h"
#include "arch/mmu.h"
#include "arch/trap.h"
#include "elf.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"
#include "panic.h"

#define MAX_PROCESSES     32
#define KERNEL_STACK_SIZE 8192
#define USER_STACK_SIZE   (64 * 1024)

// Slot 0 is the idle process, which runs when no other can.
static struct process processes[MAX_PROCESSES];
struct process *current = &processes[0];

static uint32_t page_tables[MAX_PROCESSES][TABLE_ENTRIES] TABLE_ALIGNED;
static uint8_t kernel_stacks[MAX_PROCESSES][KERNEL_STACK_SIZE] __attribute__((aligned(8)));

// Written at the far end of each kernel stack. If it changes, the stack was too
// small.
#define STACK_GUARD 0x57AC6A2Du

static int last_pid;
static bool turn_is_over;

static struct process *find_unused(void)
{
    for (struct process *p = processes + 1; p < processes + MAX_PROCESSES; p++) {
        if (p->state == PROCESS_UNUSED)
            return p;
    }
    return NULL;
}

// Picks the next process that can run, going round the table so that each one gets
// its turn, and switches to it. Interrupts must be blocked.
static void switch_to_next(void)
{
    size_t start = current - processes;
    struct process *next = &processes[0];
    for (size_t i = 1; i <= MAX_PROCESSES; i++) {
        size_t slot = (start + i) % MAX_PROCESSES;
        if (slot != 0 && processes[slot].state == PROCESS_READY) {
            next = &processes[slot];
            break;
        }
    }

    turn_is_over = false;
    if (next == current)
        return;

    size_t slot = next - processes;
    if (slot != 0 && *(uint32_t *)kernel_stacks[slot] != STACK_GUARD)
        panic("%s[%d] ran out of kernel stack", next->name, next->pid);

    struct process *previous = current;
    current = next;
    mmu_use(next->page_table);
    cpu_switch_stack(&previous->kernel_sp, next->kernel_sp);
    // By the time we get here, some other process has switched back to this one.
}

static bool map_user_stack(uint32_t *table)
{
    for (uintptr_t at = USER_END - USER_STACK_SIZE; at < USER_END; at += PAGE_SIZE) {
        void *page = page_alloc();
        if (!page)
            return false;
        if (!mmu_map(table, at, page, MAP_WRITE)) {
            page_free(page);
            return false;
        }
    }
    return true;
}

// Descriptors 0, 1 and 2 are the program's input, output and error output.
static int open_console(struct process *p)
{
    struct file *console;
    int error = file_open("/dev/console", O_RDWR, &console);
    if (error)
        return error;
    p->files[0] = p->files[1] = p->files[2] = console;
    file_share(console);
    file_share(console);
    return 0;
}

static void close_files(struct process *p)
{
    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (p->files[fd])
            file_close(p->files[fd]);
        p->files[fd] = NULL;
    }
}

static const char *last_part(const char *path)
{
    const char *name = path;
    for (; *path; path++) {
        if (*path == '/')
            name = path + 1;
    }
    return name;
}

int process_create(const char *path)
{
    struct process *p = find_unused();
    if (!p)
        return -EAGAIN;
    size_t slot = p - processes;

    struct file *program;
    int error = file_open(path, O_RDONLY, &program);
    if (error)
        return error;

    uintptr_t entry;
    uint32_t *table = page_tables[slot];
    mmu_table_init(table);
    error = elf_load(table, program, &entry);
    file_close(program);
    if (!error && !map_user_stack(table))
        error = -ENOMEM;

    memset(p, 0, sizeof *p);
    if (!error)
        error = open_console(p);
    if (error) {
        mmu_table_clear(table);
        return error;
    }
    p->pid = ++last_pid;
    p->page_table = table;
    kstrlcpy(p->name, last_part(path), sizeof p->name);
    kstrlcpy(p->directory, "/", sizeof p->directory);

    // Make the new process look as if it had been interrupted just before its first
    // instruction, and had then been switched away from. At the top of its kernel
    // stack goes a trap frame, and below it what cpu_switch_stack() would have
    // pushed, returning to trap_return().
    uint8_t *stack = kernel_stacks[slot];
    *(uint32_t *)stack = STACK_GUARD;

    struct trap_frame *frame = (struct trap_frame *)(stack + KERNEL_STACK_SIZE) - 1;
    memset(frame, 0, sizeof *frame);
    frame->user_sp = USER_END;
    frame->pc = entry;
    frame->cpsr = CPSR_PROGRAM_START;

    p->kernel_sp = (uint32_t *)frame - SWITCH_REGISTERS;
    memset(p->kernel_sp, 0, SWITCH_REGISTERS * sizeof(uint32_t));
    p->kernel_sp[SWITCH_REGISTERS - 1] = (uintptr_t)trap_return; // lr

    p->state = PROCESS_READY;
    return p->pid;
}

void process_run(void)
{
    for (;;) {
        cpu_interrupts_block();
        switch_to_next();
        cpu_wait_for_interrupt(); // back here, so nothing can run for now
        cpu_interrupts_allow();
    }
}

void process_exit(int status)
{
    (void)status; // nobody can ask for it yet

    close_files(current);

    cpu_interrupts_block();
    mmu_use(NULL); // stop using the table before taking it apart
    mmu_table_clear(current->page_table);

    // We are still on this process's kernel stack. That's fine: it's not reused
    // until another process is created, and nothing else runs until we switch.
    current->state = PROCESS_UNUSED;
    switch_to_next();
    panic("a process that had ended was resumed");
}

void process_wait(const void *event)
{
    current->waiting_for = event;
    current->state = PROCESS_WAITING;
    switch_to_next();
}

void process_wake(const void *event)
{
    uint32_t before = cpu_interrupts_block();
    for (struct process *p = processes + 1; p < processes + MAX_PROCESSES; p++) {
        if (p->state == PROCESS_WAITING && p->waiting_for == event)
            p->state = PROCESS_READY;
    }
    cpu_interrupts_restore(before);
}

// The event that sleeping processes wait for.
static const char clock_ticked;

void process_tick(void)
{
    turn_is_over = true;
    process_wake(&clock_ticked);
}

void process_yield_if_due(void)
{
    if (turn_is_over)
        switch_to_next();
}

void process_sleep_until(uint64_t time_us)
{
    uint32_t before = cpu_interrupts_block();
    while (timer_us() < time_us)
        process_wait(&clock_ticked);
    cpu_interrupts_restore(before);
}
