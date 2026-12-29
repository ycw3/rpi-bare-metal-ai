#include "launch.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "widget.h"

#define MAX_ARGUMENTS 16

extern char **environ;

static void start(const char *title, char **arguments)
{
    // We never ask how the program has ended. Saying so means that nothing of it is left in
    // the kernel's table. But the program itself may want to ask that about its children.
    signal(SIGCHLD, SIG_IGN);
    posix_spawnattr_t attributes;
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGCHLD);
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setsigdefault(&attributes, &signals);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);

    pid_t pid;
    int error = posix_spawnp(&pid, arguments[0], NULL, &attributes, arguments, environ);
    if (error) {
        char text[300];
        snprintf(text, sizeof text, "Cannot start %.200s.\n%s.", arguments[0], strerror(error));
        dialog_error(title, text);
    }
}

void launch_command(const char *title, const char *command)
{
    char *copy = strdup(command), *arguments[MAX_ARGUMENTS + 1];
    int count = 0;
    if (!copy)
        return;
    for (char *word = strtok(copy, " "); word && count < MAX_ARGUMENTS; word = strtok(NULL, " "))
        arguments[count++] = word;
    arguments[count] = NULL;
    if (count > 0)
        start(title, arguments);
    free(copy);
}

// Reads a whole file. Returns NULL if that isn't possible.
static char *read_whole(const char *path, size_t *size)
{
    int fd = open(path, O_RDONLY);
    off_t end = fd < 0 ? -1 : lseek(fd, 0, SEEK_END);
    char *contents = end < 0 ? NULL : malloc(end + 1);
    if (contents)
        *size = pread(fd, contents, end, 0) == end ? end : 0;
    if (fd >= 0)
        close(fd);
    return contents;
}

void launch_file(const char *title, const char *path)
{
    size_t size;
    char *contents = read_whole(path, &size);
    if (!contents) {
        char text[300];
        snprintf(text, sizeof text, "Cannot open %.200s.\n%s.", path, strerror(errno));
        dialog_error(title, text);
        return;
    }
    // Every program that has windows contains the name of the window server's socket. The
    // others print text, so they need a terminal.
    bool is_program = size > 4 && memcmp(contents, "\177ELF", 4) == 0;
    bool has_windows = is_program && memmem(contents, size, SERVER_NAME, sizeof SERVER_NAME);
    free(contents);

    char *name = (char *)path;
    char *arguments[] = { is_program ? "terminal" : "notepad", name, NULL };
    start(title, has_windows ? arguments + 1 : arguments);
}
