// Pipes: what one process writes into one end, another reads from the other.

#include "pipe.h"

#include <stdbool.h>

#include "arch/mmu.h"
#include "kerrno.h"
#include "pages.h"
#include "process.h"
#include "signals.h"

// Each pipe takes up one page. The data wraps around from the end of the array to its
// start.
struct pipe {
    bool has_reader, has_writer;
    uint32_t start; // where the oldest byte is
    uint32_t count; // how many bytes are waiting to be read
    uint8_t data[];
};
#define PIPE_SIZE (PAGE_SIZE - sizeof(struct pipe))

static int pipe_read(struct file *file, void *buffer, size_t size)
{
    struct pipe *pipe = file->data;
    while (pipe->count == 0) {
        if (!pipe->has_writer)
            return 0; // nothing more will come: end of file
        if (!process_wait(pipe))
            return -EINTR;
    }

    if (size > pipe->count)
        size = pipe->count;
    for (size_t i = 0; i < size; i++) {
        ((uint8_t *)buffer)[i] = pipe->data[pipe->start];
        pipe->start = (pipe->start + 1) % PIPE_SIZE;
    }
    pipe->count -= size;
    process_wake(pipe); // there is room again
    return size;
}

static int pipe_write(struct file *file, const void *buffer, size_t size)
{
    struct pipe *pipe = file->data;
    for (size_t done = 0; done < size;) {
        if (!pipe->has_reader) {
            // This is why "yes | head" doesn't run forever.
            process_signal(current->pid, SIGPIPE);
            return -EPIPE;
        }
        if (pipe->count == PIPE_SIZE) {
            if (!process_wait(pipe))
                return -EINTR;
            continue; // the reader may be gone now
        }
        while (done < size && pipe->count < PIPE_SIZE) {
            uint32_t end = (pipe->start + pipe->count) % PIPE_SIZE;
            pipe->data[end] = ((const uint8_t *)buffer)[done++];
            pipe->count++;
        }
        process_wake(pipe); // there is something to read
    }
    return size;
}

static int pipe_info(struct file *file, struct file_info *info)
{
    struct pipe *pipe = file->data;
    *info = (struct file_info){ .type = FILE_PIPE, .size = pipe->count };
    return 0;
}

static void pipe_close(struct file *file)
{
    struct pipe *pipe = file->data;
    if ((file->flags & O_ACCMODE) == O_RDONLY)
        pipe->has_reader = false;
    else
        pipe->has_writer = false;

    if (pipe->has_reader || pipe->has_writer)
        process_wake(pipe); // the other end may be waiting for something from us
    else
        page_free(pipe);
}

static const struct file_operations pipe_operations = {
    .read = pipe_read,
    .write = pipe_write,
    .info = pipe_info,
    .close = pipe_close,
};

int pipe_create(struct file **reader, struct file **writer)
{
    struct pipe *pipe = page_alloc();
    if (!pipe)
        return -ENOMEM;
    *reader = file_new(&pipe_operations, O_RDONLY, pipe);
    *writer = *reader ? file_new(&pipe_operations, O_WRONLY, pipe) : NULL;
    if (!*writer) {
        page_free(pipe);
        if (*reader)
            (*reader)->users = 0;
        return -ENFILE;
    }
    pipe->has_reader = pipe->has_writer = true;
    return 0;
}
