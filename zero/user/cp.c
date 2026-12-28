// cp: copies a file.

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: cp FROM TO\n");
        return 2;
    }

    int from = open(argv[1], O_RDONLY);
    if (from < 0) {
        perror(argv[1]);
        return 1;
    }
    int to = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (to < 0) {
        perror(argv[2]);
        return 1;
    }

    char buffer[4096];
    int length;
    while ((length = read(from, buffer, sizeof buffer)) > 0) {
        if (write(to, buffer, length) != length) {
            perror(argv[2]);
            return 1;
        }
    }
    if (length < 0) {
        perror(argv[1]);
        return 1;
    }
    return 0;
}
