#include "signals.h"

#include "arch/cpu.h"
#include "arch/floats.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

// A set of signals is a number with one bit for each, starting with signal 1.
#define BIT(signal) (1ull << ((signal) - 1))

// These always work, so the program can't block them or choose what they do.
#define UNSTOPPABLE (BIT(SIGKILL) | BIT(SIGSTOP))

// By default, nothing happens for these.
#define HARMLESS (BIT(SIGCHLD) | BIT(SIGCONT) | BIT(SIGSTOP) | BIT(SIGTSTP) | BIT(SIGTTIN) \
                  | BIT(SIGTTOU) | BIT(SIGURG) | BIT(SIGWINCH))

static int first_signal(uint64_t set)
{
    return __builtin_ctzll(set) + 1;
}

static bool is_ignored(const struct process *process, int signal)
{
    uint32_t handler = process->signal_actions[signal].handler;
    return handler == SIG_IGN
        || (handler == SIG_DFL && (process->is_protected || (HARMLESS & BIT(signal))));
}

// Sending

// Whether this thread would do something about a signal right away.
static bool can_take(const struct thread *thread, int signal)
{
    return (~thread->blocked_signals | thread->awaited_signals) & BIT(signal);
}

static void wake_up(struct thread *thread)
{
    if (thread->state == THREAD_WAITING)
        thread->state = THREAD_READY; // so that it finds out
}

bool signal_send(struct process *process, int signal)
{
    // It doesn't matter which thread deals with it, but one that blocks it can't.
    struct thread *thread = NULL;
    while ((thread = thread_next(process, thread)) && !can_take(thread, signal))
        ;
    // If they all block it, the program may stop ignoring it before it stops blocking it.
    if (thread && is_ignored(process, signal) && !(thread->awaited_signals & BIT(signal)))
        return false;
    process->pending_signals |= BIT(signal);
    if (thread)
        wake_up(thread);
    return true;
}

static void send_to_thread(struct thread *thread, int signal)
{
    if (is_ignored(thread->process, signal) && !(thread->blocked_signals & BIT(signal)))
        return;
    thread->pending_signals |= BIT(signal);
    if (can_take(thread, signal))
        wake_up(thread);
}

// All signals that have arrived for the current thread, or for any thread.
static uint64_t pending_signals(void)
{
    return current_thread->pending_signals | current->pending_signals;
}

// From now on, this signal is being dealt with.
static void take_signal(int signal)
{
    if (current_thread->pending_signals & BIT(signal))
        current_thread->pending_signals &= ~BIT(signal);
    else
        current->pending_signals &= ~BIT(signal);
}

// Forgets a signal, as if it had never been sent.
static void drop_signal(int signal)
{
    current->pending_signals &= ~BIT(signal);
    for (struct thread *thread = NULL; (thread = thread_next(current, thread));)
        thread->pending_signals &= ~BIT(signal);
}

bool signal_is_waiting(void)
{
    return pending_signals() & ~current_thread->blocked_signals;
}

// Changes which signals have to wait. Those that don't any more, but are ignored, are
// dropped here. So a signal that isn't blocked always does something.
static void set_blocked(uint64_t blocked)
{
    uint32_t before = cpu_interrupts_block();
    current_thread->blocked_signals = blocked & ~UNSTOPPABLE;
    uint64_t waiting = pending_signals() & ~current_thread->blocked_signals;
    for (; waiting; waiting &= waiting - 1) {
        int signal = first_signal(waiting);
        if (is_ignored(current, signal))
            drop_signal(signal);
    }
    cpu_interrupts_restore(before);
}

void signals_block_for_now(uint64_t blocked)
{
    current_thread->blocked_before = current_thread->blocked_signals;
    current_thread->has_blocked_for_now = true;
    set_blocked(blocked);
}

void signals_block_as_before(void)
{
    current_thread->has_blocked_for_now = false;
    set_blocked(current_thread->blocked_before);
}

// Calling the program's functions

// What the kernel puts on the program's stack before it calls the function. The program
// can look at it, and even change it. When the function returns, everything in the context
// goes back to the registers, so the program continues as if nothing had happened.
struct signal_frame {
    struct signal_info info;
    struct signal_context context;
};

// The bits of cpsr that belong to the program: the results of comparisons and so on.
#define CPSR_PROGRAM (0xF80F0000u | CPSR_THUMB)

