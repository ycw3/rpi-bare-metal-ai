// Checks that threads behave the way POSIX says.

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>

#include "check.h"

#define COUNT 8

#define FUTEX_WAIT 0

static int thread_id(void)
{
    return syscall(SYS_gettid);
}

static void sleep_ms(int milliseconds)
{
    struct timespec time = { milliseconds / 1000, milliseconds % 1000 * 1000000 };
    nanosleep(&time, NULL);
}

static struct timespec soon(int milliseconds)
{
    struct timespec time;
    clock_gettime(CLOCK_REALTIME, &time);
    time.tv_nsec += milliseconds * 1000000;
    time.tv_sec += time.tv_nsec / 1000000000;
    time.tv_nsec %= 1000000000;
    return time;
}

static void start_all(pthread_t *threads, void *(*function)(void *))
{
    for (intptr_t i = 0; i < COUNT; i++)
        CHECK(pthread_create(&threads[i], NULL, function, (void *)i) == 0);
}

static void join_all(pthread_t *threads)
{
    for (int i = 0; i < COUNT; i++)
        CHECK(pthread_join(threads[i], NULL) == 0);
}

// Memory: what threads share, and what they don't

static _Thread_local int own = 7;
static int ids[COUNT];

static void *use_own_variables(void *number)
{
    int i = (intptr_t)number;
    ids[i] = thread_id();
    int is_new = own == 7;
    own = i;
    errno = i;
    sleep_ms(10); // let the others do the same
    return (void *)(intptr_t)(is_new && own == i && errno == i && getpid() != ids[i]);
}

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

static void *use_mutex(void *unused)
{
    pthread_mutex_lock(&mutex);
    pthread_mutex_unlock(&mutex);
    return unused;
}

static void test_basics(void)
{
    pthread_t threads[COUNT];
    own = 100;
    start_all(threads, use_own_variables);
    for (int i = 0; i < COUNT; i++) {
        void *result = NULL;
        CHECK(pthread_join(threads[i], &result) == 0 && result == (void *)1);
        for (int j = 0; j < i; j++)
            CHECK(ids[j] != ids[i] && ids[i] != getpid());
    }
    CHECK(own == 100 && thread_id() == getpid());

    // Their stacks and places in the kernel's table are used again.
    int works = 1;
    for (int i = 0; i < 300; i++) {
        pthread_t thread;
        works &= pthread_create(&thread, NULL, use_mutex, NULL) == 0;
        if (i % 2)
            works &= pthread_join(thread, NULL) == 0;
        else
            works &= pthread_detach(thread) == 0;
        if (i % 10 == 0)
            sleep_ms(20); // for the ones that nobody waits for
    }
    CHECK(works);
    sleep_ms(50);

    // There is a limit, and reaching it does no harm.
    static pthread_t many[100];
    int count = 0;
    pthread_mutex_lock(&mutex); // they all wait for this
    while (count < 100 && pthread_create(&many[count], NULL, use_mutex, NULL) == 0)
        count++;
    pthread_mutex_unlock(&mutex);
    CHECK(count > 20 && count < 100);
    for (int i = 0; i < count; i++)
        works &= pthread_join(many[i], NULL) == 0;
    CHECK(works);
}

// Locks

static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static volatile int total;

