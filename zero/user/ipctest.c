// Checks the ways in which processes can work together: memory that they share, sockets, and
// waiting for several files at once.

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <pty.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>

#include "check.h"

#define PAGE 4096
#define BOTH (PROT_READ | PROT_WRITE)

static void sleep_ms(int milliseconds)
{
    usleep(milliseconds * 1000);
}

// Shared memory

static volatile int *shared;

static int child_changes_memory(void)
{
    shared[0] = 42;
    shared[3000] = 43; // on another page
    return 0;
}

static int child_opens_memory(void)
{
    int fd = shm_open("/test", O_RDWR, 0);
    volatile int *other = mmap(NULL, 3 * PAGE, BOTH, MAP_SHARED, fd, 0);
    if (other == MAP_FAILED || other[0] != 1)
        return 1;
    other[0] = 2;
    while (other[0] != 3)
        usleep(1000);
    return 7;
}

static void test_shared_memory(void)
{
    // Between a process and its children.
    shared = mmap(NULL, 3 * PAGE, BOTH, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(shared != MAP_FAILED && shared[0] == 0);
    CHECK(run(child_changes_memory) == 0 && shared[0] == 42 && shared[3000] == 43);
    CHECK(mprotect((void *)shared, PAGE, PROT_READ) == 0 && mprotect((void *)shared, PAGE, BOTH) == 0);
    shared[0] = 0;
    CHECK(run(child_changes_memory) == 0 && shared[0] == 42); // that didn't make it private
    CHECK(munmap((void *)shared, 3 * PAGE) == 0);

    // Between processes that only know its name.
    int fd = shm_open("/test", O_RDWR | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0 && ftruncate(fd, 3 * PAGE) == 0);
    shared = mmap(NULL, 3 * PAGE, BOTH, MAP_SHARED, fd, 0);
    CHECK(shared != MAP_FAILED);
    shared[0] = 1;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0)
        _exit(child_opens_memory());
    for (int i = 0; i < 1000 && shared[0] != 2; i++)
        usleep(1000);
    CHECK(shared[0] == 2);
    shared[0] = 3;
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WEXITSTATUS(status) == 7);

    // The file and the memory are the same thing.
    int value = 99;
    CHECK(pwrite(fd, &value, sizeof value, PAGE) == sizeof value && shared[PAGE / 4] == 99);
    shared[5] = 55;
    CHECK(pread(fd, &value, sizeof value, 20) == sizeof value && value == 55);

    // The memory stays, even without the name and the file.
    CHECK(shm_unlink("/test") == 0 && close(fd) == 0 && shared[5] == 55);
    CHECK(msync((void *)shared, PAGE, MS_SYNC) == 0 && munmap((void *)shared, 3 * PAGE) == 0);
    CHECK_ERROR(shm_open("/test", O_RDWR, 0), ENOENT);

    fd = shm_open("/test", O_RDWR | O_CREAT, 0600);
    CHECK_ERROR((int)mmap(NULL, PAGE, BOTH, MAP_SHARED, fd, 0), EINVAL); // it's empty
    ftruncate(fd, 100);
    close(fd);
    fd = shm_open("/test", O_RDONLY, 0);
    CHECK_ERROR((int)mmap(NULL, PAGE, BOTH, MAP_SHARED, fd, 0), EACCES);
    shared = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, 0);
    CHECK(shared != MAP_FAILED && shared[0] == 0);
    munmap((void *)shared, PAGE);
    close(fd);
    shm_unlink("/test");
}

// Locks work between processes too.
struct counter {
    pthread_mutex_t mutex;
    volatile int value;
};
static struct counter *counter;

static int child_counts(void)
{
    for (int i = 0; i < 500; i++) {
        pthread_mutex_lock(&counter->mutex);
        int before = counter->value;
        if (i % 50 == 0)
            usleep(100);
        counter->value = before + 1;
        pthread_mutex_unlock(&counter->mutex);
    }
    return 0;
}