static void call_handler(struct trap_frame *frame, int signal, int reason, uintptr_t address)
{
    struct signal_action *action = &current->signal_actions[signal];

    struct signal_frame saved;
    memset(&saved, 0, sizeof saved);
    saved.info = (struct signal_info){ .signal = signal, .reason = reason, .address = address };
    memcpy(saved.context.r, frame->r, sizeof saved.context.r);
    saved.context.sp = frame->user_sp;
    saved.context.lr = frame->user_lr;
    saved.context.pc = frame->pc;
    saved.context.cpsr = frame->cpsr;
    saved.context.fault_address = address;
    saved.context.blocked = current_thread->has_blocked_for_now ? current_thread->blocked_before
                                                                : current_thread->blocked_signals;
    current_thread->has_blocked_for_now = false;

    struct floats floats;
    floats_save(&floats);
    saved.context.floats.kind = SIGNAL_FLOATS_KIND;
    saved.context.floats.size = sizeof saved.context.floats;
    saved.context.floats.status = floats.status;
    memcpy(saved.context.floats.registers, floats.registers, sizeof floats.registers);
    floats_reset(); // the function doesn't expect unusual settings

    uintptr_t sp = (frame->user_sp - sizeof saved) & ~7u;
    if (copy_to_program(sp, &saved, sizeof saved) < 0)
        process_end(SIGSEGV); // there is no room on its stack

    // The function gets three arguments. Most only look at the first. When it returns, it
    // jumps to code in the C library that makes the system call SYS_SIGRETURN.
    frame->r[0] = signal;
    frame->r[1] = sp + offsetof(struct signal_frame, info);
    frame->r[2] = sp + offsetof(struct signal_frame, context);
    frame->user_sp = sp;
    frame->user_lr = action->restorer;
    frame->pc = action->handler & ~1u;
    frame->cpsr = CPSR_PROGRAM_START | (action->handler & 1 ? CPSR_THUMB : 0);

    uint64_t blocked = current_thread->blocked_signals | action->mask;
    if (!(action->flags & SA_NODEFER))
        blocked |= BIT(signal);
    if (action->flags & SA_RESETHAND)
        action->handler = SIG_DFL;
    set_blocked(blocked);
}

void signals_handle(struct trap_frame *frame, bool was_interrupted)
{
    while (signal_is_waiting()) {
        int signal = first_signal(pending_signals() & ~current_thread->blocked_signals);
        const struct signal_action *action = &current->signal_actions[signal];
        take_signal(signal);
        if (action->handler == SIG_DFL)
            process_end(signal);

        if (was_interrupted && !(action->flags & SA_RESTART)) {
            frame->pc += frame->cpsr & CPSR_THUMB ? 2 : 4;
            frame->r[0] = -EINTR;
        }
        was_interrupted = false;
        call_handler(frame, signal, 0, 0);
        // If there are more, their functions run first, "interrupting" this one before its
        // first instruction.
    }
}

bool signal_fault(struct trap_frame *frame, int signal, int reason, uintptr_t address)
{
    uint32_t handler = current->signal_actions[signal].handler;
    if (handler == SIG_DFL || handler == SIG_IGN
        || (current_thread->blocked_signals & BIT(signal)))
        return false;
    call_handler(frame, signal, reason, address);
    return true;
}

void sys_sigreturn(struct trap_frame *frame)
{
    struct signal_context context;
    if (copy_from_program(&context, frame->user_sp + offsetof(struct signal_frame, context),
                          sizeof context) < 0)
        process_end(SIGSEGV);

    memcpy(frame->r, context.r, sizeof context.r);
    frame->user_sp = context.sp;
    frame->user_lr = context.lr;
    // Programs can put anything here, so don't let them choose the CPU's mode.
    frame->cpsr = CPSR_PROGRAM_START | (context.cpsr & CPSR_PROGRAM);
    frame->pc = context.pc & (frame->cpsr & CPSR_THUMB ? ~1u : ~3u);

    struct floats floats = { .status = context.floats.status };
    memcpy(floats.registers, context.floats.registers, sizeof floats.registers);
    floats_load(&floats);
    set_blocked(context.blocked);
}

void signals_forget_handlers(void)
{
    for (int signal = 1; signal < SIGNAL_COUNT; signal++) {
        struct signal_action *action = &current->signal_actions[signal];
        uint32_t handler = action->handler == SIG_IGN ? SIG_IGN : SIG_DFL;
        *action = (struct signal_action){ .handler = handler };
    }
}

