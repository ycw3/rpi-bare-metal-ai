#include "kprintf.h"

#include <stdbool.h>
#include <stdint.h>

#include "console.h"

// Where formatted characters go: a buffer, or the console if buffer is NULL.
struct output {
    char *buffer;
    size_t size;
    size_t length; // characters produced so far, including any that didn't fit
};

struct spec {
    bool left_align;
    bool zero_pad;
    int width;
    int precision; // -1 if not given
};

static void put(struct output *out, char c)
{
    if (!out->buffer)
        console_putc(c);
    else if (out->length + 1 < out->size)
        out->buffer[out->length] = c;
    out->length++;
}

static void put_repeated(struct output *out, char c, int count)
{
    while (count-- > 0)
        put(out, c);
}

static void put_string(struct output *out, const struct spec *spec, const char *s)
{
    if (!s)
        s = "(null)";

    int length = 0;
    while ((spec->precision < 0 || length < spec->precision) && s[length])
        length++;

    int padding = spec->width - length;
    if (!spec->left_align)
        put_repeated(out, ' ', padding);
    for (int i = 0; i < length; i++)
        put(out, s[i]);
    if (spec->left_align)
        put_repeated(out, ' ', padding);
}

// prefix goes before the digits and before any zero padding: "-" or "0x".
static void put_number(struct output *out, const struct spec *spec,
                       unsigned long long value, unsigned base, bool uppercase,
                       const char *prefix)
{
    const char *digit_chars = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    char digits[20]; // 2^64 - 1 has 20 decimal digits
    int count = 0;
    do {
        digits[count++] = digit_chars[value % base]; // least significant first
        value /= base;
    } while (value);

    int prefix_length = 0;
    while (prefix[prefix_length])
        prefix_length++;

    int padding = spec->width - prefix_length - count;
    bool zeros = spec->zero_pad && !spec->left_align;

    if (!spec->left_align && !zeros)
        put_repeated(out, ' ', padding);
    for (int i = 0; i < prefix_length; i++)
        put(out, prefix[i]);
    if (zeros)
        put_repeated(out, '0', padding);
    while (count > 0)
        put(out, digits[--count]);
    if (spec->left_align)
        put_repeated(out, ' ', padding);
}

enum length { LENGTH_CHAR, LENGTH_SHORT, LENGTH_INT, LENGTH_LONG, LENGTH_LLONG, LENGTH_SIZE };

static enum length parse_length(const char **format)
{
    const char *f = *format;
    enum length length = LENGTH_INT;

    if (f[0] == 'h' && f[1] == 'h') {
        length = LENGTH_CHAR;
        f += 2;
    } else if (f[0] == 'h') {
        length = LENGTH_SHORT;
        f += 1;
    } else if (f[0] == 'l' && f[1] == 'l') {
        length = LENGTH_LLONG;
        f += 2;
    } else if (f[0] == 'l') {
        length = LENGTH_LONG;
        f += 1;
    } else if (f[0] == 'z') {
        length = LENGTH_SIZE;
        f += 1;
    }

    *format = f;
    return length;
}

// va_list may be an array type, so it is wrapped in a struct to let helper
// functions advance the caller's copy on every platform.
struct arguments {
    va_list list;
};

static int parse_count(const char **format, struct arguments *args)
{
    if (**format == '*') {
        (*format)++;
        return va_arg(args->list, int);
    }

    int count = 0;
    while (**format >= '0' && **format <= '9')
        count = count * 10 + (*(*format)++ - '0');
    return count;
}

static unsigned long long next_unsigned(struct arguments *args, enum length length)
{
    switch (length) {
    case LENGTH_CHAR:  return (unsigned char)va_arg(args->list, unsigned);
    case LENGTH_SHORT: return (unsigned short)va_arg(args->list, unsigned);
    case LENGTH_LONG:  return va_arg(args->list, unsigned long);
    case LENGTH_LLONG: return va_arg(args->list, unsigned long long);
    case LENGTH_SIZE:  return va_arg(args->list, size_t);
    default:           return va_arg(args->list, unsigned);
    }
}

static long long next_signed(struct arguments *args, enum length length)
{
    switch (length) {
    case LENGTH_CHAR:  return (signed char)va_arg(args->list, int);
    case LENGTH_SHORT: return (short)va_arg(args->list, int);
    case LENGTH_LONG:  return va_arg(args->list, long);
    case LENGTH_LLONG: return va_arg(args->list, long long);
    case LENGTH_SIZE:  return va_arg(args->list, ptrdiff_t);
    default:           return va_arg(args->list, int);
    }
}

static void format_output(struct output *out, const char *format, va_list list)
{
    struct arguments args;
    va_copy(args.list, list);

    while (*format) {
        if (*format != '%') {
            put(out, *format++);
            continue;
        }

        const char *start = format++; // to print it as is if we can't parse it
        struct spec spec = { .precision = -1 };

        for (;; format++) {
            if (*format == '-')
                spec.left_align = true;
            else if (*format == '0')
                spec.zero_pad = true;
            else
                break;
        }

        spec.width = parse_count(&format, &args);
        if (spec.width < 0) { // a negative * width means left-align
            spec.left_align = true;
            spec.width = -spec.width;
        }

        if (*format == '.') {
            format++;
            spec.precision = parse_count(&format, &args);
        }

        enum length length = parse_length(&format);

        switch (*format) {
        case 'c': {
            char c = (char)va_arg(args.list, int);
            if (!spec.left_align)
                put_repeated(out, ' ', spec.width - 1);
            put(out, c);
            if (spec.left_align)
                put_repeated(out, ' ', spec.width - 1);
            break;
        }
        case 's':
            put_string(out, &spec, va_arg(args.list, const char *));
            break;
        case 'd':
        case 'i': {
            long long value = next_signed(&args, length);
            // Negate as unsigned: the most negative value has no positive twin.
            unsigned long long magnitude = value;
            if (value < 0)
                magnitude = 0 - magnitude;
            put_number(out, &spec, magnitude, 10, false, value < 0 ? "-" : "");
            break;
        }
        case 'u':
            put_number(out, &spec, next_unsigned(&args, length), 10, false, "");
            break;
        case 'x':
        case 'X':
            put_number(out, &spec, next_unsigned(&args, length), 16, *format == 'X', "");
            break;
        case 'p': // always full width: 0x00008000
            spec.zero_pad = true;
            spec.left_align = false;
            spec.width = 2 + 2 * (int)sizeof(void *);
            put_number(out, &spec, (uintptr_t)va_arg(args.list, void *), 16, false, "0x");
            break;
        case '%':
            put(out, '%');
            break;
        default: // unknown: show it, so the mistake is visible
            while (start < format)
                put(out, *start++);
            continue; // *format itself is handled as ordinary text
        }
        format++;
    }

    va_end(args.list);
}

int kvprintf(const char *format, va_list args)
{
    struct output out = { 0 };
    format_output(&out, format, args);
    return (int)out.length;
}

int kprintf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = kvprintf(format, args);
    va_end(args);
    return length;
}

int kvsnprintf(char *buffer, size_t size, const char *format, va_list args)
{
    char none;
    struct output out = { .buffer = size ? buffer : &none, .size = size };
    format_output(&out, format, args);
    if (size)
        buffer[out.length < size ? out.length : size - 1] = '\0';
    return (int)out.length;
}

int ksnprintf(char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = kvsnprintf(buffer, size, format, args);
    va_end(args);
    return length;
}