static void test_shared_lock(void)
{
    counter = mmap(NULL, PAGE, BOTH, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    pthread_mutexattr_t attributes;
    pthread_mutexattr_init(&attributes);
    pthread_mutexattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(&counter->mutex, &attributes);
    fflush(stdout);
    for (int i = 0; i < 4; i++) {
        if (fork() == 0)
            _exit(child_counts());
    }
    for (int i = 0; i < 4; i++)
        wait(NULL);
    CHECK(counter->value == 2000);
    munmap(counter, PAGE);
}

// Sockets

static struct sockaddr_un address_of(const char *name)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    strcpy(address.sun_path, name);
    return address;
}

static int connect_to(const char *name)
{
    struct sockaddr_un address = address_of(name);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(fd, (struct sockaddr *)&address, sizeof address) < 0) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

static int client_repeats(void)
{
    int fd = connect_to("/tmp/server");
    char text[16] = "";
    write(fd, "hello", 5);
    int length = read(fd, text, sizeof text);
    write(fd, text, length);
    close(fd);
    return length;
}

static void test_sockets(void)
{
    char text[64];
    CHECK_ERROR(connect_to("/tmp/server"), ECONNREFUSED);

    struct sockaddr_un address = address_of("/tmp/server");
    int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    CHECK(listener >= 0 && fcntl(listener, F_GETFD) == FD_CLOEXEC);
    CHECK(bind(listener, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK_ERROR(connect_to("/tmp/server"), ECONNREFUSED); // it doesn't listen yet
    CHECK(listen(listener, 5) == 0);
    int other = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_ERROR(bind(other, (struct sockaddr *)&address, sizeof address), EADDRINUSE);
    CHECK_ERROR(write(other, "x", 1), ENOTCONN);
    close(other);

    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0)
        _exit(client_repeats());
    struct sockaddr_un from;
    socklen_t size = sizeof from;
    int fd = accept(listener, (struct sockaddr *)&from, &size);
    CHECK(fd >= 0 && from.sun_family == AF_UNIX && size == 2);
    CHECK(read(fd, text, sizeof text) == 5 && memcmp(text, "hello", 5) == 0);
    CHECK(send(fd, "abc", 3, 0) == 3 && recv(fd, text, sizeof text, 0) == 3);
    CHECK(read(fd, text, sizeof text) == 0); // the client has gone
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WEXITSTATUS(status) == 3);
    CHECK_ERROR(send(fd, "x", 1, MSG_NOSIGNAL), EPIPE);
    close(fd);

    // Connecting doesn't wait for accept(), up to a point.
    int clients[20], count = 0;
    while (count < 20 && (clients[count] = connect_to("/tmp/server")) >= 0)
        count++;
    CHECK(count == 8 && errno == EAGAIN && write(clients[1], "early", 5) == 5);
    close(accept(listener, NULL, NULL));
    fd = accept(listener, NULL, NULL);
    CHECK(read(fd, text, sizeof text) == 5);
    close(fd);
    close(listener); // with the others still waiting
    CHECK(read(clients[5], text, 1) == 0);
    for (int i = 0; i < count; i++)
        close(clients[i]);
    CHECK_ERROR(connect_to("/tmp/server"), ECONNREFUSED);

    // A pair, where each end can stop separately.
    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) == 0);
    CHECK_ERROR(read(pair[0], text, 1), EAGAIN);
    CHECK(write(pair[0], "one", 3) == 3 && shutdown(pair[0], SHUT_WR) == 0);
    CHECK(read(pair[1], text, sizeof text) == 3 && read(pair[1], text, sizeof text) == 0);
    CHECK(write(pair[1], "two", 3) == 3 && read(pair[0], text, sizeof text) == 3);
    signal(SIGPIPE, SIG_IGN);
    CHECK_ERROR(write(pair[0], "x", 1), EPIPE);
    signal(SIGPIPE, SIG_DFL);
    struct stat info;
    CHECK(fstat(pair[0], &info) == 0 && S_ISSOCK(info.st_mode));
    close(pair[0]);
    close(pair[1]);

    CHECK_ERROR(socket(AF_INET, SOCK_STREAM, 0), EAFNOSUPPORT);
    CHECK_ERROR(recv(0, text, 1, 0), ENOTSOCK);
}

// Waiting for several things

static int milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void do_nothing(int signal)
{
    (void)signal;
}

