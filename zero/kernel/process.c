#include "process.h"

#include "arch/cpu.h"
#include "arch/mmu.h"
#include "elf.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"
#include "panic.h"
#include "signals.h"

#define MAX_PROCESSES     32
#define KERNEL_STACK_SIZE 8192
#define USER_STACK_SIZE   (64 * 1024)

// The heap and the stack grow towards each other. The space between them makes sure that
// a program that uses too much stack is stopped, instead of overwriting its heap.
#define HEAP_LIMIT (USER_END - USER_STACK_SIZE - 0x100000)

// Slot 0 is the idle process, which runs when no other can. Slot 1 is the first real
// one.
static struct process processes[MAX_PROCESSES];
struct process *current = &processes[0];
static struct process *const first = &processes[1];

static uint32_t page_tables[MAX_PROCESSES][TABLE_ENTRIES] TABLE_ALIGNED;
static uint8_t kernel_stacks[MAX_PROCESSES][KERNEL_STACK_SIZE] __attribute__((aligned(8)));

// process_execute() needs a second table, because the old program has to stay intact
// until the new one is complete. The idle process doesn't need its own, so use that.
static uint32_t *spare_table = page_tables[0];

// Written at the far end of each kernel stack. If it changes, the stack was too
// small.
#define STACK_GUARD 0x57AC6A2Du

static int last_pid;
static bool turn_is_over;

// Switching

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
    cpu_set_thread_pointer(next->thread_pointer);
    cpu_switch_stack(&previous->kernel_sp, next->kernel_sp);
    // By the time we get here, some other process has switched back to this one.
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

void process_before_resuming(void)
{
    if (current->stopped_by)
        process_end(current->stopped_by);
    if (turn_is_over)
        switch_to_next();
}

// Arguments

// The page will be the last one of the program's stack.
#define ARGUMENTS_ADDRESS (USER_END - PAGE_SIZE)

// How much of the page to keep free for what arguments_finish() adds.
#define ARGUMENTS_RESERVED (sizeof ((struct arguments *)0)->addresses + 128)

bool arguments_init(struct arguments *arguments)
{
    arguments->page = page_alloc();
    arguments->start = PAGE_SIZE;
    arguments->count = 0;
    return arguments->page != NULL;
}

void arguments_free(struct arguments *arguments)
{
    page_free(arguments->page);
}

int arguments_end_list(struct arguments *arguments)
{
    if (arguments->count == MAX_ARGUMENTS)
        return -E2BIG;
    arguments->addresses[arguments->count++] = 0;
    return 0;
}

int arguments_add(struct arguments *arguments, const char *string)
{
    size_t size = kstrlen(string) + 1;
    if (arguments->count == MAX_ARGUMENTS || size + ARGUMENTS_RESERVED > arguments->start)
        return -E2BIG;
    arguments->start -= size;
    memcpy(arguments->page + arguments->start, string, size);
    arguments->addresses[arguments->count++] = ARGUMENTS_ADDRESS + arguments->start;
    return 0;
}

// Puts something into the page, below what is already there. Returns the address where the
// program will see it.
static uint32_t arguments_push(struct arguments *arguments, const void *data, size_t size)
{
    arguments->start = (arguments->start - size) & ~3u;
    memcpy(arguments->page + arguments->start, data, size);
    return ARGUMENTS_ADDRESS + arguments->start;
}

// Completes what the program finds on its stack. From sp upwards:
//
//   argc
//   the addresses of the arguments, and a 0
//   the addresses of the environment's strings, and a 0
//   the facts, each one a number and a value
//   what all of those addresses point to
static void arguments_finish(struct arguments *arguments, const struct elf_program *program,
                             struct trap_frame *frame)
{
    // The C library uses these to make some mistakes in programs harder to exploit. All we
    // have to start from is the time, so they can be guessed. Don't use them for secrets.
    uint32_t random[4];
    uint32_t value = (uint32_t)timer_us() | 1;
    for (int i = 0; i < 4; i++) {
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        random[i] = value;
    }

