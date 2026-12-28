// echo: prints its arguments.

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        write(1, argv[i], strlen(argv[i]));
        write(1, i + 1 < argc ? " " : "", i + 1 < argc);
    }
    write(1, "\n", 1);
    return 0;
}
