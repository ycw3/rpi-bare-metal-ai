// rm: removes files and empty directories.

#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int result = 0;
    for (int i = 1; i < argc; i++) {
        if (unlink(argv[i]) < 0) {
            perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
