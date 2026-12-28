// Tests kernel/path.c on this computer.

#include <stdio.h>
#include <string.h>

#include "file.h"
#include "kerrno.h"

static int failures;

static void check(const char *directory, const char *path, int error, const char *expected)
{
    char result[PATH_SIZE + 8];
    memset(result, '#', sizeof result);
    int actual_error = path_resolve(directory, path, result);

    int overflowed = memcmp(result + PATH_SIZE, "########", 8) != 0;
    if (actual_error == error && !overflowed && (error || strcmp(result, expected) == 0))
        return;
    failures++;
    printf("FAIL: %s from %s: got %d \"%.*s\"\n", path, directory, actual_error, PATH_SIZE,
           result);
}

int main(void)
{
    check("/", "/", 0, "/");
    check("/", "bin", 0, "/bin");
    check("/a", "b/c", 0, "/a/b/c");
    check("/a", "/b", 0, "/b");
    check("/a/d", "../b/./c", 0, "/a/b/c");
    check("/a", "..", 0, "/");
    check("/", "../../..", 0, "/");
    check("/a", ".", 0, "/a");
    check("/a", "b///c//", 0, "/a/b/c");
    check("/a", "//b//c", 0, "/b/c");
    check("/a", "b/..", 0, "/a");
    check("/a", "...", 0, "/a/...");
    check("/a", ".b", 0, "/a/.b");
    check("/a", "", -ENOENT, NULL);

    // The longest path that fits, and one that is a character too long.
    char path[PATH_SIZE + 2];
    memset(path, 'x', sizeof path);
    path[0] = '/';
    path[PATH_SIZE - 1] = '\0';
    check("/", path, 0, path);
    path[PATH_SIZE - 1] = 'x';
    path[PATH_SIZE] = '\0';
    check("/", path, -ENAMETOOLONG, NULL);

    if (failures == 0)
        printf("PASS: path test\n");
    return failures != 0;
}
