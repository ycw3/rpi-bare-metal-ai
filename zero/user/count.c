// Counts without ever giving up the CPU by itself. Run "count & count" to see that the
// kernel takes turns between two of them.

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "user.h"

int main(int argc, char **argv)
{
    int end = argc > 1 ? atoi(argv[1]) : 5;
    for (int i = 1; i <= end; i++) {
        uint64_t start = uptime_us();
        while (uptime_us() - start < 50000)
            ;
        printf("process %d counts %d\n", getpid(), i);
    }
    return 0;
}
