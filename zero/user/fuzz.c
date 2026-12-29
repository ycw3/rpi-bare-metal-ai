// Makes random system calls with random arguments, to see if any of them can crash the
// kernel. "fuzz 7 1000" makes 1000 calls, starting from the number 7. The same start
// always gives the same calls.
//
// It only changes files in /tmp, so it won't touch the SD card. It may leave some files
// there, with odd names.

#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "syscalls.h"

// A real program to start, damage and delete.
#define PROGRAM "/tmp/program"

static char buffer[8192];
static char *list[] = { "x", "/tmp/fuzz", NULL, (char *)0x8000, buffer };

static const int calls[] = {
    SYS_FORK, SYS_READ, SYS_WRITE, SYS_OPEN, SYS_CLOSE, SYS_UNLINK, SYS_EXECVE, SYS_CHDIR,
    SYS_LSEEK, SYS_GETPID, SYS_KILL, SYS_RENAME, SYS_MKDIR, SYS_RMDIR, SYS_DUP, SYS_PIPE,
    SYS_BRK, SYS_IOCTL, SYS_SETPGID, SYS_DUP2, SYS_GETPPID, SYS_WAIT4, SYS_LLSEEK,
    SYS_READV, SYS_WRITEV, SYS_NANOSLEEP, SYS_RT_SIGACTION, SYS_GETCWD, SYS_GETDENTS64,
    SYS_FCNTL64, SYS_SET_TID_ADDRESS, SYS_DUP3, SYS_PIPE2, SYS_STATX, SYS_CLOCK_GETTIME64,
    SYS_ACCESS, SYS_UMASK, SYS_READLINK, SYS_MUNMAP, SYS_FSYNC, SYS_CLONE, SYS_UNAME,
    SYS_MPROTECT, SYS_GETPGID, SYS_PREAD64, SYS_PWRITE64, SYS_MMAP2, SYS_MMAP2, SYS_MMAP2,
    SYS_FTRUNCATE64, SYS_GETTID, SYS_TKILL, SYS_CLOCK_NANOSLEEP, SYS_CLOCK_GETRES,
    SYS_CLOCK_NANOSLEEP_TIME64, SYS_SETITIMER, SYS_GETITIMER, SYS_SIGRETURN,
    SYS_FUTEX, SYS_SCHED_YIELD, SYS_POLL, SYS_SELECT, SYS_PSELECT6, SYS_SOCKET, SYS_BIND, SYS_CONNECT, SYS_LISTEN,
    SYS_ACCEPT, SYS_SOCKETPAIR, SYS_SENDTO, SYS_RECVFROM, SYS_SHUTDOWN, SYS_ACCEPT4,
    SYS_RT_SIGPROCMASK, SYS_RT_SIGPENDING, SYS_RT_SIGTIMEDWAIT, SYS_RT_SIGSUSPEND,
    SYS_CACHEFLUSH, SYS_PROCESS_INFO, SYS_FREE_PAGES, 9999,
};

static int random_argument(void)
{
    static char *const paths[] = {
        "/tmp/fuzz", "/tmp/fuzz/a", "/tmp/../tmp/b", "/", "/dev", "/dev/null", "", ".",
        PROGRAM, "/bin/nosuch", "//tmp//", "/tmp/fuzz/a/b/c",
    };
    static const uint32_t numbers[] = {
        0, 1, 2, 3, 4, 5, 15, 16, 17, 255, 4095, 4096, 0x7FFF, 0x8000, 0xFFFF,
        0x3FFFFFFF, 0x40000000, 0x40000001, 0x7FFEFFFF, 0x7FFFFFFC, 0x7FFFFFFF,
        0x80000000, 0x20201000, 0xFFFFF000, 0xFFFFFFFC, 0xFFFFFFFF, 0x0241, 0x0442,
    };
    switch (rand() % 6) {
    case 0:  return (int)paths[rand() % (sizeof paths / sizeof paths[0])];
    case 1:  return numbers[rand() % (sizeof numbers / sizeof numbers[0])];
    case 2:  return (int)buffer + rand() % 5000;
    case 3:  return (int)list;
    case 4:  return rand() % 20;
    default: return rand() ^ rand() << 16;
    }
}

// Calls that would stop the test instead of testing the kernel.
static int is_allowed(int number, int a)
{
    switch (number) {
    case SYS_KILL:
    case SYS_TKILL:
        return a > 5000; // the shell and init have lower numbers
    default:
        return 1;
    }
}

static void make_calls(int seed, int count)
{
    srand(seed);
    signal(SIGPIPE, SIG_IGN);
    close(0);
    close(1); // it would fill the screen
    close(2);
    for (int i = 0; i < count; i++) {
        int number = calls[rand() % (sizeof calls / sizeof calls[0])];
        int arguments[6];
        for (int j = 0; j < 6; j++)
            arguments[j] = random_argument();
        if (!is_allowed(number, arguments[0]))
            continue;
        int result = syscall(number, arguments[0], arguments[1], arguments[2],
                             arguments[3], arguments[4], arguments[5]);
        int is_fork = number == SYS_FORK || number == SYS_CLONE;
        if (is_fork && result == 0)
            _exit(0);
        if (is_fork && result > 0)
            waitpid(result, NULL, 0);
    }
}

// Waits for a process, but not forever: it may be reading from a pipe that nothing will
// ever be written to.
static int wait_or_kill(pid_t pid)
{
    int status = 0;
    for (int i = 0; i < 20; i++) {
        if (waitpid(pid, &status, WNOHANG) == pid)
            return status;
        usleep(10000);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return status;
}

static int copy_file(const char *from, const char *to)
{
    int in = open(from, O_RDONLY);
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    int length = -1;
    if (in >= 0 && out >= 0) {
        while ((length = read(in, buffer, sizeof buffer)) > 0)
            write(out, buffer, length);
    }
    close(in);
    close(out);
    return length;
}

int main(int argc, char **argv)
{
    int seed = argc > 1 ? atoi(argv[1]) : 1;
    int count = argc > 2 ? atoi(argv[2]) : 1000;

    if (copy_file("/bin/echo", PROGRAM) < 0) {
        perror(PROGRAM);
        return 1;
    }

    // Some calls end or replace the process that makes them, so keep starting new ones.
    int ended = 0, crashed = 0, stuck = 0;
    for (int done = 0; done < count; done += 50) {
        pid_t pid = fork();
        if (pid == 0) {
            make_calls(seed * 1000 + done, 50);
            _exit(0);
        }
        if (pid < 0) {
            perror("fork");
            return 1;
        }
        int status = wait_or_kill(pid);
        ended++;
        stuck += WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
        crashed += WIFSIGNALED(status) && WTERMSIG(status) != SIGKILL;
    }
    printf("%d random calls in %d processes: %d crashed, %d got stuck\n", count, ended,
           crashed, stuck);
    return 0;
}
