// Checks that programs can calculate with fractions without disturbing each other.

#include <float.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <sys/time.h>
#include <ucontext.h>

#include "check.h"

#define REGISTERS 16

// What fpscr, the unit's status register, is when a program starts.
#define DEFAULT_STATUS (1u << 24 | 1u << 25)
#define ROUND_DOWN     (2u << 22)

static uint32_t get_status(void)
{
    uint32_t status;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(status));
    return status;
}

static void set_status(uint32_t status)
{
    __asm__ volatile("vmsr fpscr, %0" : : "r"(status));
}

#define ALL_REGISTERS                                                              \
    "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "d8", "d9", "d10", "d11", "d12", \
    "d13", "d14", "d15"

// Puts a different number in each register, waits for a while, and checks whether they are
// still there.
static int registers_stay_the_same(uint32_t start, int loops)
{
    uint64_t before[REGISTERS], after[REGISTERS];
    for (uint32_t i = 0; i < REGISTERS; i++)
        before[i] = (uint64_t)(start + i) << 32 | (start * 31 + i);
    __asm__ volatile("vldmia %1, {d0-d15}\n"
                     "1:\n\t"
                     "subs %0, %0, #1\n\t"
                     "bne 1b\n\t"
                     "vstmia %2, {d0-d15}"
                     : "+r"(loops) : "r"(before), "r"(after) : "cc", "memory", ALL_REGISTERS);
    return memcmp(before, after, sizeof before) == 0;
}

static void test_calculations(void)
{
    volatile double two = 2, three = 3;
    volatile float half = 0.5f;
    CHECK(two / three > 0.6666 && two / three < 0.6667);
    CHECK((int)(three * half * 100) == 150 && (unsigned)(three * 1e9) == 3000000000u);
    CHECK(two < three && !(two > three) && -two < half);

    char text[64];
    snprintf(text, sizeof text, "%.3f %g %.2e", two / three, half, two * 1e100);
    CHECK(strcmp(text, "0.667 0.5 2.00e+100") == 0);

    // The rare cases that this CPU leaves to the kernel, unless it has the right settings.
    volatile double tiny = DBL_MIN, zero = 0;
    double nothing = zero / zero;
    CHECK(tiny / 2 == 0 && nothing != nothing && two / zero > DBL_MAX);
}

static void *check_registers_often(void *argument)
{
    uint32_t start = (uintptr_t)argument;
    int works = 1;
    for (int i = 0; i < 20; i++)
        works = works && registers_stay_the_same(start + i, 1000000);
    return works ? NULL : argument;
}

// Threads and processes that take turns while all of them use every register.
static void test_taking_turns(void)
{
    pthread_t threads[3];
    pid_t children[3];
    for (uintptr_t i = 0; i < 3; i++) {
        children[i] = fork();
        if (children[i] == 0)
            _exit(check_registers_often((void *)(1000 * (i + 1))) != NULL);
        pthread_create(&threads[i], NULL, check_registers_often, (void *)(5000 * (i + 1)));
    }
    for (int i = 0; i < 3; i++) {
        void *result = &result;
        CHECK(pthread_join(threads[i], &result) == 0 && result == NULL);
        int status = -1;
        CHECK(waitpid(children[i], &status, 0) == children[i] && status == 0);
    }
}

static volatile sig_atomic_t calls, status_was_wrong;

static void change_registers(int signal)
{
    (void)signal;
    calls++;
    status_was_wrong |= get_status() != DEFAULT_STATUS;
    uint64_t zeros[REGISTERS] = { 0 };
    __asm__ volatile("vldmia %0, {d0-d15}" : : "r"(zeros) : "memory", ALL_REGISTERS);
}

static void change_context(int signal, siginfo_t *info, void *context)
{
    (void)signal;
    (void)info;
    // This is what Linux has there: a number that says what it is, its size, the registers.
    uint32_t *floats = (uint32_t *)((ucontext_t *)context)->uc_regspace;
    CHECK(floats[0] == 0x56465001 && floats[1] == 288);
    double *registers = (double *)(floats + 2);
    CHECK(registers[8] == 1.5);
    registers[8] = 2.5;
}

static void test_signals(void)
{
    // A signal can arrive between any two instructions. The settings come back too.
    signal(SIGALRM, change_registers);
    struct itimerval often = { { 0, 10000 }, { 0, 10000 } }, never = { 0 };
    set_status(DEFAULT_STATUS | ROUND_DOWN);
    setitimer(ITIMER_REAL, &often, NULL);
    int works = 1;
    for (int i = 0; works && calls < 20; i++)
        works = registers_stay_the_same(i, 1000000);
    setitimer(ITIMER_REAL, &never, NULL);
    CHECK(works && calls >= 20 && !status_was_wrong);
    CHECK(get_status() == (DEFAULT_STATUS | ROUND_DOWN));
    set_status(DEFAULT_STATUS);

    // The function can look at the registers, and change them.
    struct sigaction action = { .sa_sigaction = change_context, .sa_flags = SA_SIGINFO };
    sigaction(SIGUSR1, &action, NULL);
    register double value __asm__("d8") = 1.5;
    __asm__ volatile("" : "+w"(value));
    register int pid __asm__("r0") = getpid();
    register int number __asm__("r1") = SIGUSR1;
    register int call __asm__("r7") = 37; // kill
    __asm__ volatile("svc #0" : "+r"(pid), "+w"(value) : "r"(number), "r"(call) : "memory");
    CHECK(value == 2.5);
}

// In a child, the registers and settings are the same as in the parent. A new program starts
// from the beginning.
static void test_new_processes(char *program)
{
    set_status(DEFAULT_STATUS | ROUND_DOWN);
    pid_t pid = fork();
    if (pid == 0) {
        if (get_status() == (DEFAULT_STATUS | ROUND_DOWN))
            execl(program, program, "after-exec", NULL);
        _exit(1);
    }
    set_status(DEFAULT_STATUS);
    int status = -1;
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
}

// longjmp() has to put d8 to d15 back. The C library only does that if the kernel says that
// they exist.
static jmp_buf target;

static __attribute__((noinline)) void change_registers_and_jump(void)
{
    uint64_t zeros[REGISTERS] = { 0 };
    __asm__ volatile("vldmia %0, {d0-d15}" : : "r"(zeros) : "memory", ALL_REGISTERS);
    longjmp(target, 1); // so this function never gets to put them back itself
}

static void test_jumping(void)
{
    double before = 1.5, after;
    __asm__ volatile("vldr d8, %0" : : "m"(before) : "d8");
    if (setjmp(target) == 0)
        change_registers_and_jump();
    __asm__ volatile("vstr d8, %0" : "=m"(after));
    CHECK(after == before);
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "after-exec") == 0)
        return get_status() != DEFAULT_STATUS;
    test_calculations();
    test_taking_turns();
    test_signals();
    test_new_processes("/bin/floattest");
    test_jumping();
    return report_checks();
}
