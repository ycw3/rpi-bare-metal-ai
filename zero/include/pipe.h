// Pipes: what is written into one end can be read from the other. Sockets are made of two.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "file.h"

struct pipe;

struct pipe *pipe_new(void); // NULL if there is no memory

// These wait until there is something to read, or room to write, unless flags contains
// O_NONBLOCK. Reading returns 0 when there is no writer any more.
int pipe_read(struct pipe *pipe, void *buffer, size_t size, int flags);
int pipe_write(struct pipe *pipe, const void *buffer, size_t size, int flags);

// Which of these would not have to wait: POLLIN for reading, POLLOUT for writing. Also
// reports POLLHUP or POLLERR if nobody is at the other end.
int pipe_poll_reader(const struct pipe *pipe);
int pipe_poll_writer(const struct pipe *pipe);

// For the reader and the writer, when they don't want to use their end any more. The other
// one notices.
void pipe_stop_reading(struct pipe *pipe);
void pipe_stop_writing(struct pipe *pipe);

// Both have to call this at the end. The pipe disappears after the second call.
void pipe_release(struct pipe *pipe);

// For the system call: a new pipe as two files. flags is O_NONBLOCK or 0.
int pipe_create(struct file **reader, struct file **writer, int flags);
