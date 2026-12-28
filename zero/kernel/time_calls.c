// System calls about time.

#include "hal.h"
#include "kerrno.h"
#include "linux.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

#define MICROSECONDS_PER_SECOND 1000000

// The Pi has no clock that keeps running while it is off, so every clock starts at 0 when
// it is turned on. For the one that knows the date, that means 1970.
int sys_clock_gettime64(int clock, uintptr_t result)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)
        return -EINVAL;
    uint64_t now = timer_us();
    struct time64 time = {
        .seconds = now / MICROSECONDS_PER_SECOND,
        .nanoseconds = now % MICROSECONDS_PER_SECOND * 1000,
    };
    return copy_to_program(result, &time, sizeof time);
}

int sys_nanosleep(uintptr_t request)
{
    struct time32 time;
    if (copy_from_program(&time, request, sizeof time) < 0)
        return -EFAULT;
    if (time.seconds < 0 || time.nanoseconds < 0 || time.nanoseconds >= 1000000000)
        return -EINVAL;
    uint64_t us = (uint64_t)time.seconds * MICROSECONDS_PER_SECOND
                + (time.nanoseconds + 999) / 1000; // never sleep less than asked
    return process_sleep_until(timer_us() + us);
}
