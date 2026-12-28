// kill: sends a signal to processes, which ends most of them. ps shows their numbers.
//
//   kill 12        asks process 12 to end. It can ignore that, or clean up first
//   kill -9 12     ends it no matter what (9 is SIGKILL)

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    int signal = SIGTERM;
    int first = 1;
    if (argc > 1 && argv[1][0] == '-') {
        signal = atoi(argv[1] + 1);
        first = 2;
    }

    int result = 0;
    for (int i = first; i < argc; i++) {
        if (kill(atoi(argv[i]), signal) < 0) {
            fprintf(stderr, "kill: %s: %s\n", argv[i], strerror(errno));
            result = 1;
        }
    }
    return result;
}