// System calls. The program says how large its sets of signals are, in case that changes
// one day.

int sys_tkill(int id, int signal)
{
    if (signal < 0 || signal >= SIGNAL_COUNT)
        return -EINVAL;
    struct thread *thread = thread_find(id);
    if (!thread)
        return -ESRCH;
    if (signal != 0) {
        uint32_t before = cpu_interrupts_block();
        send_to_thread(thread, signal);
        cpu_interrupts_restore(before);
    }
    return 0;
}

int sys_rt_sigaction(int signal, uintptr_t new_address, uintptr_t old_address, size_t set_size)
{
    if (signal <= 0 || signal >= SIGNAL_COUNT || set_size != sizeof(uint64_t))
        return -EINVAL;
    struct signal_action *action = &current->signal_actions[signal];
    struct signal_action old = *action;

    if (new_address) {
        struct signal_action new;
        if (copy_from_program(&new, new_address, sizeof new) < 0)
            return -EFAULT;
        if (UNSTOPPABLE & BIT(signal))
            return -EINVAL;
        uint32_t before = cpu_interrupts_block();
        *action = new;
        if (is_ignored(current, signal))
            drop_signal(signal);
        cpu_interrupts_restore(before);
    }
    return old_address ? copy_to_program(old_address, &old, sizeof old) : 0;
}

int sys_rt_sigprocmask(int how, uintptr_t new_address, uintptr_t old_address, size_t set_size)
{
    if (set_size != sizeof(uint64_t))
        return -EINVAL;
    uint64_t old = current_thread->blocked_signals;

    if (new_address) {
        uint64_t new;
        if (copy_from_program(&new, new_address, sizeof new) < 0)
            return -EFAULT;
        switch (how) {
        case SIG_BLOCK:   set_blocked(old | new); break;
        case SIG_UNBLOCK: set_blocked(old & ~new); break;
        case SIG_SETMASK: set_blocked(new); break;
        default:          return -EINVAL;
        }
    }
    return old_address ? copy_to_program(old_address, &old, sizeof old) : 0;
}

int sys_rt_sigpending(uintptr_t result, size_t set_size)
{
    if (set_size != sizeof(uint64_t))
        return -EINVAL;
    uint64_t pending = pending_signals() & current_thread->blocked_signals;
    return copy_to_program(result, &pending, sizeof pending);
}

// Waits until one of the program's functions has been called.
int sys_pause(void)
{
    while (thread_wait(&current->pending_signals)) // nothing but a signal ends this
        ;
    return -EINTR;
}

// The same, but blocks other signals than usual while it waits. Changing them and then
// waiting has to be a single call. Otherwise, the signal could arrive in between, and the
// program would wait for something that has already happened.
int sys_rt_sigsuspend(uintptr_t set_address, size_t set_size)
{
    uint64_t blocked;
    if (set_size != sizeof blocked)
        return -EINVAL;
    if (copy_from_program(&blocked, set_address, sizeof blocked) < 0)
        return -EFAULT;
    signals_block_for_now(blocked);
    return sys_pause();
}

// Waits for one of these signals, without calling a function for it. The program is
// supposed to have blocked them.
int sys_rt_sigtimedwait(uintptr_t set_address, uintptr_t info_address, uintptr_t time_address,
                        size_t set_size)
{
    uint64_t set;
    uint64_t end = 0; // never
    if (set_size != sizeof set)
        return -EINVAL;
    if (copy_from_program(&set, set_address, sizeof set) < 0)
        return -EFAULT;
    if (time_address) {
        int error = get_end_time(time_address, &end);
        if (error)
            return error;
    }

    uint32_t before = cpu_interrupts_block(); // some signals are sent by interrupts
    int result = 0;
    bool stop = false;
    current_thread->awaited_signals = set;
    while (!result) {
        uint64_t found = pending_signals() & set & ~UNSTOPPABLE;
        if (found) {
            result = first_signal(found);
            take_signal(result);
        } else if (stop) {
            result = -EINTR;
        } else if (end && timer_us() >= end) {
            result = -EAGAIN;
        } else {
            stop = !thread_wait_until(&current->pending_signals, end);
        }
    }
    current_thread->awaited_signals = 0;
    cpu_interrupts_restore(before);

    struct signal_info info = { .signal = result };
    if (result > 0 && info_address && copy_to_program(info_address, &info, sizeof info) < 0)
        return -EFAULT;
    return result;
}
