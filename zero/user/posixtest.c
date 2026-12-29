// Checks that system calls and the C library behave the way POSIX says, in the parts of
// it that this system supports.
//
// "posixtest /tmp" uses that directory for files. It should be empty.

#include <dirent.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "syscalls.h"

extern char **environ; // POSIX leaves it to programs to declare this one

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

static void test_more_files(void)
{
    char text[16];
    struct stat info;

    // Reading and writing at a position doesn't change the current one.
    int fd = open("a", O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(write(fd, "0123456789", 10) == 10 && lseek(fd, 2, SEEK_SET) == 2);
    CHECK(pwrite(fd, "xy", 2, 5) == 2 && pread(fd, text, 4, 4) == 4);
    CHECK(memcmp(text, "4xy7", 4) == 0 && lseek(fd, 0, SEEK_CUR) == 2);
    CHECK_ERROR(pread(fd, text, 1, -1), EINVAL);

    // Several buffers at once.
    struct iovec parts[] = { { "ab", 2 }, { NULL, 0 }, { "cde", 3 } };
    CHECK(writev(fd, parts, 3) == 5 && pread(fd, text, 10, 0) == 10);
    CHECK(memcmp(text, "01abcde789", 10) == 0);
    char first[3], second[16];
    struct iovec places[] = { { first, 3 }, { second, 16 } };
    CHECK(lseek(fd, 0, SEEK_SET) == 0 && readv(fd, places, 2) == 10);
    CHECK(memcmp(first, "01a", 3) == 0 && memcmp(second, "bcde789", 7) == 0);
    CHECK_ERROR(readv(fd, (struct iovec *)0x8000, 1), EFAULT);

    // What was cut off doesn't come back when the file gets longer again.
    CHECK(ftruncate(fd, 4) == 0 && ftruncate(fd, 6) == 0 && fsync(fd) == 0);
    CHECK(fstat(fd, &info) == 0 && info.st_size == 6);
    close(fd);
    CHECK(file_contains("a", "01ab\0\0", 6));
    fd = open("a", O_RDONLY);
    CHECK_ERROR(ftruncate(fd, 0), EINVAL);

    CHECK(access("a", R_OK) == 0);
    CHECK_ERROR(access("b", F_OK), ENOENT);
    CHECK_ERROR(readlink("a", text, sizeof text), EINVAL);
    CHECK_ERROR(open("a", O_RDONLY | O_DIRECTORY), ENOTDIR);
    CHECK(!isatty(fd) && errno == ENOTTY);

    // More descriptors for the same file.
    int other = dup(fd);
    CHECK(other == fd + 1 && fcntl(fd, F_DUPFD, 10) == 10 && close(10) == 0);
    CHECK(fcntl(other, F_GETFD) == 0 && fcntl(other, F_SETFD, FD_CLOEXEC) == 0);
    CHECK(fcntl(other, F_GETFD) == FD_CLOEXEC && fcntl(fd, F_GETFD) == 0);
    CHECK((fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY);
    CHECK_ERROR(fcntl(fd, F_DUPFD, 1000), EINVAL);
    close(other);
    close(fd);
    CHECK_ERROR(dup(fd), EBADF);

    // F_SETFL changes how an open file behaves.
    fd = open("a", O_WRONLY | O_TRUNC);
    write(fd, "abc", 3);
    lseek(fd, 0, SEEK_SET);
    CHECK(fcntl(fd, F_SETFL, O_APPEND) == 0 && write(fd, "d", 1) == 1);
    CHECK(fcntl(fd, F_GETFL) == (O_WRONLY | O_APPEND));
    close(fd);
    CHECK(file_contains("a", "abcd", 4));
    unlink("a");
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
    CHECK(files == 2 && directories == 1);
    rewinddir(directory);
    struct dirent *entry = readdir(directory);
    CHECK(entry && entry->d_name[0] == 'f');
    CHECK(closedir(directory) == 0);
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

    char *resolved = realpath("sub/../sub/f3", NULL);
    CHECK(resolved && strcmp(resolved + strlen(here), "/d/sub/f3") == 0);
    free(resolved);

    CHECK_ERROR(unlink("sub"), EISDIR);
    CHECK_ERROR(rmdir("sub"), ENOTEMPTY);
    CHECK_ERROR(rmdir("sub/f3"), ENOTDIR);
    CHECK(unlink("sub/f3") == 0 && rmdir("sub") == 0);
    CHECK(chdir("..") == 0 && rmdir("d") == 0);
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

// cat reads from a pipe until everyone has closed the other end. It has a copy of that end
// itself, unless exec closes it.
static int child_closes_on_exec(void)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) < 0 || dup2(fds[0], 0) != 0)
        return 98;
    char *argv[] = { "cat", NULL };
    char *environment[] = { NULL };
    execve("/bin/cat", argv, environment);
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

static int child_aborts(void)
{
    abort();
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
    CHECK(run(child_closes_on_exec) == 0); // or it waits forever
    CHECK(run(child_aborts) == SIGABRT);
    status = run(child_kills_itself);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    status = run(child_ignores_signal);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 5);
    unlink("out");

    // These run other programs without calling fork themselves.
    CHECK(system("exit 7") == 7 << 8);
    char line[32] = "";
    FILE *pipe = popen("echo from popen", "r");
    CHECK(pipe && fgets(line, sizeof line, pipe) && strcmp(line, "from popen\n") == 0);
    CHECK(pipe && pclose(pipe) == 0);

    CHECK_ERROR(waitpid(-1, &status, 0), ECHILD);
    CHECK(getpgid(0) == getpgrp() && getpgrp() > 0);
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

    // Without waiting. A small write happens completely or not at all.
    CHECK(pipe2(fds, O_NONBLOCK) == 0);
    CHECK_ERROR(read(fds[0], text, 1), EAGAIN);
    static char page[4096];
    CHECK(write(fds[1], page, 4000) == 4000);
    CHECK_ERROR(write(fds[1], page, 100), EAGAIN);
    CHECK(write(fds[1], page, 96) == 96 && read(fds[0], page, 4096) == 4096);
    close(fds[0]);
    close(fds[1]);

    // Writing without a reader is an error, or the end of the process.
    pipe(fds);
    close(fds[0]);
    signal(SIGPIPE, SIG_IGN);
    CHECK_ERROR(write(fds[1], "x", 1), EPIPE);
    signal(SIGPIPE, SIG_DFL);
    close(fds[1]);
}

