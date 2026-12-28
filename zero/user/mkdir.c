// mkdir: makes directories.

#include <stdio.h>
#include <sys/stat.h>

int main(int argc, char **argv)
{
    int result = 0;
    for (int i = 1; i < argc; i++) {
        if (mkdir(argv[i], 0755) < 0) {
            perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
