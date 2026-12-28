#include "syscall.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/mmu.h"
#include "console.h"
#include "hal.h"
#include "kerrno.h"
#include "process.h"
#include "syscalls.h"
#include "tty.h"

// Programs pass us addresses, and may pass wrong ones, by mistake or on purpose.
// If we used them unchecked, any program could crash the kernel, or have it read
// and write memory that the program itself can't. So this checks that the program
// could access every page of the range.
static bool user_can_access(uintptr_t start, size_t size, bool for_writing)
{
    if (size == 0)
        return true;
    if (start < USER_START || start >= USER_END || size > USER_END - start)
        return false;
    for (uintptr_t page = PAGE_ROUND_DOWN(start); page < start + size; page += PAGE_SIZE) {
        if (!mmu_find(current->page_table, page, for_writing))
            return false;
    }
    return true;
}

static int sys_read(int fd, uintptr_t buffer, size_t size)
{
    if (fd != 0)
        return -EBADF;
    if (!user_can_access(buffer, size, true))
        return -EFAULT;
    return tty_read((char *)buffer, size);
}

static int sys_write(int fd, uintptr_t buffer, size_t size)
{
    if (fd != 1 && fd != 2)
        return -EBADF;
    if (!user_can_access(buffer, size, false))
        return -EFAULT;
    for (size_t i = 0; i < size; i++)
        console_putc(((const char *)buffer)[i]);
    return size;
}

static int sys_uptime(uintptr_t result)
{
    if (!user_can_access(result, sizeof(uint64_t), true))
        return -EFAULT;
    *(uint64_t *)result = timer_us();
    return 0;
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
    case SYS_EXIT:   process_exit(r[0]);
    case SYS_READ:   return sys_read(r[0], r[1], r[2]);
    case SYS_WRITE:  return sys_write(r[0], r[1], r[2]);
    case SYS_GETPID: return current->pid;
    case SYS_SLEEP:  process_sleep_until(timer_us() + r[0] * 1000ull); return 0;
    case SYS_UPTIME: return sys_uptime(r[0]);
    case SYS_CRASH:  return sys_crash(r[0]);
    default:         return -ENOSYS;
    }
}
