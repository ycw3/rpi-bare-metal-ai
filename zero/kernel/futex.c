// Futexes: how threads wait for each other. "Futex" is short for "fast user-space mutex".
//
// Locks are ordinary variables in the program. As long as nobody has to wait, the C library
// takes and releases them with a few instructions, and the kernel doesn't even know that
// they exist. Only when a lock is taken does a thread ask the kernel to let it sleep until
// the variable changes, and whoever changes it says so.

#include "arch/mmu.h"
#include "hal.h"
#include "kerrno.h"
#include "linux.h"
#include "process.h"
#include "system_calls.h"

// The event to wait for is the place in memory where the variable really is. Returns NULL
// if the program can't read it.
static uint32_t *find_variable(uintptr_t address)
{
    uint8_t *page = mmu_find(current->page_table, address, false);
    return page && address % sizeof(uint32_t) == 0
        ? (uint32_t *)(page + address % PAGE_SIZE) : NULL;
}

static int futex_wait(uintptr_t address, uint32_t value, uintptr_t time_address)
{
    uint64_t end = 0; // never
    int error = time_address ? get_end_time(time_address, &end) : 0;
    if (error)
        return error;
    const uint32_t *variable = find_variable(address);
    if (!variable)
        return -EFAULT;

    // The program has already looked at the variable, but it may have changed since. From
    // here until this thread waits, no other can run, so nothing is missed.
    if (*variable != value)
        return -EAGAIN;
    bool undisturbed = thread_wait_until(variable, end);
    if (!current_thread->waiting_for)
        return 0; // somebody has called futex_wake()
    if (!undisturbed)
        return end ? -EINTR : -ERESTART;
    // Without a reason, the program looks at the variable again and comes back.
    return end && timer_us() >= end ? -ETIMEDOUT : 0;
}

int futex_wake(uintptr_t address, int count)
{
    const uint32_t *variable = find_variable(address);
    return variable ? threads_wake_some(variable, count) : -EFAULT;
}

// Wakes some threads, and makes some others wait for another variable instead. When many
// threads wait until they can all continue, but then need the same lock, this lets them
// queue up for the lock without waking up first.
static int futex_requeue(uintptr_t address, int count, uintptr_t other_address, int moved_count)
{
    const uint32_t *variable = find_variable(address);
    const uint32_t *other = find_variable(other_address);
    if (!variable || !other)
        return -EFAULT;
    int woken = threads_wake_some(variable, count);
    return woken + threads_move(variable, other, moved_count);
}

int sys_futex(uintptr_t address, int operation, uint32_t value, uintptr_t time_or_count,
              uintptr_t other_address)
{
    switch (operation & ~FUTEX_PRIVATE) {
    case FUTEX_WAIT:    return futex_wait(address, value, time_or_count);
    case FUTEX_WAKE:    return futex_wake(address, value);
    case FUTEX_REQUEUE: return futex_requeue(address, value, other_address, time_or_count);
    default:            return -ENOSYS;
    }
}
