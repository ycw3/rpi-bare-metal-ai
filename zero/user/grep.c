// grep: prints the lines of its input that contain some text.

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: grep TEXT\n");
        return 2;
    }

    int found = 0;
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        if (strstr(line, argv[1])) {
            fputs(line, stdout);
            found = 1;
        }
    }
    return !found;
}
