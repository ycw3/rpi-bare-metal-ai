#include "syscall.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/cpu.h"
#include "arch/mmu.h"
#include "file.h"
#include "kerrno.h"
#include "pages.h"
#include "process.h"
#include "signals.h"
#include "syscalls.h"
#include "system_calls.h"
#include "user_memory.h"

// Copies a list of strings from the program: argv or the environment.
static int add_arguments(struct arguments *arguments, uintptr_t list)
{
    for (;; list += sizeof(uintptr_t)) {
        uintptr_t string;
        if (copy_from_program(&string, list, sizeof string) < 0)
            return -EFAULT;
        if (string == 0)
            return arguments_end_list(arguments);

        int error = check_string(string, PAGE_SIZE);
        if (!error)
            error = arguments_add(arguments, (const char *)string);
        if (error)
            return error == -ENAMETOOLONG ? -E2BIG : error;
    }
}

static int sys_execve(uintptr_t path_address, uintptr_t argv, uintptr_t environment,
                      struct trap_frame *frame)
{
    char path[PATH_SIZE];
    int error = get_path(path_address, path);
    if (error)
        return error;

    struct arguments arguments;
    if (!arguments_init(&arguments))
        return -ENOMEM;
    error = add_arguments(&arguments, argv);
    if (!error)
        error = add_arguments(&arguments, environment);
    if (!error)
        error = process_execute(path, &arguments, frame);
    if (error)
        arguments_free(&arguments);
    return error;
}

static int sys_wait4(int pid, uintptr_t status_address, int options, uintptr_t usage)
{
    if (usage)
        return -EINVAL; // statistics, which we don't keep
    if (status_address && !user_can_access(status_address, sizeof(int), true))
        return -EFAULT;
    int status;
    int result = process_wait_for_child(pid, &status, options & WNOHANG);
    if (result > 0 && status_address)
        copy_to_program(status_address, &status, sizeof status);
    return result;
}

static int sys_kill(int pid, int signal)
{
    if (pid == -1)
        return -EINVAL; // "everything", which we don't support
    int result = process_signal(pid == 0 ? -current->group : pid, signal);
    return result < 0 ? result : 0;
}

// A signal can only be ignored or have its normal effect, which is to end the program.
// Calling a function in the program isn't supported.
static int sys_rt_sigaction(int signal, uintptr_t new_address, uintptr_t old_address)
{
    if (signal <= 0 || signal >= SIGNAL_COUNT)
        return -EINVAL;
    uint32_t bit = 1u << signal;
    struct signal_action old = { .handler = current->ignored_signals & bit ? SIG_IGN : SIG_DFL };

    if (new_address) {
        struct signal_action new;
        if (copy_from_program(&new, new_address, sizeof new) < 0)
            return -EFAULT;
        if (signal == SIGKILL || (new.handler != SIG_DFL && new.handler != SIG_IGN))
            return -EINVAL;
        if (new.handler == SIG_IGN)
            current->ignored_signals |= bit;
        else
            current->ignored_signals &= ~bit;
    }
    return old_address ? copy_to_program(old_address, &old, sizeof old) : 0;
}

// Unlike the others, this doesn't report errors. If the heap can't end where the program
// asked, it stays as it was, and the program can tell from the result.
static int sys_brk(uintptr_t end)
{
    process_set_heap_end(end);
    return current->heap_end;
}

// The C library keeps what belongs to a thread in one place, and expects its address in a
// register that programs can read but only the kernel is supposed to change.
static int sys_set_tls(uint32_t value)
{
    current->thread_pointer = value;
    cpu_set_thread_pointer(value);
    return 0;
}

static int sys_process_info(unsigned slot, uintptr_t result)
{
    struct process_info info;
    if (!process_get_info(slot, &info))
        return 0;
    int error = copy_to_program(result, &info, sizeof info);
    return error ? error : 1;
}

static int sys_crash(int how)
{
    volatile uintptr_t address = how == 3 ? (uintptr_t)sys_crash : 0;

    if (how == 1)
        __builtin_trap(); // an instruction that is guaranteed to be undefined
    else if (how == 2)
        (void)*(volatile uint32_t *)address; // read through a null pointer
    else if (how == 3)
        *(volatile uint32_t *)address = 0; // overwrite the kernel's code
    return -EINVAL;
}

int system_call(struct trap_frame *frame)
{
    uint32_t *r = frame->r;

    switch (r[7]) {
    case SYS_READ:           return sys_read(r[0], r[1], r[2]);
    case SYS_WRITE:          return sys_write(r[0], r[1], r[2]);
    case SYS_READV:          return sys_readv(r[0], r[1], r[2]);
    case SYS_WRITEV:         return sys_writev(r[0], r[1], r[2]);
    case SYS_LSEEK:          return sys_lseek(r[0], r[1], r[2]);
    case SYS_LLSEEK:         return sys_llseek(r[0], r[1], r[2], r[3], r[4]);
    case SYS_OPEN:           return sys_open(r[0], r[1]);
    case SYS_CLOSE:          return sys_close(r[0]);
    case SYS_DUP:            return sys_dup(r[0]);
    case SYS_DUP2:           return sys_dup2(r[0], r[1]);
    case SYS_DUP3:           return sys_dup3(r[0], r[1], r[2]);
    case SYS_PIPE:           return sys_pipe2(r[0], 0);
    case SYS_PIPE2:          return sys_pipe2(r[0], r[1]);
    case SYS_FCNTL64:        return sys_fcntl64(r[0], r[1], r[2]);
    case SYS_IOCTL:          return sys_ioctl(r[0], r[1], r[2]);
    case SYS_STATX:          return sys_statx(r[0], r[1], r[2], r[4]);
    case SYS_GETDENTS64:     return sys_getdents64(r[0], r[1], r[2]);
    case SYS_UNLINK:         return sys_unlink(r[0]);
    case SYS_RMDIR:          return sys_rmdir(r[0]);
    case SYS_MKDIR:          return sys_mkdir(r[0]);
    case SYS_RENAME:         return sys_rename(r[0], r[1]);
    case SYS_CHDIR:          return sys_chdir(r[0]);
    case SYS_GETCWD:         return sys_getcwd(r[0], r[1]);

    case SYS_CLOCK_GETTIME64: return sys_clock_gettime64(r[0], r[1]);
    case SYS_NANOSLEEP:       return sys_nanosleep(r[0]);

    case SYS_EXIT:
    case SYS_EXIT_GROUP:      process_end((r[0] & 0xFF) << 8);
    case SYS_GETPID:
    case SYS_SET_TID_ADDRESS: return current->pid;
    case SYS_GETPPID:         return current->parent ? current->parent->pid : 0;
    case SYS_FORK:            return process_fork(frame);
    case SYS_EXECVE:          return sys_execve(r[0], r[1], r[2], frame);
    case SYS_WAIT4:           return sys_wait4(r[0], r[1], r[2], r[3]);
    case SYS_KILL:            return sys_kill(r[0], r[1]);
    case SYS_RT_SIGACTION:    return sys_rt_sigaction(r[0], r[1], r[2]);
    case SYS_SETPGID:         return process_set_group(r[0], r[1]);
    case SYS_BRK:             return sys_brk(r[0]);
    case SYS_SET_TLS:         return sys_set_tls(r[0]);

    case SYS_PROCESS_INFO:    return sys_process_info(r[0], r[1]);
    case SYS_FREE_PAGES:      return pages_available();
    case SYS_CRASH:           return sys_crash(r[0]);

    default: return -ENOSYS;
    }
}
