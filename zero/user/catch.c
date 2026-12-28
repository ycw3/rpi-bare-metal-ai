// Catches Ctrl-C instead of being stopped by it. The third time, it ends.

#include <signal.h>
#include <stdio.h>
#include <unistd.h>

// The compiler has to know that this can change at any time.
static volatile sig_atomic_t count;

// This can be called between any two instructions of the program, even in the middle of
// printf(). So it does as little as possible, and leaves the rest to main().
static void handle(int signal)
{
    (void)signal;
    count++;
}

int main(void)
{
    struct sigaction action = { .sa_handler = handle };
    sigaction(SIGINT, &action, NULL);

    printf("Press Ctrl-C three times.\n");
    for (int seen = 0; seen < 3;) {
        // sleep() ends early when the function has been called.
        if (count == seen)
            sleep(1);
        if (count != seen)
            printf("Caught it! (%d)\n", ++seen);
    }
    return 0;
}
