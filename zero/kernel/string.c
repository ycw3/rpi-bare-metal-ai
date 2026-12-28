// GCC may generate calls to these four even when the source never mentions them
// (to copy a struct, for example), so every kernel has to provide them.

#include "kstring.h"

void *memset(void *dest, int value, size_t count)
{
    unsigned char *d = dest;
    while (count--)
        *d++ = (unsigned char)value;
    return dest;
}

void *memcpy(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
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
