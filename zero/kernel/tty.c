#include "tty.h"

#include "arch/cpu.h"
#include "console.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "pipe.h"
#include "poll.h"
#include "process.h"
#include "screen.h"
#include "user_memory.h"

#define KEY_CTRL_C    3
#define KEY_CTRL_D    4
#define KEY_BACKSPACE 8
#define KEY_DELETE    127 // what the Backspace key sends on most terminals

struct terminal console;

// Usually runs inside an interrupt. It must not print: the interrupt may have arrived
// in the middle of another print.
void tty_key_typed(struct terminal *t, char c)
{
    if (c == KEY_CTRL_C && process_signal(-t->foreground, SIGINT) > 0) {
        t->line_was_dropped = true;
        return;
    }
    if (t->keys_added - t->keys_taken < KEYS_SIZE) // if it's full, drop it
        t->keys[t->keys_added++ % KEYS_SIZE] = c;
    threads_wake(t);
    poll_changed();
}

static void key_on_serial_port(char c)
{
    tty_key_typed(&console, c);
}

void tty_init(void)
{
    serial_on_input(key_on_serial_port);
}

// Shows a character that was typed.
static void show(struct terminal *t, char c)
{
    if (t->output)
        pipe_write(t->output, &c, 1, O_NONBLOCK); // if it's full, so is the screen
    else
        console_putc(c);
}

// Handles one key while the user edits the line.
static void edit(struct terminal *t, char c)
{
    if (c == '\r') // the Enter key
        c = '\n';

    if (c == KEY_CTRL_C) { // nobody wanted to be stopped, so start again
        show(t, '^');
        show(t, 'C');
        t->line_length = 0;
        c = '\n';
    }

    if (c == KEY_CTRL_D) {
        t->line_is_complete = true;
    } else if (c == KEY_BACKSPACE || c == KEY_DELETE) {
        if (t->line_length > 0) {
            t->line_length--;
            show(t, '\b'); // step back,
            show(t, ' ');  // cover the character,
            show(t, '\b'); // and step back again
        }
    } else if (c == '\n' || t->line_length < LINE_SIZE - 1) { // keep room for \n
        t->line[t->line_length++] = c;
        show(t, c);
        t->line_is_complete = c == '\n';
    }
}

bool tty_edit_line(struct terminal *t)
{
    if (t->line_was_dropped) {
        t->line_was_dropped = false;
        if (!t->line_is_complete)
            t->line_length = 0;
    }
    while (!t->line_is_complete && t->keys_taken != t->keys_added)
        edit(t, t->keys[t->keys_taken++ % KEYS_SIZE]);
    return t->line_is_complete;
}

int tty_read(struct file *file, void *buffer, size_t size)
{
    struct terminal *t = file->data;
    while (!tty_edit_line(t)) {
        if (t->output && !t->has_user)
            return 0; // nobody will ever type anything again
        if (file->flags & O_NONBLOCK)
            return -EAGAIN;
        // Keys come from interrupts. One may have been pressed since we looked.
        bool undisturbed = true;
        uint32_t before = cpu_interrupts_block();
        if (t->keys_added == t->keys_taken)
            undisturbed = thread_wait(t);
        cpu_interrupts_restore(before);
        if (!undisturbed)
            return -ERESTART;
    }

    size_t count = t->line_length - t->line_used;
    if (count > size)
        count = size;
    memcpy(buffer, t->line + t->line_used, count);
    t->line_used += count;
    if (t->line_used == t->line_length) {
        t->line_length = t->line_used = 0;
        t->line_is_complete = false;
    }
    return count;
}

int tty_write(struct file *file, const void *buffer, size_t size)
{
    struct terminal *t = file->data;
    if (t->output) {
        int result = pipe_write(t->output, buffer, size, file->flags);
        return result == -EPIPE ? -EIO : result;
    }
    for (size_t i = 0; i < size; i++)
        console_putc(((const char *)buffer)[i]);
    return size;
}

int tty_poll(struct file *file)
{
    struct terminal *t = file->data;
    bool can_read = tty_edit_line(t) || (t->output && !t->has_user);
    return (can_read ? POLLIN : 0) | (t->output ? pipe_poll_writer(t->output) : POLLOUT);
}

int tty_control(struct file *file, unsigned request, uintptr_t argument)
{
    struct terminal *t = file->data;
    int group = t->foreground;
    struct window_size size = t->size;
    if (!t->output) {
        unsigned columns, rows;
        screen_get_size(&columns, &rows); // both are 0 if there is no screen
        size = (struct window_size){ .rows = rows, .columns = columns };
    }

    switch (request) {
    case TIOCGWINSZ:
        return copy_to_program(argument, &size, sizeof size);
    case TIOCSWINSZ:
        if (!t->output)
            return -EINVAL;
        if (copy_from_program(&size, argument, sizeof size) < 0)
            return -EFAULT;
        t->size = size;
        process_signal(-t->foreground, SIGWINCH);
        return 0;
    case TIOCGPGRP:
        return copy_to_program(argument, &group, sizeof group);
    case TIOCSPGRP:
        if (copy_from_program(&group, argument, sizeof group) < 0)
            return -EFAULT;
        t->foreground = group;
        return 0;
    case TIOCSCTTY: // "this is my terminal from now on"
        t->foreground = current->group;
        return 0;
    default:
        return -EINVAL;
    }
}

int console_open(struct file *file)
{
    file->data = &console;
    return 0;
}