static void *add_carefully(void *unused)
{
    (void)unused;
    for (int i = 0; i < 2000; i++) {
        pthread_mutex_lock(&mutex);
        int before = total;
        if (i % 100 == 0)
            sched_yield(); // in the worst possible moment
        total = before + 1;
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static atomic_int atomic_total;

static void *add_atomically(void *unused)
{
    (void)unused;
    for (int i = 0; i < 100000; i++)
        atomic_total++;
    return NULL;
}

static void test_mutex(void)
{
    pthread_t threads[COUNT];
    total = 0;
    start_all(threads, add_carefully);
    join_all(threads);
    CHECK(total == COUNT * 2000);

    // Without a lock, but with special instructions. The timer interrupts some of them.
    start_all(threads, add_atomically);
    join_all(threads);
    CHECK(atomic_total == COUNT * 100000);

    // Waiting for a variable to change, when it already has.
    int variable = 5;
    struct { int seconds, nanoseconds; } time = { 0, 20000000 };
    CHECK_ERROR(syscall(SYS_futex, &variable, FUTEX_WAIT, 4, &time), EAGAIN);
    CHECK_ERROR(syscall(SYS_futex, &variable, FUTEX_WAIT, 5, &time), ETIMEDOUT);
    CHECK_ERROR(syscall(SYS_futex, (char *)&variable + 1, FUTEX_WAIT, 5, &time), EFAULT);

    struct timespec end = soon(30);
    pthread_mutex_lock(&mutex);
    CHECK(pthread_mutex_trylock(&mutex) == EBUSY);
    CHECK(pthread_mutex_timedlock(&mutex, &end) == ETIMEDOUT);
    end = soon(30);
    CHECK(pthread_cond_timedwait(&changed, &mutex, &end) == ETIMEDOUT);
    pthread_mutex_unlock(&mutex);
}

// A queue with room for only a few numbers, so that both sides have to wait.
static int queue[4], queue_length;

static void *put_numbers(void *unused)
{
    (void)unused;
    for (int i = 1; i <= 1000; i++) {
        pthread_mutex_lock(&mutex);
        while (queue_length == 4)
            pthread_cond_wait(&changed, &mutex);
        queue[queue_length++] = i;
        pthread_cond_broadcast(&changed);
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static void *take_numbers(void *unused)
{
    (void)unused;
    intptr_t sum = 0;
    for (int i = 1; i <= 1000; i++) {
        pthread_mutex_lock(&mutex);
        while (queue_length == 0)
            pthread_cond_wait(&changed, &mutex);
        sum += queue[--queue_length];
        pthread_cond_broadcast(&changed);
        pthread_mutex_unlock(&mutex);
    }
    return (void *)sum;
}

static pthread_barrier_t barrier;
static pthread_rwlock_t rwlock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static sem_t semaphore;
static atomic_int arrived, too_early, last_ones, initialized, readers, most_readers;

static void initialize(void)
{
    initialized++;
}

static void *meet(void *unused)
{
    (void)unused;
    pthread_once(&once, initialize);
    for (int round = 1; round <= 20; round++) {
        arrived++;
        last_ones += pthread_barrier_wait(&barrier) == PTHREAD_BARRIER_SERIAL_THREAD;
        too_early += arrived < round * COUNT;
        pthread_barrier_wait(&barrier);
    }

    pthread_rwlock_rdlock(&rwlock);
    int now = ++readers;
    if (now > most_readers)
        most_readers = now;
    sleep_ms(20);
    readers--;
    pthread_rwlock_unlock(&rwlock);
    pthread_rwlock_wrlock(&rwlock);
    too_early += readers != 0;
    pthread_rwlock_unlock(&rwlock);

    sem_post(&semaphore);
    return NULL;
}

static void test_other_locks(void)
{
    pthread_t putters[3], takers[3];
    for (int i = 0; i < 3; i++) {
        pthread_create(&putters[i], NULL, put_numbers, NULL);
        pthread_create(&takers[i], NULL, take_numbers, NULL);
    }
    intptr_t sum = 0;
    for (int i = 0; i < 3; i++) {
        void *result;
        pthread_join(putters[i], NULL);
        pthread_join(takers[i], &result);
        sum += (intptr_t)result;
    }
    CHECK(sum == 3 * 500500 && queue_length == 0);

    pthread_t threads[COUNT];
    CHECK(pthread_barrier_init(&barrier, NULL, COUNT) == 0 && sem_init(&semaphore, 0, 0) == 0);
    start_all(threads, meet);
    for (int i = 0; i < COUNT; i++)
        CHECK(sem_wait(&semaphore) == 0);
    join_all(threads);
    CHECK(initialized == 1 && too_early == 0 && last_ones == 20 && most_readers > 1);
    CHECK_ERROR(sem_trywait(&semaphore), EAGAIN);
}

// malloc() has to work when several threads use it at the same time.
static void *use_heap(void *number)
{
    unsigned random = (intptr_t)number + 1;
    unsigned char *blocks[20] = { NULL };
    size_t sizes[20];
    int works = 1;
    for (int i = 0; i < 3000; i++) {
        random = random * 1103515245 + 12345;
        int slot = (random >> 16) % 20;
        if (blocks[slot]) {
            works &= blocks[slot][0] == slot && blocks[slot][sizes[slot] - 1] == slot;
            free(blocks[slot]);
            blocks[slot] = NULL;
        } else {
            sizes[slot] = 1 + (random >> 8) % (i % 100 ? 3000 : 200000);
            blocks[slot] = malloc(sizes[slot]);
            if (!blocks[slot])
                return (void *)0;
            blocks[slot][0] = blocks[slot][sizes[slot] - 1] = slot;
        }
    }
    for (int slot = 0; slot < 20; slot++)
        free(blocks[slot]);
    return (void *)(intptr_t)works;
}

static void test_heap(void)
{
    pthread_t threads[COUNT];
    start_all(threads, use_heap);
    for (int i = 0; i < COUNT; i++) {
        void *result = NULL;
        pthread_join(threads[i], &result);
        CHECK(result == (void *)1);
    }
}

// Cancelling

static int fds[2];
static volatile int cleaned_up;

static void clean_up(void *unused)
{
    (void)unused;
    cleaned_up++;
}

static void unlock(void *lock)
{
    pthread_mutex_unlock(lock);
}

static void *wait_forever(void *how)
{
    char c;
    pthread_cleanup_push(clean_up, NULL);
    switch ((intptr_t)how) {
    case 0: read(fds[0], &c, 1); break;
    case 1: sleep(1000); break;
    case 2: pthread_mutex_lock(&mutex);
            pthread_cleanup_push(unlock, &mutex);
            for (;;)
                pthread_cond_wait(&changed, &mutex);
            pthread_cleanup_pop(1);
            break;
    case 3: pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
            for (;;)
                ; // doesn't make any calls
    }
    pthread_cleanup_pop(1);
    return NULL;
}

static void test_cancelling(void)
{
    pipe(fds);
    for (intptr_t how = 0; how < 4; how++) {
        pthread_t thread;
        void *result = NULL;
        cleaned_up = 0;
        pthread_create(&thread, NULL, wait_forever, (void *)how);
        sleep_ms(30);
        CHECK(cleaned_up == 0 && pthread_cancel(thread) == 0);
        CHECK(pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED);
        CHECK(cleaned_up == 1);
    }
    CHECK(pthread_mutex_trylock(&mutex) == 0 && pthread_mutex_unlock(&mutex) == 0);
}

// Threads that get in each other's way inside the kernel

static char *shared_buffer;

static void *read_into_buffer(void *unused)
{
    (void)unused;
    int result = read(fds[0], shared_buffer, 100);
    return (void *)(intptr_t)(result < 0 ? -errno : result);
}

static void test_races_in_calls(void)
{
    pthread_t thread;
    void *result;

    // The buffer disappears while the kernel waits for something to put there.
    shared_buffer = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    pthread_create(&thread, NULL, read_into_buffer, NULL);
    sleep_ms(20);
    munmap(shared_buffer, 4096);
    write(fds[1], "x", 1);
    CHECK(pthread_join(thread, &result) == 0 && (intptr_t)result == -EFAULT);

    // The file is closed while a thread is reading from it. The end of the pipe still
    // arrives.
    static char buffer[100];
    shared_buffer = buffer;
    pthread_create(&thread, NULL, read_into_buffer, NULL);
    sleep_ms(20);
    close(fds[0]);
    close(fds[1]);
    CHECK(pthread_join(thread, &result) == 0 && (intptr_t)result == 0);
}

// Signals

static volatile int handled_by;

static void handle(int signal)
{
    (void)signal;
    handled_by = thread_id();
}

static volatile int stop;

static void *be_busy(void *id)
{
    *(volatile int *)id = thread_id();
    while (!stop)
        ;
    return NULL;
}

static void *wait_for_signal(void *unused)
{
    (void)unused;
    sigset_t set;
    int signal = 0;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR2);
    sigwait(&set, &signal);
    return (void *)(intptr_t)signal;
}

static void test_signals(void)
{
    struct sigaction action = { .sa_handler = handle };
    sigaction(SIGUSR1, &action, NULL);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR2);
    pthread_sigmask(SIG_BLOCK, &set, NULL); // the others inherit this

    pthread_t busy, waiting;
    volatile int busy_id = 0;
    pthread_create(&busy, NULL, be_busy, (void *)&busy_id);
    while (!busy_id)
        sched_yield();

    // For one thread.
    CHECK(pthread_kill(busy, SIGUSR1) == 0);
    sleep_ms(30);
    CHECK(handled_by == busy_id);
    CHECK(raise(SIGUSR1) == 0 && handled_by == getpid());

    // For the process, but only one thread is willing to take it.
    sigaddset(&set, SIGUSR1);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    kill(getpid(), SIGUSR1);
    sleep_ms(30);
    CHECK(handled_by == busy_id);
    stop = 1;
    pthread_join(busy, NULL);

    void *result;
    pthread_create(&waiting, NULL, wait_for_signal, NULL);
    sleep_ms(20);
    kill(getpid(), SIGUSR2);
    CHECK(pthread_join(waiting, &result) == 0 && result == (void *)SIGUSR2);
    pthread_sigmask(SIG_UNBLOCK, &set, NULL);
}

// Processes that have threads

static _Noreturn void stay(void)
{
    for (;;)
        pause();
}

static volatile int never;

static void *do_nothing_forever(void *is_busy)
{
    while (is_busy && !never)
        ;
    stay();
}

static void start_company(void)
{
    pthread_t thread;
    for (intptr_t i = 0; i < 4; i++)
        pthread_create(&thread, NULL, do_nothing_forever, (void *)(i % 2));
    sleep_ms(20);
}

static void *exit_from_thread(void *unused)
{
    (void)unused;
    _exit(5);
}

static int child_exits_from_thread(void)
{
    start_company();
    pthread_t thread;
    pthread_create(&thread, NULL, exit_from_thread, NULL);
    stay();
}

static void *finish_later(void *unused)
{
    (void)unused;
    sleep_ms(30);
    write(fds[1], "z", 1);
    return NULL;
}

// The process goes on until its last thread has ended.
static int child_main_thread_ends_first(void)
{
    pthread_t thread;
    pthread_create(&thread, NULL, finish_later, NULL);
    pthread_exit(NULL);
}

static void *exec_from_thread(void *unused)
{
    (void)unused;
    char pid[16];
    snprintf(pid, sizeof pid, "%d", getpid());
    execl("/bin/threadtest", "threadtest", "after-exec", pid, NULL);
    _exit(99);
}

static int child_execs_from_thread(void)
{
    start_company();
    pthread_t thread;
    pthread_create(&thread, NULL, exec_from_thread, NULL);
    stay();
}

static int child_crashes_in_thread(void)
{
    start_company();
    pthread_t thread;
    pthread_create(&thread, NULL, (void *(*)(void *))0x100, NULL);
    stay();
}

static int child_is_killed(void)
{
    start_company();
    kill(getpid(), SIGKILL);
    return 0;
}

static void *fork_from_thread(void *unused)
{
    (void)unused;
    return (void *)(intptr_t)run((int (*)(void))thread_id);
}

static void test_processes(void)
{
    int status = run(child_exits_from_thread);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 5);

    pipe(fds);
    char c = 0;
    status = run(child_main_thread_ends_first);
    CHECK(status == 0 && read(fds[0], &c, 1) == 1 && c == 'z');
    close(fds[0]);
    close(fds[1]);

    status = run(child_execs_from_thread);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 6);
    status = run(child_crashes_in_thread);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    status = run(child_is_killed);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);

    pthread_t thread;
    void *result = (void *)-1;
    pthread_create(&thread, NULL, fork_from_thread, NULL);
    CHECK(pthread_join(thread, &result) == 0 && WIFEXITED((intptr_t)result));
}

int main(int argc, char **argv)
{
    if (argc > 2 && strcmp(argv[1], "after-exec") == 0) // the same process, with one thread
        return getpid() == atoi(argv[2]) && thread_id() == getpid() ? 6 : 7;
    test_basics();
    test_mutex();
    test_other_locks();
    test_heap();
    test_cancelling();
    test_races_in_calls();
    test_signals();
    test_processes();
    return report_checks();
}
