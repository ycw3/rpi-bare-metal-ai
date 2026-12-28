#include "console.h"

#include "arch/cpu.h"
#include "hal.h"
#include "screen.h"

// Characters that have been typed but not read yet. The interrupt handler adds
// them at one end and console_getc() takes them from the other. The counters only
// ever go up; the remainder says where in the array to look.
#define INPUT_SIZE 1024
static char input[INPUT_SIZE];
static volatile unsigned input_added, input_taken;

// Runs inside the interrupt. It must not print: the interrupt may have arrived in
// the middle of another print.
static void add_input(char c)
{
    if (input_added - input_taken < INPUT_SIZE) // if it's full, drop it
        input[input_added++ % INPUT_SIZE] = c;
}

void console_init(void)
{
    serial_on_input(add_input);
}

void console_putc(char c)
{
    serial_putc(c);
    screen_putc(c);
}

char console_getc(void)
{
    uint32_t before = cpu_interrupts_block();
    while (input_added == input_taken) {
        cpu_wait_for_interrupt();
        cpu_interrupts_allow(); // lets the handler run
        cpu_interrupts_block();
    }
    char c = input[input_taken++ % INPUT_SIZE];
    cpu_interrupts_restore(before);
    return c;
}
