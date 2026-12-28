// cat: prints files, or its input if there are no arguments.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int copy(int fd, const char *name)
{
    char buffer[1024];
    int length;
    while ((length = read(fd, buffer, sizeof buffer)) > 0)
        write(1, buffer, length);
    if (length < 0)
        fprintf(stderr, "cat: %s: %s\n", name, strerror(errno));
    return length < 0;
}

int main(int argc, char **argv)
{
    if (argc == 1)
        return copy(0, "input");

    int result = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) {
            fprintf(stderr, "cat: %s: %s\n", argv[i], strerror(errno));
            result = 1;
            continue;
        }
        result |= copy(fd, argv[i]);
        close(fd);
    }
    return result;
}
