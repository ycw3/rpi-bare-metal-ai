// kill: ends processes. ps shows their numbers.

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int result = 0;
    for (int i = 1; i < argc; i++) {
        if (kill(atoi(argv[i]), SIGKILL) < 0) {
            dprintf(2, "kill: %s: error %d\n", argv[i], errno);
            result = 1;
        }
    }
    return result;
}
