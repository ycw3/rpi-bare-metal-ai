// Checks that signals behave the way POSIX says.

#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
#include <ucontext.h>

#include "check.h"

static volatile sig_atomic_t calls, last_signal;

static void count_call(int signal)
{
    calls++;
    last_signal = signal;
}

static void set_action(int signal, void (*function)(int), int flags)
{
    struct sigaction action = { .sa_handler = function, .sa_flags = flags };
    sigaction(signal, &action, NULL);
    calls = 0;
}

static sigset_t set_of(int signal)
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, signal);
    return set;
}

static void test_actions(void)
{
    struct sigaction old;
    set_action(SIGUSR1, count_call, SA_RESTART);
    CHECK(sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_handler == count_call);
    CHECK(old.sa_flags & SA_RESTART);
    CHECK(raise(SIGUSR1) == 0 && calls == 1 && last_signal == SIGUSR1);
    CHECK(kill(getpid(), SIGUSR1) == 0 && calls == 2);

    set_action(SIGUSR1, SIG_IGN, 0);
    CHECK(raise(SIGUSR1) == 0 && calls == 0);
    set_action(SIGCHLD, SIG_DFL, 0); // which is the same as ignoring it
    CHECK(raise(SIGCHLD) == 0);

    set_action(SIGUSR1, count_call, SA_RESETHAND);
    raise(SIGUSR1);
    CHECK(calls == 1 && sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_handler == SIG_DFL);

    CHECK_ERROR(sigaction(SIGKILL, &old, NULL), EINVAL);
    CHECK_ERROR(sigaction(0, NULL, &old), EINVAL);
    CHECK_ERROR(sigaction(1000, NULL, &old), EINVAL);
    CHECK_ERROR(kill(getpid(), 1000), EINVAL);
}

static void test_blocking(void)
{
    sigset_t set = set_of(SIGUSR1), old, pending;
    set_action(SIGUSR1, count_call, 0);
    CHECK(sigprocmask(SIG_BLOCK, &set, &old) == 0 && !sigismember(&old, SIGUSR1));
    raise(SIGUSR1);
    raise(SIGUSR1); // only counts once
    CHECK(calls == 0 && sigpending(&pending) == 0 && sigismember(&pending, SIGUSR1));
    CHECK(sigprocmask(SIG_UNBLOCK, &set, NULL) == 0 && calls == 1);
    CHECK(sigpending(&pending) == 0 && !sigismember(&pending, SIGUSR1));

    // Ignoring it throws away one that is waiting.
    sigprocmask(SIG_BLOCK, &set, NULL);
    raise(SIGUSR1);
    set_action(SIGUSR1, SIG_IGN, 0);
    set_action(SIGUSR1, count_call, 0);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    CHECK(calls == 0);

    // Waiting for one that arrived earlier.
    sigset_t nothing;
    sigemptyset(&nothing);
    sigprocmask(SIG_BLOCK, &set, NULL);
    raise(SIGUSR1);
    CHECK_ERROR(sigsuspend(&nothing), EINTR);
    CHECK(calls == 1 && sigprocmask(SIG_BLOCK, NULL, &old) == 0 && sigismember(&old, SIGUSR1));

    // Taking one without a function being called.
    int signal = 0;
    raise(SIGUSR1);
    CHECK(sigwait(&set, &signal) == 0 && signal == SIGUSR1 && calls == 1);
    struct timespec time = { 0, 20000000 };
    CHECK_ERROR(sigtimedwait(&set, NULL, &time), EAGAIN);
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        usleep(20000);
        kill(parent, SIGUSR1);
        _exit(0);
    }
    siginfo_t info;
    CHECK(sigwaitinfo(&set, &info) == SIGUSR1 && info.si_signo == SIGUSR1 && calls == 1);
    waitpid(pid, NULL, 0);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
}

static volatile sig_atomic_t depth, deepest;

static void raise_other(int signal)
{
    if (++depth > deepest)
        deepest = depth;
    if (calls++ < 3)
        raise(signal == SIGUSR1 ? SIGUSR2 : SIGUSR1);
    depth--;
}

static void test_nesting(void)
{
    // While a function runs, its own signal has to wait, but the other one doesn't.
    set_action(SIGUSR1, raise_other, 0);
    set_action(SIGUSR2, raise_other, 0);
    raise(SIGUSR1);
    CHECK(calls == 4 && deepest == 2 && depth == 0);

    // It can also have the other one wait...
    struct sigaction action = { .sa_handler = raise_other, .sa_mask = set_of(SIGUSR2) };
    sigaction(SIGUSR1, &action, NULL);
    calls = 2;
    deepest = 0;
    raise(SIGUSR1);
    CHECK(calls == 4 && deepest == 1);

    // ...or not even its own.
    action = (struct sigaction){ .sa_handler = raise_other, .sa_flags = SA_NODEFER };
    sigaction(SIGUSR1, &action, NULL);
    sigaction(SIGUSR2, &action, NULL);
    calls = deepest = 0;
    raise(SIGUSR1);
    CHECK(calls == 4 && deepest == 4);
}