    // Without the feature, the C library would call functions that Linux provides at the
    // top of memory. Without the platform, it would use instructions for ARMv7, which this
    // CPU doesn't have.
    const uint32_t facts[] = {
        FACT_HEADERS, program->headers,
        FACT_HEADER_SIZE, ELF_HEADER_SIZE,
        FACT_HEADER_COUNT, program->header_count,
        FACT_PAGE_SIZE, PAGE_SIZE,
        FACT_FEATURES, FEATURE_THREAD_POINTER,
        FACT_PLATFORM, arguments_push(arguments, "v6l", 4),
        FACT_RANDOM, arguments_push(arguments, random, sizeof random),
        FACT_END, 0,
    };
    uint32_t argc = 0;
    while (arguments->addresses[argc])
        argc++;

    size_t addresses_size = arguments->count * sizeof(uint32_t);
    // sp must be a multiple of 8.
    arguments->start -= (arguments->start - sizeof facts - addresses_size - sizeof argc) % 8;
    arguments_push(arguments, facts, sizeof facts);
    arguments_push(arguments, arguments->addresses, addresses_size);
    frame->user_sp = arguments_push(arguments, &argc, sizeof argc);
}

// Starting programs

static bool map_user_stack(uint32_t *table, void *last_page)
{
    for (uintptr_t at = USER_END - USER_STACK_SIZE; at < ARGUMENTS_ADDRESS; at += PAGE_SIZE) {
        void *page = page_alloc();
        if (!page)
            return false;
        if (!mmu_map(table, at, page, MAP_WRITE)) {
            page_free(page);
            return false;
        }
    }
    return mmu_map(table, ARGUMENTS_ADDRESS, last_page, MAP_WRITE);
}

// Loads a program into an empty table, and fills in the frame to start it with.
// Also returns where its heap starts.
static int load_program(uint32_t *table, const char *path, struct arguments *arguments,
                        struct trap_frame *frame, uintptr_t *heap)
{
    struct file_info info;
    int error = file_info(path, &info);
    if (error)
        return error;
    if (info.type != FILE_REGULAR)
        return -EACCES;

    struct file *file;
    error = file_open(path, O_RDONLY, &file);
    if (error)
        return error;

    struct elf_program program;
    mmu_table_init(table);
    error = elf_load(table, file, &program);
    file_close(file);
    if (!error && program.end > HEAP_LIMIT)
        error = -ENOMEM;
    if (!error && !map_user_stack(table, arguments->page))
        error = -ENOMEM;
    if (error) {
        mmu_table_clear(table);
        return error;
    }

    memset(frame, 0, sizeof *frame);
    arguments_finish(arguments, &program, frame);
    frame->pc = program.entry;
    frame->cpsr = CPSR_PROGRAM_START;
    *heap = PAGE_ROUND_UP(program.end);
    return 0;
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

static struct process *find_unused(void)
{
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state == PROCESS_UNUSED)
            return p;
    }
    return NULL;
}

// Makes a new process look as if it had been in a trap, and had then been switched
// away from. At the top of its kernel stack goes the trap frame, and below it what
// cpu_switch_stack() would have pushed, returning to trap_return().
static void prepare_kernel_stack(struct process *p, const struct trap_frame *frame)
{
    uint8_t *stack = kernel_stacks[p - processes];
    *(uint32_t *)stack = STACK_GUARD;

    struct trap_frame *copy = (struct trap_frame *)(stack + KERNEL_STACK_SIZE) - 1;
    *copy = *frame;

    p->kernel_sp = (uint32_t *)copy - SWITCH_REGISTERS;
    memset(p->kernel_sp, 0, SWITCH_REGISTERS * sizeof(uint32_t));
    p->kernel_sp[SWITCH_REGISTERS - 1] = (uintptr_t)trap_return; // lr
}

