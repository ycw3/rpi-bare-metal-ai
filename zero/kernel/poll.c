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

// Waits until at least one of the files is ready, but only until timer_us() reaches this time,
// unless it is 0. Returns how many are ready, or -EINTR if a signal arrives first.
static int wait_for_files(struct poll_request *requests, unsigned count, uint64_t end)
{
    for (;;) {
        unsigned changes_before = changes;
        int ready = check(requests, count);
        if (ready || (end && timer_us() >= end))
            return ready;

        // Something may have happened during the check, after we looked at that file.
        bool undisturbed = true;
        uint32_t before = cpu_interrupts_block();
        if (changes == changes_before)
            undisturbed = thread_wait_until((const void *)&changes, end);
        cpu_interrupts_restore(before);
        if (!undisturbed)
            return -EINTR;
    }
}

int sys_poll(uintptr_t address, unsigned count, int milliseconds)
{
    struct poll_request requests[MAX_FDS * 2];
    if (count > sizeof requests / sizeof requests[0])
        return -EINVAL;
    if (copy_from_program(requests, address, count * sizeof requests[0]) < 0)
        return -EFAULT;
    uint64_t end = milliseconds < 0 ? 0 : timer_us() + milliseconds * 1000ull;
    int ready = wait_for_files(requests, count, end);
    if (ready < 0)
        return ready;
    return copy_to_program(address, requests, count * sizeof requests[0]) < 0 ? -EFAULT : ready;
}

// select() is older than poll(), and does the same in another way. The program passes three sets
// of files, and gets back what is left of them: which can be read, which can be written, and
// which have something unusual, which none of ours ever have. A set is a number with one bit for
// each file descriptor. The C library's are larger, but there are no descriptors above 31.
_Static_assert(MAX_FDS == 32, "a set has 32 bits");

// Being ready means that the program wouldn't have to wait. If the other side is gone, reading
// and writing don't work any more, but they do say so right away.
#define READABLE (POLLIN | POLLHUP | POLLERR)
#define WRITABLE (POLLOUT | POLLHUP | POLLERR)

static int select(int count, const uintptr_t addresses[3], uint64_t end)
{
    if (count < 0)
        return -EINVAL;
    uint32_t sets[3] = { 0 };
    for (int i = 0; i < 3; i++) {
        if (count > 0 && addresses[i]
            && copy_from_program(&sets[i], addresses[i], sizeof sets[i]) < 0)
            return -EFAULT;
        if (count < MAX_FDS)
            sets[i] &= (1u << count) - 1;
    }

    struct poll_request requests[MAX_FDS];
    for (int fd = 0; fd < MAX_FDS; fd++) {
        uint32_t bit = 1u << fd;
        if (((sets[0] | sets[1] | sets[2]) & bit) && !get_file(fd))
            return -EBADF;
        requests[fd] = (struct poll_request){
            .fd = (sets[0] | sets[1]) & bit ? fd : -1,
            .wanted = (sets[0] & bit ? POLLIN : 0) | (sets[1] & bit ? POLLOUT : 0),
        };
    }

    int result = wait_for_files(requests, MAX_FDS, end);
    if (result < 0)
        return result;

    int ready = 0;
    sets[2] = 0;
    for (int fd = 0; fd < MAX_FDS; fd++) {
        uint32_t bit = 1u << fd;
        if (requests[fd].found & POLLNVAL)
            return -EBADF; // another thread has closed it
        if (!(requests[fd].found & READABLE))
            sets[0] &= ~bit;
        if (!(requests[fd].found & WRITABLE))
            sets[1] &= ~bit;
        ready += (sets[0] & bit ? 1 : 0) + (sets[1] & bit ? 1 : 0);
    }
    for (int i = 0; i < 3; i++) {
        if (count > 0 && addresses[i]
            && copy_to_program(addresses[i], &sets[i], sizeof sets[i]) < 0)
            return -EFAULT;
    }
    return ready;
}

int sys_select(int count, uintptr_t readable, uintptr_t writable, uintptr_t unusual,
               uintptr_t time_address)
{
    struct { int32_t seconds, microseconds; } time;
    uint64_t end = 0; // never
    if (time_address) {
        if (copy_from_program(&time, time_address, sizeof time) < 0)
            return -EFAULT;
        if (time.seconds < 0 || time.microseconds < 0)
            return -EINVAL;
        end = timer_us() + time.seconds * 1000000ull + time.microseconds;
    }
    return select(count, (uintptr_t[]){ readable, writable, unusual }, end);
}

// The same, but the program can also choose which signals to block while it waits, and the time
// is more precise. The last argument is the address of an address, because system calls can't
// have more than six.
int sys_pselect6(int count, uintptr_t readable, uintptr_t writable, uintptr_t unusual,
                 uintptr_t time_address, uintptr_t set_address)
{
    uint64_t end = 0;
    int error = time_address ? get_end_time(time_address, &end) : 0;
    if (error)
        return error;

    struct { uint32_t address, size; } set = { 0 };
    uint64_t blocked;
    if (set_address && copy_from_program(&set, set_address, sizeof set) < 0)
        return -EFAULT;
    if (set.address) {
        if (set.size != sizeof blocked)
            return -EINVAL;
        if (copy_from_program(&blocked, set.address, sizeof blocked) < 0)
            return -EFAULT;
        signals_block_for_now(blocked);
    }
    int result = select(count, (uintptr_t[]){ readable, writable, unusual }, end);
    if (set.address && result != -EINTR)
        signals_block_as_before();
    return result;
}
