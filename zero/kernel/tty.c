#include "tty.h"

#include <stdbool.h>

#include "arch/cpu.h"
#include "console.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "process.h"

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
static bool busy; // a process is in the middle of tty_read()

// The line isn't complete, because the process that was reading it got a signal. The next
// one to read continues it...
static bool line_is_unfinished;
// ...unless the signal was from Ctrl-C.
static volatile bool line_was_dropped;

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
    process_wake(keys);
}

void tty_init(void)
{
    serial_on_input(tty_key_typed);
}

void tty_set_foreground(int group)
{
    foreground = group;
}

int tty_get_foreground(void)
{
    return foreground;
}

// Returns the next key, or a negative error number.
static int get_key(void)
{
    int result = 0;
    uint32_t before = cpu_interrupts_block();
    while (!result && keys_added == keys_taken) {
        if (!process_wait(keys))
            result = -ERESTART;
    }
    if (!result)
        result = (unsigned char)keys[keys_taken++ % KEYS_SIZE];
    cpu_interrupts_restore(before);
    return result;
}

static int edit_line(void)
{
    if (!line_is_unfinished || line_was_dropped)
        line_length = line_used = 0;
    line_is_unfinished = line_was_dropped = false;
    for (;;) {
        int c = get_key();
        if (c < 0) {
            line_is_unfinished = true;
            return c;
        }
        if (c == '\r') // the Enter key
            c = '\n';

        if (c == KEY_CTRL_C) {
            console_putc('^');
            console_putc('C');
            line_length = 0;
            c = '\n';
        }

        if (c == KEY_CTRL_D) {
            return 0;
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
            if (c == '\n')
                return 0;
        }
    }
}

int tty_read(char *buffer, size_t size)
{
    uint32_t before = cpu_interrupts_block();
    while (busy) {
        if (!process_wait(&busy)) {
            cpu_interrupts_restore(before);
            return -ERESTART;
        }
    }
    busy = true;
    cpu_interrupts_restore(before);

    int error = 0;
    if (line_is_unfinished || line_used == line_length)
        error = edit_line();
    size_t count = error ? 0 : line_length - line_used;
    if (count > size)
        count = size;
    memcpy(buffer, line + line_used, count);
    line_used += count;

    busy = false;
    process_wake(&busy);
    return error ? error : (int)count;
}
