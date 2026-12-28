// GCC may generate calls to the first four even when the source never mentions them
// (to copy a struct, for example), so every kernel has to provide them.

#include "kstring.h"

#include <stdbool.h>
#include <stdint.h>

// Copying four bytes at a time is much faster, but the CPU can only do that at
// addresses that are a multiple of four.
static bool word_aligned(const void *pointer)
{
    return (uintptr_t)pointer % sizeof(uint32_t) == 0;
}

void *memset(void *dest, int value, size_t count)
{
    unsigned char *d = dest;

    if (word_aligned(d)) {
        uint32_t word = (unsigned char)value * 0x01010101u;
        for (; count >= sizeof word; count -= sizeof word, d += sizeof word)
            *(uint32_t *)d = word;
    }
    while (count--)
        *d++ = (unsigned char)value;
    return dest;
}

void *memcpy(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;

    if (word_aligned(d) && word_aligned(s)) {
        for (; count >= sizeof(uint32_t); count -= sizeof(uint32_t)) {
            *(uint32_t *)d = *(const uint32_t *)s;
            d += sizeof(uint32_t);
            s += sizeof(uint32_t);
        }
    }
    while (count--)
        *d++ = *s++;
    return dest;
}

void *memmove(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;

    if (d <= s)
        return memcpy(dest, src, count);

    while (count--) // dest is after src: copy backwards so overlap is safe
        d[count] = s[count];
    return dest;
}

int memcmp(const void *a, const void *b, size_t count)
{
    const unsigned char *x = a, *y = b;
    for (; count--; x++, y++) {
        if (*x != *y)
            return *x - *y;
    }
    return 0;
}

char *strchr(const char *string, int c)
{
    for (;; string++) {
        if (*string == (char)c)
            return (char *)string;
        if (*string == '\0')
            return NULL;
    }
}

size_t kstrlen(const char *string)
{
    size_t length = 0;
    while (string[length])
        length++;
    return length;
}

int kstrcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

void kstrlcpy(char *dest, const char *src, size_t size)
{
    size_t i = 0;
    for (; i + 1 < size && src[i]; i++)
        dest[i] = src[i];
    dest[i] = '\0';
}
