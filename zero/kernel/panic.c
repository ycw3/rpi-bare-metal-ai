#include "panic.h"

#include <stdarg.h>

#include "hal.h"
#include "kprintf.h"
#include "screen.h"

#define FAST_BLINK_US 80000

void halt(void)
{
    for (bool on = true;; on = !on) {
        led_set(on);
        delay_us(FAST_BLINK_US);
    }
}

void panic(const char *format, ...)
{
    screen_take_back();
    kprintf("\n*** Kernel panic: ");
    va_list args;
    va_start(args, format);
    kvprintf(format, args);
    va_end(args);
    kprintf("\n");
    halt();
}
