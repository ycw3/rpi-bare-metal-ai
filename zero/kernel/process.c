#include "process.h"

#include "arch/cpu.h"
#include "arch/floats.h"
#include "arch/mmu.h"
#include "elf.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"
#include "panic.h"
#include "system_calls.h"
#include "user_memory.h"

#define MAX_PROCESSES 32

// Slot 0 is the idle thread's process. It has no program. Slot 1 is the first real one.
static struct process processes[MAX_PROCESSES];
struct process *current = &processes[0];
static struct process *const first = &processes[1];

static uint32_t page_tables[MAX_PROCESSES][TABLE_ENTRIES] TABLE_ALIGNED;

// process_execute() needs a second table, because the old program has to stay intact
// until the new one is complete. The idle process doesn't need its own, so use that. This
// is NULL while a process is busy with it.
static uint32_t *spare_table = page_tables[0];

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
    // The C library uses these to make some mistakes in programs harder to exploit. The first
    // programs may start before the hardware has any random numbers. Then all we have to start
    // from is the time, so they can be guessed. Programs should use /dev/random for secrets.
    uint32_t random[4];
    uint32_t value = (uint32_t)timer_us() | 1;
    for (int i = 0; i < 4; i++) {
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        if (!random_get(&random[i]))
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
        FACT_FEATURES, FEATURE_THREAD_POINTER | FEATURE_FLOATS,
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

bool process_grow_stack(uintptr_t address)
{
    if (address < USER_END - USER_STACK_SIZE || address >= USER_END
        || mmu_page(current->page_table, address))
        return false;
    void *page = page_alloc();
    if (!page)
        return false;
    if (!mmu_map(current->page_table, address, page, MAP_READ | MAP_WRITE)) {
        page_free(page);
        return false;
    }
    return true;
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
    if (!error && program.end > MAPPINGS_END)
        error = -ENOMEM;
    // The stack starts with the page that the arguments are in.
    if (!error && !mmu_map(table, ARGUMENTS_ADDRESS, arguments->page, MAP_READ | MAP_WRITE))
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

    first->pid = first->group = thread_new(first, &frame)->id;
    first->is_protected = true; // it takes care of all the others
    first->page_table = table;
    first->heap_start = first->heap_end = heap;
    kstrlcpy(first->name, last_part(path), sizeof first->name);
    kstrlcpy(first->directory, "/", sizeof first->directory);
    first->state = PROCESS_RUNNING;
    return first->pid;
}

void process_start_kernel(const char *name, void (*function)(void))
{
    struct process *p = find_unused();
    struct thread *thread = p ? thread_new_in_kernel(p, function) : NULL;
    if (!thread)
        panic("no room for the kernel process %s", name);

    size_t slot = p - processes;
    if (!p->page_table)
        p->page_table = page_tables[slot];
    mmu_table_init(p->page_table); // only the kernel's part
    p->pid = p->group = thread->id;
    p->is_protected = true;
    kstrlcpy(p->name, name, sizeof p->name);
    p->state = PROCESS_RUNNING;
}

int process_fork(const struct trap_frame *frame, uint32_t stack)
{
    struct trap_frame child_frame = *frame;
    child_frame.r[0] = 0; // what fork() returns in the child
    if (stack)
        child_frame.user_sp = stack;

    // The child has only one thread, a copy of the one that called fork(). It can't run
    // before we are done, since nothing here waits.
    struct process *child = find_unused();
    struct thread *thread = child ? thread_new(child, &child_frame) : NULL;
    if (!thread)
        return -EAGAIN;
    thread->pointer = current_thread->pointer;
    thread->blocked_signals = current_thread->blocked_signals;

    uint32_t *table = child->page_table;
    if (!table)
        table = page_tables[child - processes];
    mmu_table_init(table);
    if (!mmu_table_copy(table, current->page_table)) {
        mmu_table_clear(table);
        thread->state = THREAD_UNUSED;
        return -ENOMEM;
    }

    *child = *current;
    child->pid = thread->id;
    child->parent = current;
    child->page_table = table;
    child->survivor = NULL;
    child->is_protected = false;
    child->pending_signals = 0;
    child->alarm_at = 0;
    child->cpu_time = 0;
    for (int fd = 0; fd < MAX_FDS; fd++) {
        if (child->files[fd])
            file_share(child->files[fd]);
    }
    return child->pid;
}

bool process_has_to_end_thread(void)
{
    return current->survivor && current->survivor != current_thread;
}

// Ends all threads of the current process except this one. Returns false if another thread
// is already doing that. Then this one has to end too.
static bool end_other_threads(void)
{
    if (process_has_to_end_thread())
        return false;
    current->survivor = current_thread;

    // A thread can only end when it is not in the middle of something. Waiting threads stop
    // waiting, and the ones that are busy in the program get interrupted by the timer. See
    // thread_wait() and process_before_resuming().
    for (struct thread *t = NULL; (t = thread_next(current, t));) {
        if (t->state == THREAD_WAITING)
            t->state = THREAD_READY;
    }
    while (process_count_threads(current) > 1)
        thread_wait_for_sure(&current->survivor);
    current->survivor = NULL;
    return true;
}

int process_count_threads(const struct process *process)
{
    int count = 0;
    for (struct thread *t = NULL; (t = thread_next(process, t));)
        count++;
    return count;
}

int process_execute(const char *path, struct arguments *arguments, struct trap_frame *frame)
{
    // Another process may be waiting for its other threads to end, below.
    while (!spare_table) {
        if (!thread_wait(&spare_table))
            return -ERESTART;
    }
    if (process_has_to_end_thread())
        return -ERESTART;

    uint32_t *new_table = spare_table;
    struct trap_frame new_frame;
    uintptr_t heap;
    int error = load_program(new_table, path, arguments, &new_frame, &heap);
    if (error)
        return error;

    // From here on, nothing can go wrong. Swap the tables and throw away the old
    // program.
    spare_table = NULL;
    end_other_threads();
    uint32_t *old_table = current->page_table;
    current->page_table = new_table;
    mmu_use(new_table);
    mmu_table_clear(old_table);
    spare_table = old_table;
    threads_wake(&spare_table);

    current->heap_start = current->heap_end = heap;
    current_thread->id = current->pid; // in case it wasn't the first one
    current_thread->pointer = 0;
    floats_reset();
    current_thread->clear_at_end = 0;
    signals_forget_handlers();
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

// Ending

void process_end_thread(void)
{
    // Whoever waits for this thread to end finds out here. For the C library, that is when
    // it can use the thread's stack for something else.
    uint32_t zero = 0;
    uintptr_t address = current_thread->clear_at_end;
    if (address && copy_to_program(address, &zero, sizeof zero) == 0)
        futex_wake(address, 1);

    cpu_interrupts_block();
    threads_wake(&current->survivor);
    thread_disappear();
}

void process_end(int wait_status)
{
    if (current == first)
        panic("the first process ended with status 0x%x", wait_status);
    if (!end_other_threads())
        process_end_thread();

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
    threads_wake(first);

    // Tell the parent. If it ignores that on purpose, it won't ask for the result either,
    // so give that job to the first process too.
    threads_wake(current->parent);
    if (current->parent->signal_actions[SIGCHLD].handler == SIG_IGN)
        current->parent = first;
    else
        signal_send(current->parent, SIGCHLD);

    // The slot stays in use until the parent has asked for the result.
    current->wait_status = wait_status;
    current->state = PROCESS_ENDED;
    thread_disappear();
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
        if (!thread_wait(current))
            return -ERESTART;
    }
}

// Signals and groups

int process_signal(int pid, int signal)
{
    if (signal < 0 || signal >= SIGNAL_COUNT)
        return -EINVAL;

    uint32_t before = cpu_interrupts_block();
    bool found = false;
    int count = 0;
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state != PROCESS_RUNNING)
            continue;
        if (pid > 0 ? p->pid != pid : p->group != -pid)
            continue;
        found = true;
        if (signal != 0) // that only asks whether the process exists
            count += signal_send(p, signal);
    }
    cpu_interrupts_restore(before);
    return found ? count : -ESRCH;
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

int process_get_group(int pid)
{
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state != PROCESS_UNUSED && p->pid == (pid ? pid : current->pid))
            return p->group;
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
    bool all_wait = true;
    for (struct thread *t = NULL; (t = thread_next(p, t));) {
        info->threads++;
        all_wait = all_wait && t->state == THREAD_WAITING;
    }
    if (p->state == PROCESS_RUNNING && all_wait)
        info->state = PROCESS_WAITING;
    kstrlcpy(info->name, p->name, sizeof info->name);
    return true;
}

// Alarms

void processes_tick(void)
{
    uint64_t now = timer_us();
    for (struct process *p = first; p < processes + MAX_PROCESSES; p++) {
        if (p->state == PROCESS_RUNNING && p->alarm_at && p->alarm_at <= now) {
            signal_send(p, SIGALRM);
            p->alarm_at = p->alarm_interval ? now + p->alarm_interval : 0;
        }
    }
}

// On the way back to a program

void process_before_resuming(struct trap_frame *frame, bool was_interrupted)
{
    thread_before_resuming();
    if (process_has_to_end_thread())
        process_end_thread();
    signals_handle(frame, was_interrupted);
}
