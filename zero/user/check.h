// For programs that test something: checks that report what went wrong and carry on.
#pragma once

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int checks, failures;

#define CHECK(condition)                                                   \
    do {                                                                   \
        checks++;                                                          \
        if (!(condition)) {                                                \
            failures++;                                                    \
            printf("FAIL: line %d: %s (errno: %s)\n", __LINE__, #condition, \
                   strerror(errno));                                       \
        }                                                                  \
    } while (0)

// Checks that something fails with this error.
#define CHECK_ERROR(expression, error)                                     \
    do {                                                                   \
        errno = 0;                                                         \
        CHECK((expression) == -1 && errno == (error));                     \
    } while (0)

// Runs a function in a child process and returns the child's status, as from waitpid().
static inline int run(int (*function)(void))
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0)
        _exit(function());
    int status = -1;
    CHECK(waitpid(pid, &status, 0) == pid);
    return status;
}

// Prints the result. Returns what main() should return.
static inline int report_checks(void)
{
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
