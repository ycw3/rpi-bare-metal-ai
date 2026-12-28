// ls: lists directories, one name per line. Directories get a / at the end. With -l,
// it also shows sizes.

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int print_sizes;

static void print_entry(const char *path, const char *name)
{
    struct stat info;
    if (stat(path, &info) < 0) {
        dprintf(2, "ls: %s: error %d\n", path, errno);
        return;
    }
    if (print_sizes)
        printf("%8ld  ", (long)info.st_size);
    printf("%s%s\n", name, S_ISDIR(info.st_mode) ? "/" : "");
}

static int list(const char *path)
{
    struct stat info;
    if (stat(path, &info) < 0) {
        dprintf(2, "ls: %s: error %d\n", path, errno);
        return 1;
    }
    if (!S_ISDIR(info.st_mode)) {
        print_entry(path, path);
        return 0;
    }

    DIR *directory = opendir(path);
    if (!directory) {
        dprintf(2, "ls: %s: error %d\n", path, errno);
        return 1;
    }
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        static char full_path[512];
        if (strlen(path) + 1 + strlen(entry->d_name) >= sizeof full_path)
            continue;
        strcpy(full_path, path);
        strcat(full_path, "/");
        strcat(full_path, entry->d_name);
        print_entry(full_path, entry->d_name);
    }
    closedir(directory);
    return 0;
}

int main(int argc, char **argv)
{
    int first = 1;
    if (argc > 1 && strcmp(argv[1], "-l") == 0) {
        print_sizes = 1;
        first = 2;
    }
    if (first == argc)
        return list(".");

    int result = 0;
    for (int i = first; i < argc; i++) {
        if (argc - first > 1)
            printf("%s:\n", argv[i]);
        result |= list(argv[i]);
    }
    return result;
}
