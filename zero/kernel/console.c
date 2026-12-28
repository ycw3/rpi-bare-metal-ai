#include "console.h"

#include "hal.h"
#include "screen.h"

void console_putc(char c)
{
    serial_putc(c);
    screen_putc(c);
}