// Faults

static int *volatile nowhere = (int *)0x100; // volatile hides it from the compiler
static volatile char *page;
static siginfo_t fault;
static sigjmp_buf escape;

static void allow_page(int signal, siginfo_t *info, void *context)
{
    (void)signal;
    uintptr_t pc = ((ucontext_t *)context)->uc_mcontext.arm_pc;
    calls += pc >= 0x40000000 && pc < (uintptr_t)page;
    fault = *info;
    mprotect((void *)page, 4096, PROT_READ | PROT_WRITE);
}

static void jump_away(int signal)
{
    siglongjmp(escape, signal);
}

static void skip_instruction(int signal, siginfo_t *info, void *context)
{
    (void)signal, (void)info;
    ((ucontext_t *)context)->uc_mcontext.arm_pc += 4;
    ((ucontext_t *)context)->uc_mcontext.arm_r0 = 42;
}

static void test_faults(void)
{
    page = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    // Fix the problem, and the same instruction runs again and works.
    struct sigaction action = { .sa_sigaction = allow_page, .sa_flags = SA_SIGINFO };
    sigaction(SIGSEGV, &action, NULL);
    calls = 0;
    page[5] = 'x';
    CHECK(calls == 1 && page[5] == 'x' && fault.si_signo == SIGSEGV);
    CHECK(fault.si_addr == page + 5 && fault.si_code == SEGV_ACCERR);
    munmap((void *)page, 4096);

    // Leave through the back door. sigsetjmp() remembers that SIGSEGV wasn't blocked.
    set_action(SIGSEGV, jump_away, 0);
    for (volatile int i = 0; i < 2; i++) {
        volatile int result = sigsetjmp(escape, 1);
        if (result == 0)
            *nowhere = 1;
        CHECK(result == SIGSEGV);
    }

    // Continue somewhere else, with another value in a register.
    action.sa_sigaction = skip_instruction;
    sigaction(SIGILL, &action, NULL);
    register int r0 __asm__("r0") = 1;
    __asm__ volatile(".word 0xE7F000F0" : "+r"(r0)); // always undefined
    int value = r0;
    CHECK(value == 42);

    set_action(SIGSEGV, SIG_DFL, 0);
    set_action(SIGILL, SIG_DFL, 0);
}

static int child_blocks_its_own_fault(void)
{
    set_action(SIGSEGV, count_call, 0);
    sigset_t set = set_of(SIGSEGV);
    sigprocmask(SIG_BLOCK, &set, NULL);
    *nowhere = 1;
    return 0;
}

static int child_uses_all_its_stack(void)
{
    set_action(SIGSEGV, count_call, 0);
    __asm__ volatile("mov sp, #0x40000000\n\tpush {r0}"); // no room for the function either
    return 0;
}

// System calls that are interrupted

static int milliseconds_since(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000;
}

static void set_alarm(int milliseconds, int interval)
{
    struct itimerval time = { { 0, interval * 1000 }, { 0, milliseconds * 1000 } };
    setitimer(ITIMER_REAL, &time, NULL);
}

static void test_interruptions(void)
{
    int fds[2];
    char c;
    CHECK(pipe(fds) == 0);

    set_action(SIGALRM, count_call, 0);
    set_alarm(30, 0);
    CHECK_ERROR(read(fds[0], &c, 1), EINTR);
    CHECK(calls == 1);

    // With SA_RESTART, the program doesn't notice.
    pid_t pid = fork();
    if (pid == 0) {
        usleep(100000);
        write(fds[1], "x", 1);
        _exit(3);
    }
    set_action(SIGALRM, count_call, SA_RESTART);
    set_alarm(20, 20);
    CHECK(read(fds[0], &c, 1) == 1 && c == 'x' && calls >= 2);
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WEXITSTATUS(status) == 3);
    set_alarm(0, 0);

    // Sleeping always ends early, and says how much was left.
    set_action(SIGALRM, count_call, SA_RESTART);
    set_alarm(30, 0);
    struct timespec start, time = { 2, 0 }, left;
    clock_gettime(CLOCK_MONOTONIC, &start);
    CHECK_ERROR(nanosleep(&time, &left), EINTR);
    int elapsed = milliseconds_since(&start);
    CHECK(calls == 1 && elapsed >= 30 && elapsed < 1500);
    int remaining = left.tv_sec * 1000 + left.tv_nsec / 1000000;
    CHECK(remaining > 500 && remaining <= 1970);

    set_alarm(30, 0);
    CHECK_ERROR(pause(), EINTR);

    CHECK(alarm(100) == 0 && alarm(0) == 100);
    struct itimerval now;
    CHECK(getitimer(ITIMER_REAL, &now) == 0 && now.it_value.tv_sec == 0);
    CHECK_ERROR(setitimer(ITIMER_VIRTUAL, &now, NULL), EINVAL);
    close(fds[0]);
    close(fds[1]);
}

// A signal can arrive between any two instructions. None of the registers may change.