static int child_uses_protected_memory(void)
{
    int page = sysconf(_SC_PAGESIZE);
    char *memory = mmap(NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memory[0] = 'x';
    mprotect(memory, page, PROT_READ);
    if (memory[0] != 'x')
        return 1;
    memory[0] = 'y';
    return 2;
}

static int child_uses_removed_memory(void)
{
    int page = sysconf(_SC_PAGESIZE);
    char *memory = mmap(NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memory[0] = 'x';
    munmap(memory, page);
    return memory[0];
}

// Uses about this many kilobytes of its stack.
static int use_stack(int kilobytes)
{
    volatile char memory[1000];
    memory[0] = kilobytes;
    return kilobytes > 1 ? use_stack(kilobytes - 1) + (memory[0] != (char)kilobytes) : 0;
}

static int child_uses_too_much_stack(void)
{
    return use_stack(20000);
}

static int child_reads_below_its_stack(void)
{
    return *(volatile char *)((uintptr_t)__builtin_frame_address(0) - 9 * 1024 * 1024);
}

// The kernel adds pages to the stack when they are used. That can be by the program, in any
// order, or by the kernel itself, when it does something for the program.
static void test_stack(void)
{
    int fds[2];
    char memory[1000000];
    CHECK(pipe(fds) == 0 && write(fds[1], "hello", 6) == 6);
    CHECK(read(fds[0], memory + 100000, 6) == 6 && strcmp(memory + 100000, "hello") == 0);
    CHECK(write(fds[1], memory + 200000, 4096) == 4096); // nobody has used that part yet
    CHECK(read(fds[0], memory + 300000, 4096) == 4096 && memory[300000] == 0);
    memory[0] = 'x';
    close(fds[0]);
    close(fds[1]);

    CHECK(use_stack(3000) == 0 && memory[0] == 'x');
    pid_t pid = fork();
    if (pid == 0)
        _exit(memory[0] != 'x' || strcmp(memory + 100000, "hello") != 0 || use_stack(4000) != 0);
    int status = -1;
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);

    status = run(child_uses_too_much_stack);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    status = run(child_reads_below_its_stack);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
}

static void test_memory(void)
{
    const int both = PROT_READ | PROT_WRITE, private = MAP_PRIVATE | MAP_ANONYMOUS;
    int page = sysconf(_SC_PAGESIZE);
    CHECK(page == 4096 && getauxval(AT_PAGESZ) == 4096);

    char *memory = mmap(NULL, 3 * page, both, private, -1, 0);
    CHECK(memory != MAP_FAILED && memory[0] == 0 && memory[3 * page - 1] == 0);
    memset(memory, 'x', 3 * page);

    // A hole in the middle, which gets filled again.
    CHECK(munmap(memory + page, page) == 0);
    CHECK_ERROR(mprotect(memory, 3 * page, PROT_READ), ENOMEM);
    CHECK_ERROR(write(1, memory + page, 1), EFAULT);
    CHECK(mmap(memory + page, page, both, private | MAP_FIXED, -1, 0) == memory + page);
    CHECK(memory[page - 1] == 'x' && memory[page] == 0);

    // The kernel obeys the permissions too.
    CHECK(mprotect(memory, page, PROT_NONE) == 0);
    CHECK_ERROR(write(1, memory, 1), EFAULT);
    CHECK(mprotect(memory, page, PROT_READ) == 0 && memory[0] == 'x');
    CHECK_ERROR(pipe((int *)memory), EFAULT);

    // Instructions that were just written: "return the argument plus one".
    CHECK(mprotect(memory, page, both) == 0);
    ((unsigned *)memory)[0] = 0xE2800001; // add r0, r0, #1
    ((unsigned *)memory)[1] = 0xE12FFF1E; // bx lr
    CHECK(mprotect(memory, page, PROT_READ | PROT_EXEC) == 0);
    CHECK(((int (*)(int))memory)(41) == 42);

    // Changing them where they already run: "return the argument plus two". This couldn't
    // fail in QEMU, which notices such changes by itself.
    CHECK(mprotect(memory, page, both | PROT_EXEC) == 0);
    ((unsigned *)memory)[0] = 0xE2800002; // add r0, r0, #2
    CHECK(syscall(SYS_CACHEFLUSH, memory, memory + 4, 0) == 0);
    CHECK(((int (*)(int))memory)(40) == 42);
    CHECK_ERROR(syscall(SYS_CACHEFLUSH, memory + 4, memory, 0), EINVAL);
    CHECK_ERROR(syscall(SYS_CACHEFLUSH, 0, page, 0), EFAULT);
    CHECK(munmap(memory, 3 * page) == 0);

    int status = run(child_uses_protected_memory);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    status = run(child_uses_removed_memory);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);

    // A file, starting from its second page.
    int fd = open("a", O_RDWR | O_CREAT | O_TRUNC, 0644);
    for (int i = 0; i < page + 5; i++)
        write(fd, i < page ? "-" : "+", 1);
    memory = mmap(NULL, page, both, MAP_PRIVATE, fd, page);
    CHECK(memory != MAP_FAILED && memcmp(memory, "+++++\0", 6) == 0);
    memory[0] = '!'; // changes only our copy
    CHECK(pread(fd, memory + 1, 1, page) == 1 && memory[1] == '+');
    CHECK(lseek(fd, 0, SEEK_CUR) == page + 5 && munmap(memory, page) == 0);
    close(fd);
    unlink("a");

    CHECK_ERROR((int)mmap(NULL, 0, both, private, -1, 0), EINVAL);
    CHECK_ERROR((int)mmap(NULL, page, both, MAP_PRIVATE, 99, 0), EBADF);
    CHECK_ERROR((int)mmap((void *)0x8000, page, both, private | MAP_FIXED, -1, 0), EINVAL);
    CHECK_ERROR((int)mmap(NULL, 0x3F000000, both, private, -1, 0), ENOMEM);
    CHECK_ERROR(munmap((void *)0x40000001, page), EINVAL);
}

