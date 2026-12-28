#include "tty.h"

#include <stdbool.h>

#include "arch/cpu.h"
#include "console.h"
#include "hal.h"
#include "kstring.h"
#include "process.h"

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

// Runs inside the interrupt. It must not print: the interrupt may have arrived in
// the middle of another print.
static void add_key(char c)
{
    if (keys_added - keys_taken < KEYS_SIZE) // if it's full, drop it
        keys[keys_added++ % KEYS_SIZE] = c;
    process_wake(keys);
}

void tty_init(void)
{
    serial_on_input(add_key);
}

static char get_key(void)
{
    uint32_t before = cpu_interrupts_block();
    while (keys_added == keys_taken)
        process_wait(keys);
    char c = keys[keys_taken++ % KEYS_SIZE];
    cpu_interrupts_restore(before);
    return c;
}

static void edit_line(void)
{
    line_length = line_used = 0;
    for (;;) {
        char c = get_key();
        if (c == '\r') // the Enter key
            c = '\n';

        if (c == KEY_CTRL_D) {
            return;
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
                return;
        }
    }
}

int tty_read(char *buffer, size_t size)
{
    uint32_t before = cpu_interrupts_block();
    while (busy)
        process_wait(&busy);
    busy = true;
    cpu_interrupts_restore(before);

    if (line_used == line_length)
        edit_line();
    size_t count = line_length - line_used;
    if (count > size)
        count = size;
    memcpy(buffer, line + line_used, count);
    line_used += count;

    busy = false;
    process_wake(&busy);
    return count;
}
