// ps: lists the processes.

#include <stdio.h>

#include "user.h"

int main(void)
{
    static const char *const states[] = { "", "running", "waiting", "ended" };

    printf("  pid parent group threads state   name\n");
    struct process_info info;
    for (unsigned slot = 1; get_process_info(slot, &info) == 1; slot++) {
        if (info.state != PROCESS_UNUSED)
            printf("%5d %6d %5d %7d %-7s %s\n", info.pid, info.parent, info.group,
                   info.threads, states[info.state], info.name);
    }
    return 0;
}
