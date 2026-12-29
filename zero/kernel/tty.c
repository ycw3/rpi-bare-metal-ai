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

// Everything that a program could ask for, although we only look at a few of them. The control
// settings say 8 bits and 115200 baud, and the first five special characters are Ctrl-C,
// Ctrl-\\, Backspace, Ctrl-U and Ctrl-D.
const struct terminal_settings default_settings = {
    .input = ICRNL, .output = 0x5, .control = 0x10B2, .local = 0x8030 | ISIG | ICANON | ECHO,
    .special = { KEY_CTRL_C, 0x1C, KEY_DELETE, 0x15, KEY_CTRL_D, [VTIME] = 0, [VMIN] = 1 },
};

struct terminal console;

static bool edits_lines(const struct terminal *t)
{
    return t->settings.local & ICANON;
}

// Usually runs inside an interrupt. It must not print: the interrupt may have arrived
// in the middle of another print.
void tty_key_typed(struct terminal *t, char c)
{
    if (c == KEY_CTRL_C && (t->settings.local & ISIG)
        && process_signal(-t->foreground, SIGINT) > 0) {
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
    console.settings = default_settings;
    serial_on_input(key_on_serial_port);
}

// Shows a character that was typed.
static void show(struct terminal *t, char c)
{
    if (!(t->settings.local & ECHO))
        return;
    if (t->output)
        pipe_write(t->output, &c, 1, O_NONBLOCK); // if it's full, so is the screen
    else
        console_putc(c);
}

// Handles one key while the user edits the line.
static void edit(struct terminal *t, char c)
{
    // The arrow keys and most others like them do nothing here.
    switch (escape_parse(&t->typed_escape, c)) {
    case ESCAPE_MORE:
        return;
    case ESCAPE_DONE:
        if (t->typed_escape.is_short)
            break; // just the Escape key, and then this one
        if (t->typed_escape.command != '~' || t->typed_escape.numbers[0] != 3)
            return;
        c = KEY_BACKSPACE; // the Delete key, but there is nothing to the right
        break;
    case ESCAPE_TEXT:
        break;
    }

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
    if (!edits_lines(t))
        return false;
    if (t->line_was_dropped) {
        t->line_was_dropped = false;
        if (!t->line_is_complete)
            t->line_length = 0;
    }
    while (!t->line_is_complete && t->keys_taken != t->keys_added)
        edit(t, t->keys[t->keys_taken++ % KEYS_SIZE]);
    return t->line_is_complete;
}

// Waits for a key, but only until this time, unless it is 0. Returns false if a signal arrives.
static bool wait_for_key(struct terminal *t, uint64_t end)
{
    // Keys come from interrupts. One may have been pressed since we looked.
    bool undisturbed = true;
    uint32_t before = cpu_interrupts_block();
    if (t->keys_added == t->keys_taken)
        undisturbed = thread_wait_until(t, end);
    cpu_interrupts_restore(before);
    return undisturbed;
}

// For programs that want single keys.
static int read_keys(struct file *file, char *buffer, size_t size)
{
    struct terminal *t = file->data;
    size_t wanted = t->settings.special[VMIN];
    uint64_t end = wanted ? 0 : timer_us() + t->settings.special[VTIME] * 100000ull;
    size_t done = 0;
    while (!edits_lines(t)) { // another program can change that
        while (done < size && t->keys_taken != t->keys_added) {
            char c = t->keys[t->keys_taken++ % KEYS_SIZE];
            if (c == '\r' && (t->settings.input & ICRNL))
                c = '\n';
            show(t, c);
            buffer[done++] = c;
        }
        if (done == size || (done > 0 && done >= wanted) || (end && timer_us() >= end))
            return done;
        if (t->output && !t->has_user)
            return done;
        if (file->flags & O_NONBLOCK)
            return done ? (int)done : -EAGAIN;
        if (!wait_for_key(t, end))
            return done ? (int)done : -ERESTART;
    }
    return done ? (int)done : -ERESTART;
}

int tty_read(struct file *file, void *buffer, size_t size)
{
    struct terminal *t = file->data;
    while (!tty_edit_line(t)) {
        if (!edits_lines(t))
            return read_keys(file, buffer, size);
        if (t->output && !t->has_user)
            return 0; // nobody will ever type anything again
        if (file->flags & O_NONBLOCK)
            return -EAGAIN;
        if (!wait_for_key(t, 0))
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
    bool can_read = tty_edit_line(t) || (t->output && !t->has_user)
                 || (!edits_lines(t) && t->keys_added != t->keys_taken);
    return (can_read ? POLLIN : 0) | (t->output ? pipe_poll_writer(t->output) : POLLOUT);
}

int tty_control(struct file *file, unsigned request, uintptr_t argument)
{
    struct terminal *t = file->data;
    int group = t->foreground;
    struct window_size size = t->size;
    if (!t->output && size.rows == 0) {
        unsigned columns, rows;
        screen_get_size(&columns, &rows); // both are 0 if there is no screen
        size = (struct window_size){ .rows = rows, .columns = columns };
    }

    switch (request) {
    case TCGETS:
        return copy_to_program(argument, &t->settings, sizeof t->settings);
    case TCSETSF:
        t->keys_taken = t->keys_added;
        // fall through
    case TCSETS:
    case TCSETSW:
        return copy_from_program(&t->settings, argument, sizeof t->settings);
    case TCFLSH:
        if (argument != 1) // that would be what has not been shown yet
            t->keys_taken = t->keys_added;
        return 0;
    case TIOCGWINSZ:
        return copy_to_program(argument, &size, sizeof size);
    case TIOCSWINSZ:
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
