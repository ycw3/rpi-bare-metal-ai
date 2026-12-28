// Talks to the user.

#include <stdio.h>
#include <unistd.h>

#include "user.h"

int main(void)
{
    sleep(1); // let the other programs finish talking first

    for (;;) {
        char name[256];
        printf("What is your name? ");
        int length = read(0, name, sizeof name - 1);
        if (length <= 0)
            break;
        name[length - 1] = '\0'; // replaces the \n

        if (name[0] == '!') // for testing: !1, !2 and !3 crash the kernel
            crash_kernel(name[1] - '0');
        printf("Hello, %s!\n", name);
    }
    printf("Goodbye!\n");
    return 0;
}
