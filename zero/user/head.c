// head: prints the first lines of its input. "head 3" prints three.

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    int lines = argc > 1 ? atoi(argv[1]) : 10;
    int c;
    while (lines > 0 && (c = getchar()) != EOF) {
        putchar(c);
        lines -= c == '\n';
    }
    return 0;
}
