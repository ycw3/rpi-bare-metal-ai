#include "poll.h"

#include "arch/cpu.h"
#include "hal.h"
#include "kerrno.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

// Everyone who waits here wakes up when anything happens to any file, and looks whether it
// was one of theirs. With as few threads as we have, that is good enough.
static volatile unsigned changes;

void poll_changed(void)
{
    changes++;
    threads_wake((const void *)&changes);
}

// What can be done with a file right now without having to wait.
static int find_events(int fd)
{
    struct file *file = get_file(fd);
    if (!file)
        return POLLNVAL;
    return file->operations->poll ? file->operations->poll(file) : POLLIN | POLLOUT;
}

// Checks all of the files once. Returns how many are ready.
static int check(struct poll_request *requests, unsigned count)
{
    int ready = 0;
    for (unsigned i = 0; i < count; i++) {
        struct poll_request *request = &requests[i];
        // These are reported even if the program didn't ask for them.
        int wanted = request->wanted | POLLERR | POLLHUP | POLLNVAL;
        request->found = request->fd < 0 ? 0 : find_events(request->fd) & wanted;
        ready += request->found != 0;
    }
    return ready;
}

int sys_poll(uintptr_t address, unsigned count, int milliseconds)
{
    struct poll_request requests[MAX_FDS * 2];
    if (count > sizeof requests / sizeof requests[0])
        return -EINVAL;
    if (copy_from_program(requests, address, count * sizeof requests[0]) < 0)
        return -EFAULT;

    uint64_t end = milliseconds > 0 ? timer_us() + milliseconds * 1000ull : 0;
    int ready;
    for (;;) {
        unsigned changes_before = changes;
        ready = check(requests, count);
        if (ready || milliseconds == 0 || (end && timer_us() >= end))
            break;

        // Something may have happened during the check, after we looked at that file.
        bool undisturbed = true;
        uint32_t before = cpu_interrupts_block();
        if (changes == changes_before)
            undisturbed = thread_wait_until((const void *)&changes, end);
        cpu_interrupts_restore(before);
        if (!undisturbed)
            return -EINTR;
    }
    return copy_to_program(address, requests, count * sizeof requests[0]) < 0 ? -EFAULT : ready;
}
