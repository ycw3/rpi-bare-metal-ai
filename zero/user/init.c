// The first process. It keeps a shell running, and collects the results of processes
// whose parents ended before they did.

#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
    static char *const environment[] = { "PATH=/bin:/sd/bin", "HOME=/", NULL };

    printf("\nWelcome! Type \"help\" for a list of commands, or \"win\" for windows.\n");
    for (;;) {
        pid_t shell = fork();
        if (shell == 0) {
            char *argv[] = { "sh", NULL };
            execve("/bin/sh", argv, environment);
            perror("init: /bin/sh");
            _exit(1);
        }

        while (wait(NULL) != shell)
            ;
        printf("The shell has ended. Starting a new one.\n");
        sleep(1);
    }
}
