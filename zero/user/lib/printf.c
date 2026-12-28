// printf for programs. It uses the kernel's formatting code, compiled a second time
// as part of the program.

#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

#include "kprintf.h"

static int print(int fd, const char *format, va_list args)
{
    char text[256];
    int length = kvsnprintf(text, sizeof text, format, args);
    if (length >= (int)sizeof text)
        length = sizeof text - 1;
    return write(fd, text, length);
}

int printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = print(1, format, args);
    va_end(args);
    return length;
}

int dprintf(int fd, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = print(fd, format, args);
    va_end(args);
    return length;
}

void console_putc(char c) // for kprintf()
{
    write(1, &c, 1);
}
