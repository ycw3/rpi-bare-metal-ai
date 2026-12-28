#include "arch/cpu.h"
#include "arch/trap.h"
#include "console.h"
#include "hal.h"
#include "kprintf.h"
#include "screen.h"

#define BLINK_INTERVAL_US 500000

// Defined by linker.ld. Only their addresses mean anything.
extern char __kernel_start[], __kernel_end[], __stack_bottom[], __stack_top[];

static void echo(char c)
{
    if (c == '!')
        __builtin_trap(); // an instruction that is guaranteed to be undefined
    else if (c == '\r') // the Enter key
        kprintf("\n");
    else if (c == '\b' || c == 0x7F) // Backspace, depending on the terminal
        kprintf("\b \b");
    else
        console_putc(c);
}

void kernel_main(void)
{
    trap_init(); // first, so that a crash anywhere below gets reported
    serial_init();
    led_init();

    struct screen_info screen;
    bool have_screen = screen_init(&screen);

    kprintf("\nrpi-bare-metal-ai\n");
    kprintf("  board   %s\n", board_name);
    kprintf("  cpu id  0x%08lx\n", (unsigned long)cpu_id());
    kprintf("  kernel  %p - %p (%u bytes)\n", (void *)__kernel_start,
            (void *)__kernel_end, (unsigned)(__kernel_end - __kernel_start));
    kprintf("  stack   %p - %p\n", (void *)__stack_bottom, (void *)__stack_top);
    if (have_screen)
        kprintf("  screen  %ux%u pixels, %ux%u characters\n", screen.width,
                screen.height, screen.columns, screen.rows);
    else
        kprintf("  screen  not available\n");
    kprintf("  uptime  %llu us\n", (unsigned long long)timer_us());
    kprintf("Ready. Text typed over the serial port appears here.\n");
    kprintf("Type ! to crash on purpose.\n");

    bool led_on = false;
    uint64_t last_blink = timer_us();

    for (;;) {
        int c = serial_try_getc();
        if (c >= 0)
            echo((char)c);

        if (timer_us() - last_blink >= BLINK_INTERVAL_US) {
            last_blink += BLINK_INTERVAL_US;
            led_on = !led_on;
            led_set(led_on);
        }
    }
}