// Returns what select() returns, and in *readable and *writable whether this file is still in
// those sets. Before, they say whether it should be.
static int select_one(int fd, int *readable, int *writable, int ms)
{
    fd_set read_set, write_set;
    FD_ZERO(&read_set);
    FD_ZERO(&write_set);
    if (*readable)
        FD_SET(fd, &read_set);
    if (*writable)
        FD_SET(fd, &write_set);
    struct timeval time = { ms / 1000, ms % 1000 * 1000 };
    int result = select(FD_SETSIZE, &read_set, &write_set, NULL, ms < 0 ? NULL : &time);
    *readable = FD_ISSET(fd, &read_set) != 0;
    *writable = FD_ISSET(fd, &write_set) != 0;
    return result;
}

static volatile sig_atomic_t alarms;

static void count_alarm(int signal)
{
    (void)signal;
    alarms++;
}

static void test_select(void)
{
    int fds[2], readable = 1, writable = 1;
    socketpair(AF_UNIX, SOCK_STREAM, 0, fds);
    CHECK(select_one(fds[0], &readable, &writable, -1) == 1 && !readable && writable);
    readable = 1, writable = 0;
    int start = milliseconds();
    CHECK(select_one(fds[0], &readable, &writable, 50) == 0 && !readable);
    CHECK(milliseconds() - start >= 50);

    // It wakes up when something arrives.
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        sleep_ms(30);
        write(fds[1], "x", 1);
        _exit(0);
    }
    readable = 1;
    CHECK(select_one(fds[0], &readable, &writable, 5000) == 1 && readable);
    waitpid(pid, NULL, 0);
    readable = writable = 1;
    CHECK(select_one(fds[0], &readable, &writable, 0) == 2 && readable && writable);

    // When the other side is gone, neither reading nor writing has to wait.
    close(fds[1]);
    readable = 0, writable = 1;
    CHECK(select_one(fds[0], &readable, &writable, -1) == 1 && writable);
    close(fds[0]);
    readable = 1;
    CHECK_ERROR(select_one(fds[0], &readable, &writable, 0), EBADF);

    // Only the first files count, and without any, it only waits.
    fd_set set;
    pipe(fds);
    FD_ZERO(&set);
    FD_SET(fds[0], &set);
    write(fds[1], "x", 1);
    CHECK(select(fds[0], &set, NULL, NULL, &(struct timeval){ 0, 0 }) == 0);
    FD_SET(fds[0], &set);
    CHECK(select(fds[0] + 1, &set, NULL, NULL, NULL) == 1 && FD_ISSET(fds[0], &set));
    close(fds[0]);
    close(fds[1]);
    start = milliseconds();
    CHECK(select(0, NULL, NULL, NULL, &(struct timeval){ 0, 30000 }) == 0);
    CHECK(milliseconds() - start >= 30);
    CHECK_ERROR(select(-1, NULL, NULL, NULL, NULL), EINVAL);

    // With pselect(), a signal can only arrive while it waits.
    struct sigaction action = { .sa_handler = count_alarm };
    sigaction(SIGALRM, &action, NULL);
    sigset_t alarm_only, nothing, now;
    sigemptyset(&nothing);
    sigemptyset(&alarm_only);
    sigaddset(&alarm_only, SIGALRM);
    sigprocmask(SIG_BLOCK, &alarm_only, NULL);
    raise(SIGALRM);
    CHECK(alarms == 0);
    CHECK_ERROR(pselect(0, NULL, NULL, NULL, NULL, &nothing), EINTR);
    CHECK(alarms == 1 && sigprocmask(SIG_BLOCK, NULL, &now) == 0 && sigismember(&now, SIGALRM));
    CHECK(pselect(0, NULL, NULL, NULL, &(struct timespec){ 0, 1000 }, &nothing) == 0);
    CHECK(sigprocmask(SIG_BLOCK, NULL, &now) == 0 && sigismember(&now, SIGALRM));
    sigprocmask(SIG_UNBLOCK, &alarm_only, NULL);
}

