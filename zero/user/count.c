// Counts without ever giving up the CPU by itself. Run "count & count" to see that the
// kernel takes turns between two of them.

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static long milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int main(int argc, char **argv)
{
    // Write each line right away, even to a pipe.
    setvbuf(stdout, NULL, _IOLBF, 0);

    int end = argc > 1 ? atoi(argv[1]) : 5;
    for (int i = 1; i <= end; i++) {
        long start = milliseconds();
        while (milliseconds() - start < 50)
            ;
        printf("process %d counts %d\n", getpid(), i);
    }
    return 0;
}
