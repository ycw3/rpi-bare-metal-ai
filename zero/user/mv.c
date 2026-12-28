// mv: renames a file or directory, or moves it to another directory. It has to stay on
// the same filesystem.

#include <stdio.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: mv FROM TO\n");
        return 2;
    }
    if (rename(argv[1], argv[2]) < 0) {
        perror(argv[1]);
        return 1;
    }
    return 0;
}