static void test_poll(void)
{
    int first[2], second[2];
    char c;
    pipe(first);
    socketpair(AF_UNIX, SOCK_STREAM, 0, second);
    struct pollfd list[] = {
        { .fd = first[0], .events = POLLIN },
        { .fd = second[0], .events = POLLIN },
        { .fd = -1, .events = POLLIN }, // doesn't count
    };
    CHECK(poll(list, 3, 0) == 0);
    int start = milliseconds();
    CHECK(poll(list, 3, 50) == 0 && milliseconds() - start >= 50);

    // It wakes up for whichever comes first.
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        sleep_ms(30);
        write(second[1], "x", 1);
        sleep_ms(30);
        write(first[1], "y", 1);
        _exit(0);
    }
    CHECK(poll(list, 3, 5000) == 1 && list[0].revents == 0 && list[1].revents == POLLIN);
    CHECK(read(second[0], &c, 1) == 1 && c == 'x');
    CHECK(poll(list, 3, -1) == 1 && list[0].revents == POLLIN && list[1].revents == 0);
    CHECK(poll(list, 3, -1) == 1); // it is still there
    CHECK(read(first[0], &c, 1) == 1 && c == 'y');
    waitpid(pid, NULL, 0);

    // Room to write, and the end.
    list[0] = (struct pollfd){ .fd = first[1], .events = POLLIN | POLLOUT };
    CHECK(poll(list, 1, 0) == 1 && list[0].revents == POLLOUT);
    static char page[PAGE];
    write(first[1], page, PAGE);
    CHECK(poll(list, 1, 0) == 0);
    close(first[0]);
    CHECK(poll(list, 1, 0) == 1 && (list[0].revents & POLLERR));
    close(first[1]);
    CHECK(poll(list, 1, 0) == 1 && list[0].revents == POLLNVAL);
    close(second[1]);
    CHECK(poll(list + 1, 1, -1) == 1 && (list[1].revents & POLLIN) && (list[1].revents & POLLHUP));
    close(second[0]);

    // Files are always ready.
    int fd = open("/welcome.txt", O_RDONLY);
    list[0] = (struct pollfd){ .fd = fd, .events = POLLIN };
    CHECK(poll(list, 1, -1) == 1 && list[0].revents == POLLIN);
    close(fd);

    struct sigaction action = { .sa_handler = do_nothing };
    sigaction(SIGALRM, &action, NULL);
    ualarm(30000, 0);
    CHECK_ERROR(poll(NULL, 0, -1), EINTR);
}

// Terminals without a keyboard

static int read_all(int fd, char *text, int size, const char *end)
{
    int length = 0;
    struct pollfd request = { .fd = fd, .events = POLLIN };
    while (length < size - 1 && !strstr(text, end) && poll(&request, 1, 2000) == 1) {
        int count = read(fd, text + length, size - 1 - length);
        if (count <= 0)
            break;
        length += count;
        text[length] = '\0';
    }
    return length;
}

static int child_in_terminal(void)
{
    char line[64];
    struct winsize size;
    if (!isatty(0) || ioctl(0, TIOCGWINSZ, &size) < 0 || size.ws_col != 77)
        return 1;
    printf("name?\n");
    if (!fgets(line, sizeof line, stdin))
        return 2;
    printf("hello %s", line);
    fflush(stdout);
    for (;;)
        pause();
}

