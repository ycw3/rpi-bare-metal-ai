// sort: puts the lines of its input in order.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int compare(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(void)
{
    char **lines = NULL;
    size_t count = 0, room = 0;

    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        if (count == room) {
            room = room ? room * 2 : 64;
            lines = realloc(lines, room * sizeof *lines);
        }
        if (!lines || !(lines[count++] = strdup(line))) {
            perror("sort");
            return 1;
        }
    }

    qsort(lines, count, sizeof *lines, compare);
    for (size_t i = 0; i < count; i++)
        fputs(lines[i], stdout);
    return 0;
}
