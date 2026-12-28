#include "socket.h"

#include "kerrno.h"
#include "kstring.h"
#include "pipe.h"
#include "poll.h"
#include "process.h"
#include "system_calls.h"
#include "user_memory.h"

#define MAX_SOCKETS 64
#define MAX_WAITING 8 // connections that haven't been accepted yet

static struct socket {
    enum { UNUSED, NEW, LISTENING, CONNECTED } state;
    char name[SOCKET_NAME_SIZE]; // or empty

    // For a connection: one pipe for each direction.
    struct pipe *in, *out;

    // While listening: the other ends of new connections, oldest first.
    struct socket *waiting[MAX_WAITING];
    int waiting_count;
} sockets[MAX_SOCKETS];

static struct socket *new_socket(void)
{
    for (struct socket *socket = sockets; socket < sockets + MAX_SOCKETS; socket++) {
        if (socket->state == UNUSED) {
            *socket = (struct socket){ .state = NEW };
            return socket;
        }
    }
    return NULL;
}

static void free_socket(struct socket *socket)
{
    if (socket->state == CONNECTED) {
        pipe_stop_reading(socket->in);
        pipe_stop_writing(socket->out);
        pipe_release(socket->in);
        pipe_release(socket->out);
    }
    for (int i = 0; i < socket->waiting_count; i++)
        free_socket(socket->waiting[i]);
    socket->state = UNUSED;
}

// Connects two sockets to each other.
static int join(struct socket *a, struct socket *b)
{
    struct pipe *there = pipe_new();
    struct pipe *back = there ? pipe_new() : NULL;
    if (!back) {
        if (there) {
            pipe_release(there);
            pipe_release(there);
        }
        return -ENOMEM;
    }
    a->out = b->in = there;
    a->in = b->out = back;
    a->state = b->state = CONNECTED;
    return 0;
}

// As files

int socket_receive(struct file *file, void *buffer, size_t size, int flags)
{
    struct socket *socket = file->data;
    if (socket->state != CONNECTED)
        return -ENOTCONN;
    return pipe_read(socket->in, buffer, size,
                     flags & MSG_DONTWAIT ? O_NONBLOCK : file->flags);
}

int socket_send(struct file *file, const void *buffer, size_t size, int flags)
{
    struct socket *socket = file->data;
    if (socket->state != CONNECTED)
        return -ENOTCONN;
    int result = pipe_write(socket->out, buffer, size,
                            flags & MSG_DONTWAIT ? O_NONBLOCK : file->flags);
    if (result == -EPIPE && !(flags & MSG_NOSIGNAL))
        process_signal(current->pid, SIGPIPE);
    return result;
}

static int read(struct file *file, void *buffer, size_t size)
{
    return socket_receive(file, buffer, size, 0);
}

static int write(struct file *file, const void *buffer, size_t size)
{
    return socket_send(file, buffer, size, 0);
}

static int info(struct file *file, struct file_info *info)
{
    (void)file;
    *info = (struct file_info){ .type = FILE_SOCKET };
    return 0;
}

static int poll(struct file *file)
{
    const struct socket *socket = file->data;
    if (socket->state == LISTENING)
        return socket->waiting_count ? POLLIN : 0;
    if (socket->state != CONNECTED)
        return POLLHUP;
    // After the other side has gone, reading returns 0 right away.
    int in = pipe_poll_reader(socket->in);
    int out = pipe_poll_writer(socket->out);
    return (in & POLLIN) | (in & POLLHUP ? POLLIN : 0) | (out & POLLOUT)
         | ((in & POLLHUP) && (out & POLLERR) ? POLLHUP : 0);
}

static void close(struct file *file)
{
    free_socket(file->data);
    poll_changed();
}

static const struct file_operations socket_operations = {
    .read = read,
    .write = write,
    .info = info,
    .poll = poll,
    .close = close,
};

bool socket_is_one(const struct file *file)
{
    return file->operations == &socket_operations;
}

// System calls

// Turns a socket into a descriptor of this process. If that fails, the socket is gone.
static int add_descriptor(struct socket *socket, int type)
{
    struct file *file = file_new(&socket_operations, O_RDWR | (type & O_NONBLOCK), socket);
    int fd = file ? add_file(file, type & O_CLOEXEC) : -ENFILE;
    if (!file)
        free_socket(socket);
    return fd;
}

static int check_kind(int domain, int type)
{
    if (domain != AF_UNIX)
        return -EAFNOSUPPORT;
    return (type & ~(O_NONBLOCK | O_CLOEXEC)) == SOCK_STREAM ? 0 : -EPROTONOSUPPORT;
}

int sys_socket(int domain, int type)
{
    int error = check_kind(domain, type);
    if (error)
        return error;
    struct socket *socket = new_socket();
    return socket ? add_descriptor(socket, type) : -ENFILE;
}