static int milliseconds_on(clockid_t clock)
{
    struct timespec time;
    clock_gettime(clock, &time);
    return time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

// The checks below allow for a lot of inaccuracy, because QEMU's time goes on while the
// computer that it runs on is busy with something else.
static void *keep_busy(void *unused)
{
    int start = milliseconds_on(CLOCK_THREAD_CPUTIME_ID);
    while (milliseconds_on(CLOCK_THREAD_CPUTIME_ID) - start <= 200)
        ;
    return unused;
}

// Clocks that only run while the program does.
static void test_cpu_time(void)
{
    struct timespec resolution, wait = { 0, 200000000 };
    CHECK(clock_getres(CLOCK_PROCESS_CPUTIME_ID, &resolution) == 0);
    CHECK(clock_nanosleep(CLOCK_THREAD_CPUTIME_ID, 0, &wait, NULL) == EINVAL);

    clock_t before = clock();
    CHECK(before != (clock_t)-1);
    nanosleep(&wait, NULL);
    CHECK(clock() - before < CLOCKS_PER_SEC / 10);
    keep_busy(NULL);
    CHECK(clock() - before >= CLOCKS_PER_SEC / 5);

    // Another thread counts for the process, but not for this thread. Another process counts
    // for neither.
    int process = milliseconds_on(CLOCK_PROCESS_CPUTIME_ID);
    int thread = milliseconds_on(CLOCK_THREAD_CPUTIME_ID);
    pthread_t other;
    pthread_create(&other, NULL, keep_busy, NULL);
    pthread_join(other, NULL);
    CHECK(milliseconds_on(CLOCK_PROCESS_CPUTIME_ID) - process >= 199);
    CHECK(milliseconds_on(CLOCK_THREAD_CPUTIME_ID) - thread < 100);
    process = milliseconds_on(CLOCK_PROCESS_CPUTIME_ID);
    pid_t pid = fork();
    if (pid == 0) {
        int start = milliseconds_on(CLOCK_PROCESS_CPUTIME_ID);
        keep_busy(NULL);
        _exit(start < 100 ? 0 : 1);
    }
    int status = -1;
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
    CHECK(milliseconds_on(CLOCK_PROCESS_CPUTIME_ID) - process < 100);
}

static _Thread_local int own_variable = 5;

static void test_system(void)
{
    struct utsname name;
    CHECK(uname(&name) == 0 && strcmp(name.machine, "armv6l") == 0);
    CHECK(getuid() == 0 && getegid() == 0 && getpid() > 0);
    CHECK(own_variable++ == 5 && own_variable == 6);

    struct timespec resolution, before, after, wait = { 0, 20000000 };
    CHECK(clock_getres(CLOCK_MONOTONIC, &resolution) == 0 && resolution.tv_nsec == 1000);
    CHECK_ERROR(clock_gettime(99, &before), EINVAL);
    clock_gettime(CLOCK_MONOTONIC, &before);
    CHECK(clock_nanosleep(CLOCK_MONOTONIC, 0, &wait, NULL) == 0);
    clock_gettime(CLOCK_MONOTONIC, &after);
    CHECK(after.tv_sec > before.tv_sec || after.tv_nsec - before.tv_nsec >= 20000000);
    // Until a time that has already passed.
    CHECK(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &before, NULL) == 0);
    wait.tv_nsec = 1000000000;
    CHECK_ERROR(nanosleep(&wait, NULL), EINVAL);
}

