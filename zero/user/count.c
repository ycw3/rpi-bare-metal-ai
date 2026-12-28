// Counts without ever giving up the CPU by itself. Two of these run at once, and
// their output is mixed, which shows that the kernel takes turns between them.

#include <stdio.h>
#include <unistd.h>

#include "user.h"

int main(void)
{
    for (int i = 1; i <= 5; i++) {
        uint64_t start = uptime_us();
        while (uptime_us() - start < 50000)
            ;
        printf("process %d counts %d\n", getpid(), i);
    }
    return 0;
}
