// The first process. It keeps a shell running, and collects the results of processes
// whose parents ended before they did.

#include <errno.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
    static char *const environment[] = { "PATH=/bin:/sd/bin", "HOME=/", NULL };

    printf("\nWelcome! Type \"help\" for a list of commands.\n");
    for (;;) {
        pid_t shell = fork();
        if (shell == 0) {
            char *argv[] = { "sh", NULL };
            execve("/bin/sh", argv, environment);
            printf("init: can't run /bin/sh: error %d\n", errno);
            _exit(1);
        }

        while (wait(NULL) != shell)
            ;
        printf("The shell has ended. Starting a new one.\n");
        sleep(1);
    }
}