static void change_registers(int signal)
{
    count_call(signal);
    __asm__ volatile("mov r0, #0\n\tmov r1, #0\n\tmov r2, #0\n\tmov r3, #0\n\t"
                     "mov r12, #0\n\tmov lr, #0\n\tcmp r0, #1"
                     : : : "r0", "r1", "r2", "r3", "r12", "lr", "cc");
}

// Puts a different number in each register, and checks them again and again. Returns 1 if
// they are always right.
static int registers_stay_the_same(void)
{
    register int result __asm__("r0");
    __asm__ volatile(
        "mov r0, #10\n\tmov r1, #11\n\tmov r2, #12\n\tmov r3, #13\n\tmov r4, #14\n\t"
        "mov r5, #15\n\tmov r6, #16\n\tmov r7, #17\n\tmov r8, #18\n\tmov r9, #19\n\t"
        "mov r10, #20\n\tmov r11, #21\n\tmov r12, #22\n\tmov lr, #0x200000\n"
        "1:\n\t"
        "cmp r0, #10\n\tcmpeq r1, #11\n\tcmpeq r2, #12\n\tcmpeq r3, #13\n\t"
        "cmpeq r4, #14\n\tcmpeq r5, #15\n\tcmpeq r6, #16\n\tcmpeq r7, #17\n\t"
        "cmpeq r8, #18\n\tcmpeq r9, #19\n\tcmpeq r10, #20\n\tcmpeq r11, #21\n\t"
        "cmpeq r12, #22\n\tbne 2f\n\t"
        "subs lr, lr, #1\n\tbne 1b\n"
        "2:\n\t"
        "moveq r0, #1\n\tmovne r0, #0"
        : "=r"(result) : : "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10",
          "r11", "r12", "lr", "cc");
    return result;
}

static void test_registers(void)
{
    set_action(SIGALRM, change_registers, 0);
    set_alarm(10, 10);
    int works = 1;
    while (works && calls < 20)
        works = registers_stay_the_same();
    set_alarm(0, 0);
    CHECK(works && calls >= 20);
}

// Children

static volatile pid_t ended_child;

static void collect_child(int signal)
{
    (void)signal;
    int before = errno;
    ended_child = waitpid(-1, NULL, WNOHANG);
    errno = before;
}

static int child_checks_inheritance(void)
{
    // Functions are inherited, but not signals that were waiting, and not the alarm.
    sigset_t pending;
    struct sigaction action;
    struct itimerval time;
    sigpending(&pending);
    sigaction(SIGUSR1, NULL, &action);
    getitimer(ITIMER_REAL, &time);
    return !sigismember(&pending, SIGUSR1) && action.sa_handler == count_call
        && time.it_value.tv_sec == 0 && time.it_value.tv_usec == 0;
}

static int child_runs_program(void)
{
    set_action(SIGUSR1, count_call, 0);
    set_action(SIGUSR2, SIG_IGN, 0);
    execl("/bin/signaltest", "signaltest", "after-exec", NULL);
    return 99;
}

static int after_exec(void)
{
    struct sigaction action;
    sigaction(SIGUSR1, NULL, &action);
    int is_default = action.sa_handler == SIG_DFL;
    sigaction(SIGUSR2, NULL, &action);
    return is_default && action.sa_handler == SIG_IGN;
}

static void test_children(void)
{
    set_action(SIGCHLD, collect_child, 0);
    sigset_t set = set_of(SIGCHLD), old;
    sigprocmask(SIG_BLOCK, &set, &old);
    pid_t pid = fork();
    if (pid == 0)
        _exit(0);
    sigsuspend(&old);
    CHECK(ended_child == pid);
    sigprocmask(SIG_SETMASK, &old, NULL);

    // Whoever ignores the end of its children doesn't have to wait for them.
    set_action(SIGCHLD, SIG_IGN, 0);
    pid = fork();
    if (pid == 0)
        _exit(0);
    CHECK_ERROR(waitpid(pid, NULL, 0), ECHILD);
    set_action(SIGCHLD, SIG_DFL, 0);

    set_action(SIGUSR1, count_call, 0);
    set = set_of(SIGUSR1);
    sigprocmask(SIG_BLOCK, &set, NULL);
    raise(SIGUSR1);
    alarm(100);
    int status = run(child_checks_inheritance);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);
    alarm(0);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    status = run(child_runs_program);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 1);

    status = run(child_blocks_its_own_fault);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    status = run(child_uses_all_its_stack);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
}

// "signaltest read" repeats a line that the user types, while signals keep arriving.
static int read_line(void)
{
    char line[256];
    set_action(SIGALRM, count_call, SA_RESTART);
    set_alarm(20, 20);
    if (!fgets(line, sizeof line, stdin))
        return 1;
    printf("%s", line);
    return calls < 5;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "after-exec") == 0)
        return after_exec();
    if (argc > 1 && strcmp(argv[1], "read") == 0)
        return read_line();
    test_actions();
    test_blocking();
    test_nesting();
    test_faults();
    test_interruptions();
    test_registers();
    test_children();
    return report_checks();
}
