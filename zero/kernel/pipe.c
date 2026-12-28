#include "pipe.h"

#include "arch/mmu.h"
#include "kerrno.h"
#include "pages.h"
#include "poll.h"
#include "process.h"

// Each pipe takes up two pages: one for this, and one for the data. The data wraps around
// from the end of the page to its start.
struct pipe {
    bool has_reader, has_writer;
    int users; // who haven't called pipe_release()
    uint32_t start; // where the oldest byte is
    uint32_t count; // how many bytes are waiting to be read
    uint8_t *data;
};

// Programs know this number as PIPE_BUF. When several processes write to the same pipe, a
// write of up to this size is never mixed with another one.
#define PIPE_SIZE PAGE_SIZE

struct pipe *pipe_new(void)
{
    struct pipe *pipe = page_alloc();
    if (!pipe)
        return NULL;
    pipe->data = page_alloc();
    if (!pipe->data) {
        page_free(pipe);
        return NULL;
    }
    pipe->has_reader = pipe->has_writer = true;
    pipe->users = 2;
    return pipe;
}

// Something about the pipe is different now, so whoever waits for that should look again.
static void changed(struct pipe *pipe)
{
    threads_wake(pipe);
    poll_changed();
}

int pipe_read(struct pipe *pipe, void *buffer, size_t size, int flags)
{
    while (pipe->count == 0 || !pipe->has_reader) {
        if (!pipe->has_writer || !pipe->has_reader)
            return 0; // nothing more will come: end of file
        if (flags & O_NONBLOCK)
            return -EAGAIN;
        if (!thread_wait(pipe))
            return -ERESTART;
    }

    if (size > pipe->count)
        size = pipe->count;
    for (size_t i = 0; i < size; i++) {
        ((uint8_t *)buffer)[i] = pipe->data[pipe->start];
        pipe->start = (pipe->start + 1) % PIPE_SIZE;
    }
    pipe->count -= size;
    changed(pipe); // there is room again
    return size;
}

int pipe_write(struct pipe *pipe, const void *buffer, size_t size, int flags)
{
    for (size_t done = 0; done < size;) {
        if (!pipe->has_reader || !pipe->has_writer)
            return -EPIPE;
        if (PIPE_SIZE - pipe->count < (size <= PIPE_SIZE ? size : 1)) {
            if (flags & O_NONBLOCK)
                return done ? (int)done : -EAGAIN;
            if (!thread_wait(pipe))
                return done ? (int)done : -ERESTART;
            continue; // the reader may be gone now
        }
        while (done < size && pipe->count < PIPE_SIZE) {
            uint32_t end = (pipe->start + pipe->count) % PIPE_SIZE;
            pipe->data[end] = ((const uint8_t *)buffer)[done++];
            pipe->count++;
        }
        changed(pipe); // there is something to read
    }
    return size;
}

int pipe_poll_reader(const struct pipe *pipe)
{
    return (pipe->count ? POLLIN : 0) | (pipe->has_writer ? 0 : POLLHUP);
}

int pipe_poll_writer(const struct pipe *pipe)
{
    return (pipe->count < PIPE_SIZE ? POLLOUT : 0) | (pipe->has_reader ? 0 : POLLERR);
}

void pipe_stop_reading(struct pipe *pipe)
{
    pipe->has_reader = false;
    changed(pipe);
}

void pipe_stop_writing(struct pipe *pipe)
{
    pipe->has_writer = false;
    changed(pipe);
}

void pipe_release(struct pipe *pipe)
{
    if (--pipe->users > 0)
        return;
    page_free(pipe->data);
    page_free(pipe);
}

// As files

static int read(struct file *file, void *buffer, size_t size)
{
    return pipe_read(file->data, buffer, size, file->flags);
}

static int write(struct file *file, const void *buffer, size_t size)
{
    int result = pipe_write(file->data, buffer, size, file->flags);
    if (result == -EPIPE) // This is why "yes | head" doesn't run forever.
        process_signal(current->pid, SIGPIPE);
    return result;
}

static int info(struct file *file, struct file_info *info)
{
    struct pipe *pipe = file->data;
    *info = (struct file_info){ .type = FILE_PIPE, .size = pipe->count };
    return 0;
}

static bool is_reader(const struct file *file)
{
    return (file->flags & O_ACCMODE) == O_RDONLY;
}

static int poll(struct file *file)
{
    return is_reader(file) ? pipe_poll_reader(file->data) : pipe_poll_writer(file->data);
}

static void close(struct file *file)
{
    if (is_reader(file))
        pipe_stop_reading(file->data);
    else
        pipe_stop_writing(file->data);
    pipe_release(file->data);
}

static const struct file_operations pipe_operations = {
    .read = read,
    .write = write,
    .info = info,
    .poll = poll,
    .close = close,
};

int pipe_create(struct file **reader, struct file **writer, int flags)
{
    struct pipe *pipe = pipe_new();
    if (!pipe)
        return -ENOMEM;
    *reader = file_new(&pipe_operations, O_RDONLY | flags, pipe);
    *writer = *reader ? file_new(&pipe_operations, O_WRONLY | flags, pipe) : NULL;
    if (!*writer) {
        if (*reader)
            (*reader)->users = 0;
        pipe_release(pipe);
        pipe_release(pipe);
        return -ENFILE;
    }
    return 0;
}
