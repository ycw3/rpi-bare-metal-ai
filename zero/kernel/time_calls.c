// System calls about time.

#include <stdbool.h>

#include "hal.h"
#include "kerrno.h"
#include "linux.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

#define MICROSECONDS_PER_SECOND 1000000

static bool is_supported(int clock)
{
    return clock == CLOCK_REALTIME || clock == CLOCK_MONOTONIC;
}

// The Pi has no clock that keeps running while it is off, so every clock starts at 0 when
// it is turned on. For the one that knows the date, that means 1970.
int sys_clock_gettime64(int clock, uintptr_t result)
{
    if (!is_supported(clock))
        return -EINVAL;
    uint64_t now = timer_us();
    struct time64 time = {
        .seconds = now / MICROSECONDS_PER_SECOND,
        .nanoseconds = now % MICROSECONDS_PER_SECOND * 1000,
    };
    return copy_to_program(result, &time, sizeof time);
}

int sys_clock_getres(int clock, uintptr_t result)
{
    if (!is_supported(clock))
        return -EINVAL;
    struct time32 time = { .nanoseconds = 1000 };
    return result ? copy_to_program(result, &time, sizeof time) : 0;
}

static int sleep(int clock, int flags, struct time64 time)
{
    if (!is_supported(clock) || time.seconds < 0 || time.nanoseconds < 0
        || time.nanoseconds >= 1000000000)
        return -EINVAL;
    // Longer than the Pi will ever be on. Without a limit, the sum could be too big.
    if (time.seconds > INT32_MAX)
        time.seconds = INT32_MAX;
    uint64_t us = (uint64_t)time.seconds * MICROSECONDS_PER_SECOND
                + ((uint32_t)time.nanoseconds + 999) / 1000; // never less than asked
    return process_sleep_until(flags & TIMER_ABSTIME ? us : timer_us() + us);
}

int sys_nanosleep(uintptr_t request)
{
    return sys_clock_nanosleep(CLOCK_MONOTONIC, 0, request);
}

int sys_clock_nanosleep(int clock, int flags, uintptr_t request)
{
    struct time32 time;
    if (copy_from_program(&time, request, sizeof time) < 0)
        return -EFAULT;
    return sleep(clock, flags, (struct time64){ time.seconds, time.nanoseconds });
}

int sys_clock_nanosleep_time64(int clock, int flags, uintptr_t request)
{
    struct time64 time;
    if (copy_from_program(&time, request, sizeof time) < 0)
        return -EFAULT;
    return sleep(clock, flags, time);
}