int process_start_first(const char *path)
{
    struct arguments arguments;
    if (!arguments_init(&arguments))
        return -ENOMEM;
    int error = arguments_add(&arguments, path);
    if (!error)
        error = arguments_end_list(&arguments); // argv
    if (!error)
        error = arguments_end_list(&arguments); // the environment

    struct trap_frame frame;
    uintptr_t heap;
    uint32_t *table = page_tables[first - processes];
    if (!error)
        error = load_program(table, path, &arguments, &frame, &heap);
    if (error)
        return error;

    // Descriptors 0, 1 and 2 are the program's input, output and error output.
    struct file *console;
    error = file_open("/dev/console", O_RDWR, &console);
    if (error)
        return error;
    file_share(console);
    file_share(console);
    first->files[0] = first->files[1] = first->files[2] = console;

    first->pid = first->group = ++last_pid;
    first->is_protected = true; // it takes care of all the others
    first->page_table = table;
    first->heap_start = first->heap_end = heap;
    kstrlcpy(first->name, last_part(path), sizeof first->name);
    kstrlcpy(first->directory, "/", sizeof first->directory);
    prepare_kernel_stack(first, &frame);
    first->state = PROCESS_READY;
    return first->pid;
}

void process_start_kernel(const char *name, void (*function)(void))
{
    struct process *p = find_unused();
    if (!p)
        panic("no room for the kernel process %s", name);

    size_t slot = p - processes;
    if (!p->page_table)
        p->page_table = page_tables[slot];
    mmu_table_init(p->page_table); // only the kernel's part
    p->pid = p->group = ++last_pid;
    p->is_protected = true;
    kstrlcpy(p->name, name, sizeof p->name);

    // cpu_switch_stack() returns to whatever is in lr, so that can just as well be the
    // start of a function.
    struct trap_frame unused = { 0 };
    prepare_kernel_stack(p, &unused);
    p->kernel_sp[SWITCH_REGISTERS - 1] = (uintptr_t)function;
    p->state = PROCESS_READY;
}

int process_fork(const struct trap_frame *frame)
{
    struct process *child = find_unused();
    if (!child)
        return -EAGAIN;

    uint32_t *table = child->page_table;
    if (!table)
        table = page_tables[child - processes];
    mmu_table_init(table);
    if (!mmu_table_copy(table, current->page_table)) {
        mmu_table_clear(table);
        return -ENOMEM;
    }

    *child = *current;
    child->pid = ++last_pid;
    child->parent = current;
    child->page_table = table;
    child->is_protected = false;
    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (child->files[fd])
            file_share(child->files[fd]);
    }

    struct trap_frame child_frame = *frame;
    child_frame.r[0] = 0; // what fork() returns in the child
    prepare_kernel_stack(child, &child_frame);
    child->state = PROCESS_READY;
    return child->pid;
}

int process_execute(const char *path, struct arguments *arguments, struct trap_frame *frame)
{
    struct trap_frame new_frame;
    uintptr_t heap;
    int error = load_program(spare_table, path, arguments, &new_frame, &heap);
    if (error)
        return error;

    // From here on, nothing can go wrong. Swap the tables and throw away the old
    // program.
    uint32_t *old_table = current->page_table;
    current->page_table = spare_table;
    spare_table = old_table;
    mmu_use(current->page_table);
    mmu_table_clear(old_table);
    current->heap_start = current->heap_end = heap;
    current->thread_pointer = 0;
    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (current->files[fd] && (current->close_on_exec & 1u << fd)) {
            file_close(current->files[fd]);
            current->files[fd] = NULL;
        }
    }

    kstrlcpy(current->name, last_part(path), sizeof current->name);
    *frame = new_frame;
    return 0;
}

int process_set_heap_end(uintptr_t end)
{
    if (end == 0)
        return current->heap_end;
    if (end < current->heap_start)
        return -EINVAL;
    if (end > HEAP_LIMIT)
        return -ENOMEM;

    uintptr_t mapped = PAGE_ROUND_UP(current->heap_end);
    uintptr_t wanted = PAGE_ROUND_UP(end);
    while (mapped < wanted) {
        void *page = page_alloc();
        if (!page || !mmu_map(current->page_table, mapped, page, MAP_WRITE)) {
            if (page)
                page_free(page);
            // Give back what this call has added so far.
            while (mapped > PAGE_ROUND_UP(current->heap_end)) {
                mapped -= PAGE_SIZE;
                mmu_unmap(current->page_table, mapped);
            }
            return -ENOMEM;
        }
        mapped += PAGE_SIZE;
    }
    while (mapped > wanted) {
        mapped -= PAGE_SIZE;
        mmu_unmap(current->page_table, mapped);
    }
    current->heap_end = end;
    return end;
}

