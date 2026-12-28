// printf for programs. It uses the kernel's formatting code, compiled a second time
// as part of the program.

#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

#include "kprintf.h"

int printf(const char *format, ...)
{
    char text[256];
    va_list args;
    va_start(args, format);
    int length = kvsnprintf(text, sizeof text, format, args);
    va_end(args);

    if (length >= (int)sizeof text)
        length = sizeof text - 1;
    return write(1, text, length);
}

void console_putc(char c) // for kprintf()
{
    write(1, &c, 1);
}
