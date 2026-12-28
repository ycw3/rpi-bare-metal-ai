// Tries out the file system calls.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_file(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("%s: %s\n", path, strerror(errno));
        return;
    }
    char text[64];
    int length;
    printf("%s: ", path);
    fflush(stdout); // before using write() on the same file
    while ((length = read(fd, text, sizeof text)) > 0)
        write(1, text, length);
    close(fd);
}

static void list_directory(const char *path)
{
    printf("%s contains:", path);
    DIR *directory = opendir(path);
    struct dirent *entry;
    while (directory && (entry = readdir(directory)))
        printf(" %s%s", entry->d_name, entry->d_type == DT_DIR ? "/" : "");
    printf("\n");
    if (directory)
        closedir(directory);
}

int main(void)
{
    list_directory("/");
    print_file("/welcome.txt");
    print_file("/missing.txt");

    mkdir("/tmp/demo", 0755);
    chdir("/tmp/demo");
    int fd = open("notes.txt", O_RDWR | O_CREAT, 0644);
    write(fd, "Hello, disk!\n", 13);
    lseek(fd, 7, SEEK_SET);
    write(fd, "file", 4);
    close(fd);
    print_file("/tmp/demo/notes.txt");

    fd = open("../demo/notes.txt", O_WRONLY | O_APPEND);
    write(fd, "And more.\n", 10);
    close(fd);

    struct stat info;
    stat("notes.txt", &info);
    printf("notes.txt has %d bytes\n", (int)info.st_size);

    unlink("notes.txt");
    list_directory(".");
    return 0;
}
