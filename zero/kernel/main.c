#include "arch/cpu.h"
#include "arch/mmu.h"
#include "arch/trap.h"
#include "console.h"
#include "hal.h"
#include "kprintf.h"
#include "pages.h"
#include "screen.h"

#define TICKS_PER_SECOND 100
#define TICKS_PER_BLINK  (TICKS_PER_SECOND / 2)

// Defined by linker.ld. Only their addresses mean anything.
extern char __kernel_start[], __kernel_end[], __stack_bottom[], __stack_top[];

void kernel_main(void);

static void crash(char how)
{
    volatile uintptr_t address = how == '3' ? (uintptr_t)kernel_main : 0;

    if (how == '1')
        __builtin_trap(); // an instruction that is guaranteed to be undefined
    else if (how == '2')
        (void)*(volatile uint32_t *)address; // read through a null pointer
    else if (how == '3')
        *(volatile uint32_t *)address = 0; // overwrite the kernel's code
}

static void echo(char c)
{
    if (c == '!')
        crash(console_getc());
    else if (c == '\r') // the Enter key
        kprintf("\n");
    else if (c == '\b' || c == 0x7F) // Backspace, depending on the terminal
        kprintf("\b \b");
    else
        console_putc(c);
}

// Runs inside the timer interrupt.
static void tick(void)
{
    static unsigned ticks;
    ticks++;
    if (ticks % TICKS_PER_BLINK == 0)
        led_set(ticks / TICKS_PER_BLINK % 2);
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

    // If anything about the memory map is wrong, the kernel freezes right here.
    uintptr_t ram_end = memory_size();
    kprintf("  memory  %lu MB\n", (unsigned long)(ram_end >> 20));
    mmu_init(ram_end);
    pages_init((uintptr_t)__kernel_end, ram_end);
    kprintf("  mmu     on, %u pages available\n", (unsigned)pages_available());

    kprintf("  uptime  %llu us\n", (unsigned long long)timer_us());
    kprintf("Ready. Text typed over the serial port appears here.\n");
    kprintf("Type !1, !2 or !3 to crash on purpose.\n");

    console_init();
    timer_every(1000000 / TICKS_PER_SECOND, tick);
    cpu_interrupts_allow();

    for (;;)
        echo(console_getc());
}
