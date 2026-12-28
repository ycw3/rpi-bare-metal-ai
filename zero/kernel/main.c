#include "arch/cpu.h"
#include "hal.h"
#include "kprintf.h"

#define BLINK_INTERVAL_US 500000

// Defined by linker.ld. Only their addresses mean anything.
extern char __kernel_start[], __kernel_end[], __stack_bottom[], __stack_top[];

void kernel_main(void)
{
    console_init();
    led_init();

    kprintf("\nrpi-bare-metal-ai\n");
    kprintf("  board   %s\n", board_name);
    kprintf("  cpu id  0x%08lx\n", (unsigned long)cpu_id());
    kprintf("  kernel  %p - %p (%u bytes)\n", (void *)__kernel_start,
            (void *)__kernel_end, (unsigned)(__kernel_end - __kernel_start));
    kprintf("  stack   %p - %p\n", (void *)__stack_bottom, (void *)__stack_top);
    kprintf("  uptime  %llu us\n", (unsigned long long)timer_us());
    kprintf("Ready. The LED should be blinking. Type to see it echoed back.\n");

    bool led_on = false;
    uint64_t last_blink = timer_us();

    for (;;) {
        int c = console_try_getc();
        if (c >= 0)
            console_putc(c == '\r' ? '\n' : (char)c); // Enter sends \r

        if (timer_us() - last_blink >= BLINK_INTERVAL_US) {
            last_blink += BLINK_INTERVAL_US;
            led_on = !led_on;
            led_set(led_on);
        }
    }
}
