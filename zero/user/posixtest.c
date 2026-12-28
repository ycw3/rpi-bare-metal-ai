// Checks that system calls and the C library behave the way POSIX says, in the parts of
// it that this system supports.
//
// "posixtest /tmp" uses that directory for files. It should be empty.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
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

static int file_contains(const char *path, const char *expected, int length)
{
    char text[256];
    int fd = open(path, O_RDONLY);
    int count = read(fd, text, sizeof text);
    close(fd);
    return count == length && memcmp(text, expected, length) == 0;
}

static void test_files(void)
{
    char text[16];
    struct stat info;

    CHECK_ERROR(open("a", O_RDONLY), ENOENT);
    int fd = open("a", O_WRONLY | O_CREAT, 0644);
    CHECK(fd == 3); // the lowest one that is free
    CHECK(write(fd, "hello", 5) == 5);
    CHECK(fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 5);
    CHECK_ERROR(read(fd, text, 1), EBADF); // it's open for writing only
    CHECK(close(fd) == 0);
    CHECK_ERROR(close(fd), EBADF);
    CHECK(file_contains("a", "hello", 5));

    fd = open("a", O_RDONLY);
    CHECK_ERROR(write(fd, "x", 1), EBADF);
    CHECK(read(fd, text, 3) == 3 && read(fd, text, 16) == 2 && read(fd, text, 16) == 0);
    CHECK(lseek(fd, -2, SEEK_END) == 3 && read(fd, text, 16) == 2 && text[0] == 'l');
    CHECK(lseek(fd, 1, SEEK_SET) == 1 && lseek(fd, 1, SEEK_CUR) == 2);
    CHECK_ERROR(lseek(fd, -1, SEEK_SET), EINVAL);
    CHECK_ERROR(lseek(fd, 0, 99), EINVAL);
    CHECK(lseek(fd, 100, SEEK_SET) == 100 && read(fd, text, 1) == 0);
    close(fd);

    // Two descriptors from separate opens have separate positions.
    fd = open("a", O_RDONLY);
    int other = open("a", O_RDONLY);
    CHECK(read(fd, text, 2) == 2 && read(other, text, 1) == 1 && text[0] == 'h');
    close(other);
    // Two from dup2 share one.
    CHECK(dup2(fd, 9) == 9 && read(9, text, 1) == 1 && text[0] == 'l');
    CHECK(lseek(fd, 0, SEEK_CUR) == 3);
    CHECK(close(fd) == 0 && read(9, text, 1) == 1 && close(9) == 0);

    fd = open("a", O_WRONLY | O_APPEND);
    lseek(fd, 0, SEEK_SET);
    CHECK(write(fd, "!", 1) == 1);
    close(fd);
    CHECK(file_contains("a", "hello!", 6));

    // Without O_TRUNC, the rest of the file stays.
    fd = open("a", O_WRONLY);
    write(fd, "J", 1);
    close(fd);
    CHECK(file_contains("a", "Jello!", 6));

    // Writing past the end leaves zeros in between.
    fd = open("a", O_RDWR | O_TRUNC);
    CHECK(fstat(fd, &info) == 0 && info.st_size == 0);
    CHECK(lseek(fd, 3, SEEK_SET) == 3 && write(fd, "x", 1) == 1);
    close(fd);
    CHECK(file_contains("a", "\0\0\0x", 4));

    CHECK_ERROR(open("a", O_WRONLY | O_CREAT | O_EXCL, 0644), EEXIST);
    CHECK(open("a/b", O_RDONLY) < 0); // a isn't a directory
    CHECK(unlink("a") == 0);
    CHECK_ERROR(unlink("a"), ENOENT);
}