static void test_random_numbers(void)
{
    unsigned char numbers[1000];
    int fd = open("/dev/random", O_RDONLY);
    CHECK(read(fd, numbers, sizeof numbers) == sizeof numbers);
    close(fd);
    // On average, each value appears four times, and half of the bits are 1.
    int count[256] = { 0 }, most = 0, ones = 0;
    for (unsigned i = 0; i < sizeof numbers; i++) {
        count[numbers[i]]++;
        most = count[numbers[i]] > most ? count[numbers[i]] : most;
        ones += __builtin_popcount(numbers[i]);
    }
    CHECK(most < 25 && ones > 3600 && ones < 4400);

    unsigned char others[7];
    fd = open("/dev/urandom", O_RDONLY);
    CHECK(read(fd, others, sizeof others) == sizeof others);
    CHECK(read(fd, numbers, sizeof others) == sizeof others);
    CHECK(memcmp(others, numbers, sizeof others) != 0);
    close(fd);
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
    CHECK(count == 29 && errno == EMFILE); // 32, minus input, output and error output
    for (fd = 3; fd < 32; fd++)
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
    test_more_files();
    test_directories();
    test_processes();
    test_pipes();
    test_stack();
    test_memory();
    test_cpu_time();
    test_system();
    test_random_numbers();
    test_bad_arguments();
    test_library();
    return report_checks();
}
