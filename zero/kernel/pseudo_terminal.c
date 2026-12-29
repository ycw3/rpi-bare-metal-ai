// Terminals without a keyboard and a screen. See tty.h.

#include "kerrno.h"
#include "kstring.h"
#include "pipe.h"
#include "poll.h"
#include "process.h"
#include "tty.h"
#include "user_memory.h"

#define MAX_TERMINALS 8
static struct terminal terminals[MAX_TERMINALS];

static void free_if_unused(struct terminal *t)
{
    threads_wake(t);
    poll_changed();
    if (t->has_user || t->programs > 0)
        return;
    // Once for each side.
    pipe_release(t->output);
    pipe_release(t->output);
    t->is_used = false;
}

// The side of the user

int pseudo_user_open(struct file *file)
{
    for (struct terminal *t = terminals; t < terminals + MAX_TERMINALS; t++) {
        if (t->is_used)
            continue;
        struct pipe *output = pipe_new();
        if (!output)
            return -ENOMEM;
        *t = (struct terminal){ .is_used = true, .has_user = true, .output = output,
                                .settings = default_settings };
        file->data = t;
        return 0;
    }
    return -ENOSPC;
}

static int user_read(struct file *file, void *buffer, size_t size)
{
    struct terminal *t = file->data;
    return pipe_read(t->output, buffer, size, file->flags);
}

// What is written here has been "typed".
static int user_write(struct file *file, const void *buffer, size_t size)
{
    struct terminal *t = file->data;
    size_t done = 0;
    while (done < size && t->keys_added - t->keys_taken < KEYS_SIZE) {
        tty_key_typed(t, ((const char *)buffer)[done++]);
        tty_edit_line(t); // show it right away
    }
    return done || size == 0 ? (int)done : -EAGAIN;
}

static int user_poll(struct file *file)
{
    struct terminal *t = file->data;
    return pipe_poll_reader(t->output) | POLLOUT;
}

static int user_control(struct file *file, unsigned request, uintptr_t argument)
{
    struct terminal *t = file->data;
    int number = t - terminals;
    switch (request) {
    case TIOCGPTN:
        return copy_to_program(argument, &number, sizeof number);
    case TIOCSPTLCK:
        return 0; // it's never locked
    default:
        return tty_control(file, request, argument);
    }
}

static int info(struct file *file, struct file_info *info)
{
    (void)file;
    *info = (struct file_info){ .type = FILE_DEVICE };
    return 0;
}

static void user_close(struct file *file)
{
    struct terminal *t = file->data;
    t->has_user = false;
    pipe_stop_reading(t->output);
    process_signal(-t->foreground, SIGHUP); // the user has hung up
    free_if_unused(t);
}

const struct file_operations pseudo_user_operations = {
    .read = user_read, .write = user_write, .poll = user_poll, .control = user_control,
    .info = info, .close = user_close,
};

// The side of the programs

int pseudo_program_open(struct file *file, const char *number)
{
    unsigned index = (unsigned char)number[0] - '0';
    if (index >= MAX_TERMINALS || number[1] != '\0' || !terminals[index].is_used
        || !terminals[index].has_user)
        return -ENOENT;
    terminals[index].programs++;
    file->data = &terminals[index];
    return 0;
}

static void program_close(struct file *file)
{
    struct terminal *t = file->data;
    if (--t->programs == 0)
        pipe_stop_writing(t->output);
    free_if_unused(t);
}

const struct file_operations pseudo_program_operations = {
    .read = tty_read, .write = tty_write, .poll = tty_poll, .control = tty_control,
    .info = info, .close = program_close,
};
