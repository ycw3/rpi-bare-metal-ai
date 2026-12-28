// Asks for a name until there is no more input (Ctrl-D).

#include <stdio.h>
#include <unistd.h>

int main(void)
{
    for (;;) {
        char name[256];
        printf("What is your name? ");
        int length = read(0, name, sizeof name - 1);
        if (length <= 0)
            break;
        name[length - 1] = '\0'; // replaces the \n
        printf("Hello, %s!\n", name);
    }
    printf("Goodbye!\n");
    return 0;
}
