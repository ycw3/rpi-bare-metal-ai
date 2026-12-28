// Formatted output.
//
// Supported: %c %s %d %i %u %x %X %p %%
//   flags      -  (left-align)   0  (pad numbers with zeros)
//   width      a number or *
//   precision  strings only: %.8s or %.*s
//   lengths    hh h l ll z
#pragma once

#include <stdarg.h>
#include <stddef.h>

// Print to the console. Returns the number of characters printed.
int kprintf(const char *format, ...) __attribute__((format(printf, 1, 2)));
int kvprintf(const char *format, va_list args);

// Print to a buffer. Always NUL-terminates if size > 0. Returns the length the
// full text needs, so a result >= size means it was cut short.
int ksnprintf(char *buffer, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
int kvsnprintf(char *buffer, size_t size, const char *format, va_list args);
