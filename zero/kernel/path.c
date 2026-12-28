#include "file.h"
#include "kerrno.h"
#include "kstring.h"

// Adds one part of a path to the result, which has no / at the end.
static int add_part(char *result, size_t *length, const char *part, size_t part_length)
{
    if (part_length == 0 || (part_length == 1 && part[0] == '.'))
        return 0;

    if (part_length == 2 && part[0] == '.' && part[1] == '.') {
        while (*length > 0 && result[--*length] != '/')
            ;
        return 0;
    }

    if (*length + 1 + part_length + 1 > PATH_SIZE)
        return -ENAMETOOLONG;
    result[(*length)++] = '/';
    memcpy(result + *length, part, part_length);
    *length += part_length;
    return 0;
}

int path_resolve(const char *directory, const char *path, char *result)
{
    if (path[0] == '\0')
        return -ENOENT;

    // An absolute path replaces the directory. A relative one is added to it.
    const char *sources[2] = { path[0] == '/' ? "" : directory, path };
    size_t length = 0;
    for (int i = 0; i < 2; i++) {
        const char *part = sources[i];
        while (*part) {
            size_t part_length = 0;
            while (part[part_length] && part[part_length] != '/')
                part_length++;
            int error = add_part(result, &length, part, part_length);
            if (error)
                return error;
            part += part_length;
            if (*part)
                part++; // skip the /
        }
    }

    if (length == 0)
        result[length++] = '/';
    result[length] = '\0';
    return 0;
}
