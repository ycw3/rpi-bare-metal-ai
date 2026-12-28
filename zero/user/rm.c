// rm: removes files and empty directories.

#include <errno.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int result = 0;
    for (int i = 1; i < argc; i++) {
        // unlink() refuses directories, and rmdir() everything else.
        if (unlink(argv[i]) < 0 && (errno != EISDIR || rmdir(argv[i]) < 0)) {
            perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