static void test_directories(void)
{
    struct stat info;
    char path[256], here[256];

    CHECK(mkdir("d", 0755) == 0 && stat("d", &info) == 0 && S_ISDIR(info.st_mode));
    CHECK_ERROR(mkdir("d", 0755), EEXIST);
    CHECK_ERROR(mkdir("no/d", 0755), ENOENT);
    CHECK_ERROR(open("d", O_WRONLY), EISDIR);
    int fd = open("d", O_RDONLY);
    CHECK_ERROR(read(fd, path, 1), EISDIR);
    close(fd);

    CHECK(getcwd(here, sizeof here) == here);
    CHECK(chdir("d") == 0 && getcwd(path, sizeof path) && strcmp(path + strlen(here), "/d") == 0);
    errno = 0;
    CHECK(getcwd(path, 2) == NULL && errno == ERANGE);
    CHECK_ERROR(chdir("no"), ENOENT);

    close(open("f1", O_WRONLY | O_CREAT, 0644));
    close(open("f2", O_WRONLY | O_CREAT, 0644));
    mkdir("sub", 0755);
    int files = 0, directories = 0;
    DIR *directory = opendir(".");
    for (struct dirent *entry; (entry = readdir(directory));) {
        files += entry->d_type == DT_REG && entry->d_name[0] == 'f';
        directories += entry->d_type == DT_DIR && strcmp(entry->d_name, "sub") == 0;
    }
    CHECK(files == 2 && directories == 1 && closedir(directory) == 0);
    errno = 0;
    CHECK(opendir("no") == NULL && errno == ENOENT);
    CHECK_ERROR(chdir("f1"), ENOTDIR);

    // Renaming replaces what was there.
    fd = open("f1", O_WRONLY);
    write(fd, "one", 3);
    close(fd);
    CHECK(rename("f1", "f2") == 0 && file_contains("f2", "one", 3));
    CHECK_ERROR(stat("f1", &info), ENOENT);
    CHECK(rename("f2", "f2") == 0 && file_contains("f2", "one", 3)); // does nothing
    CHECK(rename("f2", "sub/f3") == 0 && file_contains("sub/f3", "one", 3));
    CHECK_ERROR(rename("f2", "f4"), ENOENT);
    CHECK_ERROR(rename("sub", "sub/inside"), EINVAL);
    CHECK(stat("sub/f3", &info) == 0 && info.st_size == 3);

    CHECK_ERROR(rmdir("sub"), ENOTEMPTY);
    CHECK_ERROR(rmdir("sub/f3"), ENOTDIR);
    CHECK(unlink("sub/f3") == 0 && rmdir("sub") == 0);
    CHECK(chdir("..") == 0 && rmdir("d") == 0);
}

static int run(int (*function)(void)) // in a child; returns its status
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0)
        _exit(function());
    int status = -1;
    CHECK(waitpid(pid, &status, 0) == pid);
    return status;
}

static int variable = 1;

static int child_changes_variable(void)
{
    variable = 2;
    return variable;
}

static int child_uses_null(void)
{
    volatile int *volatile null = NULL;
    return *null;
}

static int child_runs_echo(void)
{
    int fd = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(fd, 1);
    char *argv[] = { "echo", "from", "exec", NULL };
    char *environment[] = { NULL };
    execve("/bin/echo", argv, environment);
    return 99;
}

static int child_reads_environment(void)
{
    char *argv[] = { "sh", "-c", "ls /welcome.txt > /dev/null", NULL };
    char *environment[] = { "PATH=/nowhere:/bin", NULL };
    execve("/bin/sh", argv, environment);
    return 99;
}

static int child_kills_itself(void)
{
    kill(getpid(), SIGTERM);
    return 0;
}

static int child_ignores_signal(void)
{
    signal(SIGTERM, SIG_IGN);
    kill(getpid(), SIGTERM);
    return signal(SIGTERM, SIG_DFL) == SIG_IGN ? 5 : 6;
}

static void test_processes(void)
{
    int status = run(child_changes_variable);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 2 && variable == 1);
    status = run(child_uses_null);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    status = run(child_runs_echo);
    CHECK(status == 0 && file_contains("out", "from exec\n", 10));
    CHECK(run(child_reads_environment) == 0);
    status = run(child_kills_itself);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    status = run(child_ignores_signal);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 5);
    unlink("out");

    CHECK_ERROR(waitpid(-1, &status, 0), ECHILD);
    CHECK_ERROR(kill(9999, SIGTERM), ESRCH);
    CHECK(kill(getpid(), 0) == 0 && getppid() > 0);

    pid_t pid = fork();
    if (pid == 0) {
        usleep(50000);
        _exit(3);
    }
    CHECK(waitpid(pid, &status, WNOHANG) == 0);
    CHECK(waitpid(pid, &status, 0) == pid && WEXITSTATUS(status) == 3);

    char *argv[] = { "x", NULL };
    CHECK_ERROR(execve("/nosuch", argv, environ), ENOENT);
    CHECK_ERROR(execve("/bin", argv, environ), EACCES);
    CHECK_ERROR(execve("/welcome.txt", argv, environ), ENOEXEC);
    static char *many[1000];
    for (int i = 0; i < 999; i++)
        many[i] = "argument";
    CHECK_ERROR(execve("/bin/echo", many, environ), E2BIG);
    char **volatile bad_list = (char **)0x100; // volatile hides it from the compiler
    CHECK_ERROR(execve("/bin/echo", bad_list, environ), EFAULT);
}

