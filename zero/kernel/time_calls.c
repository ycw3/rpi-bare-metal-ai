// System calls about time.

#include <stdbool.h>

#include "arch/cpu.h"
#include "hal.h"
#include "kerrno.h"
#include "linux.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

#define MICROSECONDS_PER_SECOND 1000000

static struct time64 from_microseconds(uint64_t us)
{
    return (struct time64){ us / MICROSECONDS_PER_SECOND, us % MICROSECONDS_PER_SECOND * 1000 };
}

// The Pi has no clock that keeps running while it is off, so these two start at 0 when it is
// turned on. For the one that knows the date, that means 1970.
static bool is_normal(int clock)
{
    return clock == CLOCK_REALTIME || clock == CLOCK_MONOTONIC;
}

static bool is_supported(int clock)
{
    return is_normal(clock) || clock == CLOCK_PROCESS_CPU || clock == CLOCK_THREAD_CPU;
}

int sys_clock_gettime64(int clock, uintptr_t result)
{
    if (!is_supported(clock))
        return -EINVAL;
    thread_count_time();
    uint64_t us = clock == CLOCK_PROCESS_CPU ? current->cpu_time
                : clock == CLOCK_THREAD_CPU ? current_thread->cpu_time : timer_us();
    struct time64 time = from_microseconds(us);
    return copy_to_program(result, &time, sizeof time);
}

int sys_clock_getres(int clock, uintptr_t result)
{
    if (!is_supported(clock))
        return -EINVAL;
    struct time32 time = { .nanoseconds = 1000 };
    return result ? copy_to_program(result, &time, sizeof time) : 0;
}

static int to_microseconds(struct time64 time, uint64_t *result)
{
    if (time.seconds < 0 || time.nanoseconds < 0 || time.nanoseconds >= 1000000000)
        return -EINVAL;
    // Longer than the Pi will ever be on. Without a limit, the sum could be too big.
    if (time.seconds > INT32_MAX)
        time.seconds = INT32_MAX;
    *result = (uint64_t)time.seconds * MICROSECONDS_PER_SECOND
            + ((uint32_t)time.nanoseconds + 999) / 1000; // never less than asked
    return 0;
}

int get_end_time(uintptr_t address, uint64_t *end)
{
    struct time32 time;
    if (copy_from_program(&time, address, sizeof time) < 0)
        return -EFAULT;
    uint64_t us;
    int error = to_microseconds((struct time64){ time.seconds, time.nanoseconds }, &us);
    if (error)
        return error;
    *end = timer_us() + us;
    return 0;
}

// Returns -EINTR if a signal ends this early. Then *time becomes how much was left.
static int sleep(int clock, int flags, struct time64 *time)
{
    uint64_t us;
    int error = is_normal(clock) ? to_microseconds(*time, &us) : -EINVAL;
    if (error)
        return error;
    uint64_t end = flags & TIMER_ABSTIME ? us : timer_us() + us;
    int result = thread_sleep_until(end);
    uint64_t now = timer_us();
    *time = from_microseconds(now < end ? end - now : 0);
    return result;
}

int sys_nanosleep(uintptr_t request, uintptr_t remaining)
{
    return sys_clock_nanosleep(CLOCK_MONOTONIC, 0, request, remaining);
}

int sys_clock_nanosleep(int clock, int flags, uintptr_t request, uintptr_t remaining)
{
    struct time32 time;
    if (copy_from_program(&time, request, sizeof time) < 0)
        return -EFAULT;
    struct time64 left = { time.seconds, time.nanoseconds };
    int result = sleep(clock, flags, &left);
    time = (struct time32){ left.seconds, left.nanoseconds };
    if (result == -EINTR && remaining && !(flags & TIMER_ABSTIME)
        && copy_to_program(remaining, &time, sizeof time) < 0)
        return -EFAULT;
    return result;
}

int sys_clock_nanosleep_time64(int clock, int flags, uintptr_t request, uintptr_t remaining)
{
    struct time64 time;
    if (copy_from_program(&time, request, sizeof time) < 0)
        return -EFAULT;
    int result = sleep(clock, flags, &time);
    if (result == -EINTR && remaining && !(flags & TIMER_ABSTIME)
        && copy_to_program(remaining, &time, sizeof time) < 0)
        return -EFAULT;
    return result;
}

// Alarms: a signal at a certain time. processes_tick() sends it.

int sys_getitimer(int kind, uintptr_t result)
{
    if (kind != ITIMER_REAL)
        return -EINVAL;
    uint32_t before = cpu_interrupts_block(); // the alarm could go off right now
    uint64_t now = timer_us();
    uint64_t left = current->alarm_at > now ? current->alarm_at - now
                  : current->alarm_at ? 1 : 0; // it goes off with the next tick
    uint64_t interval = current->alarm_interval;
    cpu_interrupts_restore(before);

    struct alarm_time time = {
        .interval_seconds = interval / MICROSECONDS_PER_SECOND,
        .interval_microseconds = interval % MICROSECONDS_PER_SECOND,
        .value_seconds = left / MICROSECONDS_PER_SECOND,
        .value_microseconds = left % MICROSECONDS_PER_SECOND,
    };
    return copy_to_program(result, &time, sizeof time);
}

int sys_setitimer(int kind, uintptr_t new_address, uintptr_t old_address)
{
    struct alarm_time new;
    if (kind != ITIMER_REAL)
        return -EINVAL;
    if (copy_from_program(&new, new_address, sizeof new) < 0)
        return -EFAULT;
    if (new.interval_microseconds < 0 || new.value_microseconds < 0
        || new.interval_microseconds >= MICROSECONDS_PER_SECOND
        || new.value_microseconds >= MICROSECONDS_PER_SECOND
        || new.interval_seconds < 0 || new.value_seconds < 0)
        return -EINVAL;
    uint64_t interval = (uint64_t)new.interval_seconds * MICROSECONDS_PER_SECOND
             + new.interval_microseconds;
    uint64_t value = (uint64_t)new.value_seconds * MICROSECONDS_PER_SECOND + new.value_microseconds;

    int error = old_address ? sys_getitimer(kind, old_address) : 0;
    if (error)
        return error;
    uint32_t before = cpu_interrupts_block();
    current->alarm_at = value ? timer_us() + value : 0;
    current->alarm_interval = interval;
    cpu_interrupts_restore(before);
    return 0;
}
