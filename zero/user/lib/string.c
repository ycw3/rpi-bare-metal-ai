// The parts of the standard library's <string.h> and <stdlib.h> that the programs use.

#include <stdlib.h>
#include <string.h>

#include "kstring.h"

size_t strlen(const char *string)
{
    return kstrlen(string);
}

int strcmp(const char *a, const char *b)
{
    return kstrcmp(a, b);
}

char *strcpy(char *dest, const char *src)
{
    memcpy(dest, src, strlen(src) + 1);
    return dest;
}

char *strcat(char *dest, const char *src)
{
    strcpy(dest + strlen(dest), src);
    return dest;
}

int atoi(const char *text)
{
    int value = 0;
    int negative = *text == '-';
    for (text += negative; *text >= '0' && *text <= '9'; text++)
        value = value * 10 + (*text - '0');
    return negative ? -value : value;
}