// Ending

void process_end(int wait_status)
{
    if (current == first)
        panic("the first process ended with status 0x%x", wait_status);

    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (current->files[fd])
            file_close(current->files[fd]);
        current->files[fd] = NULL;
    }

    cpu_interrupts_block();
    mmu_use(NULL); // stop using the table before taking it apart
    mmu_table_clear(current->page_table);

    // Children that are left behind go to the first process.
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state != PROCESS_UNUSED && p->parent == current)
            p->parent = first;
    }
    process_wake(first);

    // The slot stays in use until the parent has asked for the result. That is also
    // what makes it safe that we are still on this process's kernel stack.
    current->wait_status = wait_status;
    current->state = PROCESS_ENDED;
    process_wake(current->parent);
    switch_to_next();
    panic("a process that had ended was resumed");
}

static bool is_wanted_child(const struct process *p, int pid)
{
    if (p->state == PROCESS_UNUSED || p->parent != current)
        return false;
    if (pid > 0)
        return p->pid == pid;
    if (pid == -1)
        return true;
    return p->group == (pid == 0 ? current->group : -pid);
}

int process_wait_for_child(int pid, int *wait_status, bool dont_wait)
{
    for (;;) {
        bool found = false;
        for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
            if (!is_wanted_child(p, pid))
                continue;
            found = true;
            if (p->state == PROCESS_ENDED) {
                *wait_status = p->wait_status;
                p->state = PROCESS_UNUSED;
                return p->pid;
            }
        }
        if (!found)
            return -ECHILD;
        if (dont_wait)
            return 0;
        if (!process_wait(current))
            return -EINTR;
    }
}

// Signals and groups

int process_signal(int pid, int signal)
{
    if (signal < 0 || signal >= SIGNAL_COUNT)
        return -EINVAL;

    uint32_t before = cpu_interrupts_block();
    bool found = false;
    int stopped = 0;
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state != PROCESS_READY && p->state != PROCESS_WAITING)
            continue;
        if (pid > 0 ? p->pid != pid : p->group != -pid)
            continue;
        found = true;
        if (signal == 0 || p->is_protected) // 0 only asks whether the process exists
            continue;
        if (signal != SIGKILL && (p->ignored_signals & (1u << signal)))
            continue;
        p->stopped_by = signal;
        p->state = PROCESS_READY; // so that it finds out
        stopped++;
    }
    cpu_interrupts_restore(before);
    return found ? stopped : -ESRCH;
}

int process_set_group(int pid, int group)
{
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state == PROCESS_UNUSED || p->pid != (pid ? pid : current->pid))
            continue;
        if (p != current && p->parent != current)
            break;
        p->group = group ? group : p->pid;
        return 0;
    }
    return -ESRCH;
}

bool process_get_info(unsigned slot, struct process_info *info)
{
    if (slot >= MAX_PROCESSES)
        return false;
    const struct process *p = &processes[slot];
    memset(info, 0, sizeof *info);
    info->pid = p->pid;
    info->parent = p->parent ? p->parent->pid : 0;
    info->group = p->group;
    info->state = p->state;
    kstrlcpy(info->name, p->name, sizeof info->name);
    return true;
}

// Waiting

bool process_wait(const void *event)
{
    uint32_t before = cpu_interrupts_block();
    if (!current->stopped_by) {
        current->waiting_for = event;
        current->state = PROCESS_WAITING;
        switch_to_next();
    }
    cpu_interrupts_restore(before);
    return !current->stopped_by;
}

void process_wake(const void *event)
{
    uint32_t before = cpu_interrupts_block();
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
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

int process_sleep_until(uint64_t time_us)
{
    int error = 0;
    uint32_t before = cpu_interrupts_block();
    while (!error && timer_us() < time_us) {
        if (!process_wait(&clock_ticked))
            error = -EINTR;
    }
    cpu_interrupts_restore(before);
    return error;
}

void process_sleep_ms(uint32_t milliseconds)
{
    if (current == &processes[0])
        delay_us(milliseconds * 1000);
    else
        process_sleep_until(timer_us() + milliseconds * 1000ull);
}
