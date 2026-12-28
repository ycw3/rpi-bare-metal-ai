#include "arch/cpu.h"
#include "arch/mmu.h"
#include "arch/trap.h"
#include "file.h"
#include "hal.h"
#include "kprintf.h"
#include "pages.h"
#include "panic.h"
#include "process.h"
#include "screen.h"
#include "tty.h"

#define TICKS_PER_SECOND 100
#define TICKS_PER_BLINK  (TICKS_PER_SECOND / 2)

// Defined by linker.ld. Only their addresses mean anything.
extern char __kernel_start[], __kernel_end[], __stack_bottom[], __stack_top[];

// An archive with the first files, which user/ramdisk.S puts inside the kernel.
extern const char ramdisk_start[], ramdisk_end[];

// What to run once the kernel is ready.
static const char *const programs[] = {
    "/bin/crash", "/bin/count", "/bin/count",
    "/bin/files", "/bin/card",  "/bin/hello",
};

// Runs inside the timer interrupt.
static void tick(void)
{
    static unsigned ticks;
    ticks++;
    if (ticks % TICKS_PER_BLINK == 0)
        led_set(ticks / TICKS_PER_BLINK % 2);
    process_tick();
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

    int error = fatfs_mount();
    if (error)
        kprintf("  sd card not available (error %d)\n", -error);
    else
        kprintf("  sd card mounted at /sd\n");

    kprintf("  uptime  %llu us\n", (unsigned long long)timer_us());

    files_init();
    tar_unpack(ramdisk_start, ramdisk_end);
    for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++) {
        int pid = process_create(programs[i]);
        if (pid < 0)
            panic("could not start %s: error %d", programs[i], -pid);
    }

    tty_init();
    timer_every(1000000 / TICKS_PER_SECOND, tick);
    process_run();
}
