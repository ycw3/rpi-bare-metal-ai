#include "tty.h"

#include <stdbool.h>

#include "arch/cpu.h"
#include "console.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "poll.h"
#include "process.h"
#include "screen.h"
#include "user_memory.h"

#define KEY_CTRL_C    3
#define KEY_CTRL_D    4
#define KEY_BACKSPACE 8
#define KEY_DELETE    127 // what the Backspace key sends on most terminals

// Characters that have been typed but not read yet. The interrupt handler adds
// them at one end and get_key() takes them from the other. The counters only ever
// go up; the remainder says where in the array to look.
#define KEYS_SIZE 1024
static char keys[KEYS_SIZE];
static volatile unsigned keys_added, keys_taken;

// The line being typed or handed out.
#define LINE_SIZE 256
static char line[LINE_SIZE];
static size_t line_length, line_used;
static bool line_is_complete;
static volatile bool line_was_dropped; // Ctrl-C has stopped the program that it was for

static int foreground;

// Usually runs inside an interrupt. It must not print: the interrupt may have arrived
// in the middle of another print.
void tty_key_typed(char c)
{
    if (c == KEY_CTRL_C && process_signal(-foreground, SIGINT) > 0) {
        line_was_dropped = true;
        return;
    }
    if (keys_added - keys_taken < KEYS_SIZE) // if it's full, drop it
        keys[keys_added++ % KEYS_SIZE] = c;
    threads_wake(keys);
    poll_changed();
}

void tty_init(void)
{
    serial_on_input(tty_key_typed);
}

int tty_control(unsigned request, uintptr_t argument)
{
    int group = foreground;
    unsigned columns, rows;
    screen_get_size(&columns, &rows); // both are 0 if there is no screen
    struct window_size size = { .rows = rows, .columns = columns };

    switch (request) {
    case TIOCGWINSZ:
        return copy_to_program(argument, &size, sizeof size);
    case TIOCGPGRP:
        return copy_to_program(argument, &group, sizeof group);
    case TIOCSPGRP:
        if (copy_from_program(&group, argument, sizeof group) < 0)
            return -EFAULT;
        foreground = group;
        return 0;
    default:
        return -EINVAL;
    }
}

// Handles one key while the user edits the line.
static void edit_line(char c)
{
    if (c == '\r') // the Enter key
        c = '\n';

    if (c == KEY_CTRL_C) { // nobody wanted to be stopped, so start again
        console_putc('^');
        console_putc('C');
        line_length = 0;
        c = '\n';
    }

    if (c == KEY_CTRL_D) {
        line_is_complete = true;
    } else if (c == KEY_BACKSPACE || c == KEY_DELETE) {
        if (line_length > 0) {
            line_length--;
            console_putc('\b'); // step back,
            console_putc(' ');  // cover the character,
            console_putc('\b'); // and step back again
        }
    } else if (c == '\n' || line_length < LINE_SIZE - 1) { // keep room for \n
        line[line_length++] = c;
        console_putc(c);
        line_is_complete = c == '\n';
    }
}

// Handles all keys that have been typed so far, or as many as it takes to complete a line.
// Returns whether there is one. This never waits.
static bool have_line(void)
{
    if (line_was_dropped) {
        line_was_dropped = false;
        if (!line_is_complete)
            line_length = 0;
    }
    while (!line_is_complete && keys_taken != keys_added)
        edit_line(keys[keys_taken++ % KEYS_SIZE]);
    return line_is_complete;
}

int tty_read(char *buffer, size_t size)
{
    while (!have_line()) {
        // Keys come from interrupts. One may have been pressed since we looked.
        bool undisturbed = true;
        uint32_t before = cpu_interrupts_block();
        if (keys_added == keys_taken)
            undisturbed = thread_wait(keys);
        cpu_interrupts_restore(before);
        if (!undisturbed)
            return -ERESTART;
    }

    size_t count = line_length - line_used;
    if (count > size)
        count = size;
    memcpy(buffer, line + line_used, count);
    line_used += count;
    if (line_used == line_length) {
        line_length = line_used = 0;
        line_is_complete = false;
    }
    return count;
}

int tty_poll(void)
{
    return have_line() ? POLLIN | POLLOUT : POLLOUT;
}