int sys_socketpair(int domain, int type, uintptr_t result)
{
    int error = check_kind(domain, type);
    if (error)
        return error;
    if (!user_can_access(result, 2 * sizeof(int), true))
        return -EFAULT;
    struct socket *a = new_socket(), *b = new_socket();
    error = a && b ? join(a, b) : -ENFILE;
    if (error) {
        if (a)
            free_socket(a);
        if (b)
            free_socket(b);
        return error;
    }

    int fds[2] = { add_descriptor(a, type) };
    if (fds[0] < 0) {
        free_socket(b);
        return fds[0];
    }
    fds[1] = add_descriptor(b, type);
    if (fds[1] < 0) {
        sys_close(fds[0]);
        return fds[1];
    }
    return copy_to_program(result, fds, sizeof fds);
}

static int get_socket(int fd, struct socket **socket)
{
    struct file *file = get_file(fd);
    if (!file)
        return -EBADF;
    if (!socket_is_one(file))
        return -ENOTSOCK;
    *socket = file->data;
    return 0;
}

// Reads the name of a socket from the program. On other systems it is also the path of a
// special file, but here it's only a name.
static int get_name(uintptr_t address, size_t size, char name[SOCKET_NAME_SIZE])
{
    struct socket_address full = { 0 };
    if (size <= sizeof full.family || size > sizeof full)
        return -EINVAL;
    if (copy_from_program(&full, address, size) < 0)
        return -EFAULT;
    if (full.family != AF_UNIX || full.name[0] == '\0'
        || full.name[SOCKET_NAME_SIZE - 1] != '\0')
        return -EINVAL;
    memcpy(name, full.name, SOCKET_NAME_SIZE);
    return 0;
}

static struct socket *find_by_name(const char *name)
{
    for (struct socket *socket = sockets; socket < sockets + MAX_SOCKETS; socket++) {
        if (socket->state != UNUSED && kstrcmp(socket->name, name) == 0)
            return socket;
    }
    return NULL;
}

int sys_bind(int fd, uintptr_t address, size_t size)
{
    struct socket *socket;
    char name[SOCKET_NAME_SIZE];
    int error = get_socket(fd, &socket);
    if (!error)
        error = get_name(address, size, name);
    if (error)
        return error;
    if (socket->state != NEW || socket->name[0])
        return -EINVAL;
    if (find_by_name(name))
        return -EADDRINUSE;
    memcpy(socket->name, name, sizeof name);
    return 0;
}

int sys_listen(int fd)
{
    struct socket *socket;
    int error = get_socket(fd, &socket);
    if (error)
        return error;
    if (!socket->name[0] || socket->state == CONNECTED)
        return -EINVAL;
    socket->state = LISTENING;
    return 0;
}

// The connection works right away. What the program writes waits in the pipe until the other
// side has accepted it.
int sys_connect(int fd, uintptr_t address, size_t size)
{
    struct socket *socket;
    char name[SOCKET_NAME_SIZE];
    int error = get_socket(fd, &socket);
    if (!error)
        error = get_name(address, size, name);
    if (error)
        return error;
    if (socket->state != NEW)
        return socket->state == CONNECTED ? -EISCONN : -EINVAL;

    struct socket *listener = find_by_name(name);
    if (!listener || listener->state != LISTENING)
        return -ECONNREFUSED;
    if (listener->waiting_count == MAX_WAITING)
        return -EAGAIN;
    struct socket *other = new_socket();
    if (!other)
        return -ENFILE;
    error = join(socket, other);
    if (error) {
        free_socket(other);
        return error;
    }
    listener->waiting[listener->waiting_count++] = other;
    threads_wake(listener);
    poll_changed();
    return 0;
}

int sys_accept4(int fd, uintptr_t address, uintptr_t size_address, int flags)
{
    struct socket *listener;
    int error = get_socket(fd, &listener);
    if (error)
        return error;

    // While this waits, another thread could close the socket. So keep it in use.
    struct file *file = get_file(fd);
    file_share(file);
    int result = listener->state == LISTENING ? 0 : -EINVAL;
    while (!result && listener->waiting_count == 0) {
        if (file->flags & O_NONBLOCK)
            result = -EAGAIN;
        else if (!thread_wait(listener))
            result = -ERESTART;
    }
    if (!result) {
        struct socket *socket = listener->waiting[0];
        listener->waiting_count--;
        memmove(listener->waiting, listener->waiting + 1,
                listener->waiting_count * sizeof listener->waiting[0]);
        result = add_descriptor(socket, flags);
    }
    file_close(file);

    // The other side has no name.
    uint16_t family = AF_UNIX;
    uint32_t size = sizeof family;
    if (result >= 0 && address) {
        copy_to_program(address, &family, sizeof family);
        copy_to_program(size_address, &size, sizeof size);
    }
    return result;
}

int sys_shutdown(int fd, int how)
{
    struct socket *socket;
    int error = get_socket(fd, &socket);
    if (error)
        return error;
    if (socket->state != CONNECTED)
        return -ENOTCONN;
    if (how < SHUT_RD || how > SHUT_RDWR)
        return -EINVAL;
    if (how != SHUT_WR)
        pipe_stop_reading(socket->in);
    if (how != SHUT_RD)
        pipe_stop_writing(socket->out);
    return 0;
}