// What editors do: they want single keys, and show them themselves.
static void test_single_keys(void)
{
    int user, program;
    char text[64] = "";
    struct termios lines, keys;
    CHECK(openpty(&user, &program, NULL, NULL, NULL) == 0);
    CHECK(tcgetattr(program, &lines) == 0 && (lines.c_lflag & (ICANON | ECHO | ISIG)) != 0);
    CHECK(lines.c_cc[VMIN] == 1 && lines.c_cc[VEOF] == 4 && cfgetospeed(&lines) == B115200);

    // Keys without a character do nothing in a line, except for Delete.
    static const char line[] = "a\033[A\033[1;5Cbx\033[3~\033c\r";
    write(user, line, strlen(line));
    CHECK(read(program, text, sizeof text) == 4 && memcmp(text, "abc\n", 4) == 0);
    text[0] = '\0';
    read_all(user, text, sizeof text, "\n");
    CHECK(strncmp(text, "abx\b \bc\n", 8) == 0);

    keys = lines;
    cfmakeraw(&keys);
    CHECK(tcsetattr(program, TCSANOW, &keys) == 0);
    write(user, "\033[A\x03\r", 5);
    CHECK(read(program, text, sizeof text) == 5 && memcmp(text, "\033[A\x03\r", 5) == 0);
    struct pollfd shown = { .fd = user, .events = POLLIN };
    CHECK(poll(&shown, 1, 0) == 0); // nothing shows up
    struct pollfd typed = { .fd = program, .events = POLLIN };
    CHECK(poll(&typed, 1, 0) == 0 && write(user, "x", 1) == 1 && poll(&typed, 1, 0) == 1);
    CHECK(read(program, text, 1) == 1 && text[0] == 'x');

    // Waiting for several, or not at all, or for some time.
    keys.c_cc[VMIN] = 3;
    tcsetattr(program, TCSANOW, &keys);
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        for (int i = 0; i < 3; i++) {
            sleep_ms(20);
            write(user, "abc" + i, 1);
        }
        _exit(0);
    }
    CHECK(read(program, text, sizeof text) == 3 && memcmp(text, "abc", 3) == 0);
    waitpid(pid, NULL, 0);
    keys.c_cc[VMIN] = 0;
    tcsetattr(program, TCSANOW, &keys);
    CHECK(read(program, text, sizeof text) == 0);
    keys.c_cc[VTIME] = 1;
    tcsetattr(program, TCSANOW, &keys);
    int start = milliseconds();
    CHECK(read(program, text, sizeof text) == 0 && milliseconds() - start >= 100);

    // Back to lines. What was typed before can be kept, or not.
    write(user, "old", 3);
    CHECK(tcsetattr(program, TCSAFLUSH, &lines) == 0);
    write(user, "new\r", 4);
    CHECK(read(program, text, sizeof text) == 4 && memcmp(text, "new\n", 4) == 0);

    // Without ECHO, as for passwords, the user still edits a line.
    read(user, text, sizeof text);
    keys = lines;
    keys.c_lflag &= ~ECHO;
    tcsetattr(program, TCSANOW, &keys);
    write(user, "secx\x7fret\r", 9);
    CHECK(read(program, text, sizeof text) == 7 && memcmp(text, "secret\n", 7) == 0);
    CHECK(poll(&shown, 1, 0) == 0);
    close(program);
    close(user);
}

static void test_terminal(void)
{
    int fd, status;
    char text[256] = "";
    struct winsize size = { .ws_row = 20, .ws_col = 77 };
    fflush(stdout);
    pid_t pid = forkpty(&fd, NULL, NULL, &size);
    if (pid == 0)
        _exit(child_in_terminal());
    CHECK(pid > 0 && read_all(fd, text, sizeof text, "name?\n") == 6);

    // What is typed shows up, and can be corrected.
    text[0] = '\0';
    CHECK(write(fd, "Bob\x7f\x7f" "en\r", 8) == 8);
    read_all(fd, text, sizeof text, "hello Ben\n");
    CHECK(strcmp(text, "Bob\b \b\b \ben\nhello Ben\n") == 0);

    CHECK(waitpid(pid, &status, WNOHANG) == 0 && write(fd, "\x03", 1) == 1); // Ctrl-C
    CHECK(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGINT);
    CHECK(read(fd, text, sizeof text) == 0); // nobody is left on the other side
    close(fd);

    // When the user goes away, so do the programs.
    pid = forkpty(&fd, NULL, NULL, &size);
    if (pid == 0)
        _exit(child_in_terminal());
    text[0] = '\0';
    read_all(fd, text, sizeof text, "name?\n");
    close(fd);
    CHECK(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP);

    int terminals[10], count = 0;
    while (count < 10 && (terminals[count] = posix_openpt(O_RDWR)) >= 0)
        count++;
    CHECK(count == 8 && errno == EAGAIN);
    while (count > 0)
        close(terminals[--count]);
}

int main(void)
{
    test_shared_memory();
    test_shared_lock();
    test_sockets();
    test_poll();
    test_select();
    test_terminal();
    test_single_keys();
    return report_checks();
}
