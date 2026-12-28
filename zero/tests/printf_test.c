// Compares kernel/printf.c with this computer's C library.

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "console.h"
#include "kprintf.h"

static int checks, failures;

static char console[64];
static size_t console_length;

void console_putc(char c) // stands in for the kernel's console
{
    console[console_length++] = c;
}

static void check(const char *what, const char *expected, int expected_length,
                  const char *actual, int actual_length)
{
    checks++;
    if (expected_length == actual_length && strcmp(expected, actual) == 0)
        return;
    failures++;
    printf("FAIL %s: expected \"%s\" (%d), got \"%s\" (%d)\n", what, expected,
           expected_length, actual, actual_length);
}

#define SAME_AS_LIBC_SIZE(size, ...)                                           \
    do {                                                                       \
        char expected[128] = "", actual[128] = "";                             \
        volatile size_t limit = size; /* hides intended truncation from GCC */ \
        int expected_length = snprintf(expected, limit, __VA_ARGS__);          \
        int actual_length = ksnprintf(actual, limit, __VA_ARGS__);             \
        check(#__VA_ARGS__, expected, expected_length, actual, actual_length); \
    } while (0)

#define SAME_AS_LIBC(...) SAME_AS_LIBC_SIZE(128, __VA_ARGS__)

int main(void)
{
    SAME_AS_LIBC("plain text, %d%%", 100);
    SAME_AS_LIBC("%c%c|%3c|%-3c|", 'o', 'k', 'r', 'l');

    SAME_AS_LIBC("%s|%8s|%-8s|%2s|", "abc", "abc", "abc", "abc");
    SAME_AS_LIBC("%.2s|%.9s|%6.2s|%-6.2s|%.0s|", "abc", "abc", "abc", "abc", "abc");
    SAME_AS_LIBC("%*s|%-*s|%*s|%.*s|", 5, "a", 5, "b", -5, "c", 2, "defg");

    SAME_AS_LIBC("%d %i %d %d", 0, -1, INT_MAX, INT_MIN);
    SAME_AS_LIBC("%5d|%-5d|%05d|%2d|", 42, 42, 42, 12345);
    SAME_AS_LIBC("%5d|%-5d|%05d|%2d|", -42, -42, -42, -12345);
    SAME_AS_LIBC("%u %u %08u", 0u, UINT_MAX, 1234u);
    SAME_AS_LIBC("%x %X %08x %-8x|%8X|", 0xbeefu, 0xbeefu, 0xbeefu, 0xbeefu, 0xbeefu);

    SAME_AS_LIBC("%hhd %hhu %hd %hu", (signed char)-1, (unsigned char)200,
                 (short)-300, (unsigned short)60000);
    SAME_AS_LIBC("%ld %lu %lx", LONG_MIN, ULONG_MAX, ULONG_MAX);
    SAME_AS_LIBC("%lld %llu %llx", LLONG_MIN, ULLONG_MAX, ULLONG_MAX);
    SAME_AS_LIBC("%zu %zx", SIZE_MAX, SIZE_MAX);
    SAME_AS_LIBC("%d %lld %s %llu %c", 1, 2LL, "three", 4ULL, '5');

    SAME_AS_LIBC_SIZE(5, "%s", "truncated");
    SAME_AS_LIBC_SIZE(4, "%d", 1234);
    SAME_AS_LIBC_SIZE(5, "%d", 1234);
    SAME_AS_LIBC_SIZE(1, "%d", 1234);
    SAME_AS_LIBC_SIZE(0, "%d", 1234);

    // Where C leaves the result open, or ours differs on purpose.
    char text[64], expected[64];
    int length = ksnprintf(text, sizeof text, "%p", (void *)0x8000);
    snprintf(expected, sizeof expected, "0x%0*x", (int)(2 * sizeof(void *)), 0x8000);
    check("%p", expected, (int)strlen(expected), text, length);

    const char *null_string = NULL, *unknown = "a%5qb%";
    length = ksnprintf(text, sizeof text, "%s", null_string);
    check("null %s", "(null)", 6, text, length);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-security"
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
    length = ksnprintf(text, sizeof text, unknown);
#pragma GCC diagnostic pop
    check("unknown", "a%5qb%", 6, text, length);

    length = kprintf("to the %s: %d\n", "console", 7);
    check("kprintf", "to the console: 7\n", 18, console, length);

    if (failures == 0)
        printf("PASS: printf test (%d checks)\n", checks);
    return failures != 0;
}