static void test_pipes(void)
{
    int fds[2];
    char text[8];
    CHECK(pipe(fds) == 0);
    CHECK(write(fds[1], "abc", 3) == 3 && read(fds[0], text, 8) == 3);
    CHECK_ERROR(lseek(fds[0], 0, SEEK_SET), ESPIPE);
    CHECK_ERROR(read(fds[1], text, 1), EBADF);

    // Much more than fits, so both sides have to wait for each other.
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(fds[0]);
        for (int i = 0; i < 20000; i++)
            write(fds[1], &i, sizeof i);
        _exit(0);
    }
    close(fds[1]);
    int in_order = 1, value;
    for (int i = 0; i < 20000; i++)
        in_order &= read(fds[0], &value, sizeof value) == sizeof value && value == i;
    CHECK(in_order);
    CHECK(read(fds[0], text, 1) == 0); // the writer has ended
    close(fds[0]);
    waitpid(pid, NULL, 0);

    // Writing without a reader is an error, or the end of the process.
    pipe(fds);
    close(fds[0]);
    signal(SIGPIPE, SIG_IGN);
    CHECK_ERROR(write(fds[1], "x", 1), EPIPE);
    signal(SIGPIPE, SIG_DFL);
    close(fds[1]);
}

static void test_bad_arguments(void)
{
    int fd = open("a", O_RDWR | O_CREAT, 0644);
    CHECK_ERROR(write(fd, (void *)0x8000, 4), EFAULT); // the kernel's memory
    CHECK_ERROR(write(fd, NULL, 4), EFAULT);
    CHECK_ERROR(write(fd, (void *)0x7FFFFFF0, 0x7FFFFFFF), EFAULT);
    write(fd, "abcd", 4);
    lseek(fd, 0, SEEK_SET);
    CHECK_ERROR(read(fd, (void *)test_bad_arguments, 4), EFAULT); // our own code
    CHECK_ERROR(open(NULL, O_RDONLY), EFAULT);
    CHECK_ERROR(open("", O_RDONLY), ENOENT);
    CHECK_ERROR(write(-1, "x", 1), EBADF);
    CHECK_ERROR(write(1000, "x", 1), EBADF);
    CHECK_ERROR(pipe((int *)0x20201000), EFAULT); // the UART
    close(fd);
    unlink("a");

    static char long_name[300];
    memset(long_name, 'x', sizeof long_name - 1);
    CHECK_ERROR(open(long_name, O_RDONLY), ENAMETOOLONG);

    int count = 0;
    while (count < 100 && open("/dev/null", O_RDONLY) >= 0)
        count++;
    CHECK(count == 13 && errno == EMFILE); // 16, minus input, output and error output
    for (fd = 3; fd < 16; fd++)
        close(fd);
}

static int compare_numbers(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

static void test_library(void)
{
    char text[64];
    snprintf(text, sizeof text, "%.3f %5d|%-4s|%lld", 3.14159, -42, "ab", 1LL << 40);
    CHECK(strcmp(text, "3.142   -42|ab  |1099511627776") == 0);
    CHECK(strtod("2.5e3", NULL) == 2500.0 && strtol("-0x1f", NULL, 16) == -31);

    // The heap: large and small, given back and used again.
    char *large = malloc(5000000);
    CHECK(large != NULL);
    memset(large, 'x', 5000000);
    int pages = 0;
    char *small[100];
    for (int i = 0; i < 100; i++)
        pages += (small[i] = calloc(1, 1000)) != NULL && small[i][999] == 0;
    CHECK(pages == 100 && large[4999999] == 'x');
    for (int i = 0; i < 100; i++)
        free(small[i]);
    free(large);
    errno = 0;
    CHECK(malloc(1500000000) == NULL && errno == ENOMEM);

    int numbers[] = { 5, 3, 9, -1 };
    qsort(numbers, 4, sizeof numbers[0], compare_numbers);
    CHECK(numbers[0] == -1 && numbers[3] == 9);

    FILE *file = fopen("f", "w+");
    CHECK(file != NULL);
    for (int i = 0; i < 1000; i++)
        fprintf(file, "line %d\n", i);
    rewind(file);
    int in_order = 1, value;
    for (int i = 0; i < 1000; i++)
        in_order &= fscanf(file, "line %d\n", &value) == 1 && value == i;
    CHECK(in_order);
    CHECK(fseek(file, 5, SEEK_SET) == 0 && fgetc(file) == '0' && ftell(file) == 6);
    CHECK(fclose(file) == 0 && remove("f") == 0);
    CHECK(fopen("f", "r") == NULL && errno == ENOENT);

    struct timeval before, after;
    gettimeofday(&before, NULL);
    usleep(30000);
    gettimeofday(&after, NULL);
    long elapsed = (after.tv_sec - before.tv_sec) * 1000000 + after.tv_usec - before.tv_usec;
    CHECK(elapsed >= 30000);
    CHECK(elapsed < 10000000); // generous, for emulators on a busy computer

    CHECK(isatty(0) == isatty(1) && getenv("PATH") != NULL && getenv("NOSUCH") == NULL);
}

int main(int argc, char **argv)
{
    if (argc > 1 && chdir(argv[1]) < 0) {
        perror(argv[1]);
        return 1;
    }
    test_files();
    test_directories();
    test_processes();
    test_pipes();
    test_bad_arguments();
    test_library();
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
