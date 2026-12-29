// Tests kernel/screen.c and kernel/escape.c on this computer, with a pretend display.
//
// "screen_test show 24 80" shows what the screen has after printing what comes from the input.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// To look at its variables.
#include "kernel/screen.c"

static unsigned width = 20 * FONT_WIDTH, height = 6 * FONT_HEIGHT;
static int failures;

bool framebuffer_init(struct framebuffer *result)
{
    *result = (struct framebuffer){
        .pixels = calloc(width * height, sizeof(uint32_t)),
        .width = width, .height = height, .stride = width,
    };
    return true;
}

int copy_to_program(uintptr_t address, const void *data, size_t size)
{
    (void)address, (void)data, (void)size;
    return 0;
}

static void print(const char *text)
{
    while (*text)
        screen_putc(*text++);
}

// Checks all rows, separated by |, without the spaces at the end, and where the cursor is.
static void check(const char *input, const char *expected, unsigned row, unsigned column)
{
    print("\033c"); // start with an empty screen
    print(input);
    char actual[1000];
    int length = 0;
    for (unsigned y = 0; y < rows; y++) {
        int end = length;
        for (unsigned x = 0; x < columns; x++) {
            actual[length++] = now.cells[y][x].c;
            if (now.cells[y][x].c != ' ')
                end = length;
        }
        length = end;
        actual[length++] = '|';
    }
    while (length > 0 && actual[length - 1] == '|')
        length--;
    actual[length] = '\0';
    if (strcmp(actual, expected) != 0 || now.row != row || now.column != column) {
        failures++;
        printf("FAIL: \"");
        for (const char *c = input; *c; c++)
            printf(*c < ' ' ? "\\x%02x" : "%c", *c);
        printf("\" shows \"%s\" with the cursor at %u,%u instead of \"%s\" at %u,%u\n", actual,
               now.row, now.column, expected, row, column);
    }
}

static void check_colors(const char *input, unsigned column, uint32_t text, uint32_t behind)
{
    print("\033c");
    print(input);
    uint8_t colors = now.cells[0][column].colors;
    // The first pixel of a character is always empty.
    if (escape_colors[colors & 0xF] != text || escape_colors[colors >> 4] != behind
        || fb.pixels[column * FONT_WIDTH] != (0xFF000000u | behind)) {
        failures++;
        printf("FAIL: the colors of \"%s\" are %02x\n", input + 1, colors);
    }
}

static void show(int argc, char **argv)
{
    height = (argc > 2 ? atoi(argv[2]) : 24) * FONT_HEIGHT;
    width = (argc > 3 ? atoi(argv[3]) : 80) * FONT_WIDTH;
    screen_init();
    int c;
    while ((c = getchar()) != EOF)
        screen_putc(c);
    for (unsigned y = 0; y < rows; y++) {
        for (unsigned x = 0; x < columns; x++)
            putchar(now.cells[y][x].c);
        putchar('\n');
    }
    printf("%u %u\n", now.row, now.column);
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        show(argc, argv);
        return 0;
    }
    screen_init();

    check("one\r\ntwo\tx\by", "one|two     y", 1, 9);
    check("12345678901234567890", "12345678901234567890", 0, 20);
    check("12345678901234567890\nx", "12345678901234567890|x", 1, 1);
    check("12345678901234567890x", "12345678901234567890|x", 1, 1);
    check("1\n2\n3\n4\n5\n6\n7", "2|3|4|5|6|7", 5, 1);
    check("12345678901234567890\033[Kx", "1234567890123456789x", 0, 20);

    // Moving the cursor. It never leaves the screen.
    check("\033[3;5Hx\033[Hy\033[2Bz\033[A\033[3D.", "y|.| z  x", 1, 1);
    check("\033[99;99Hx", "|||||                   x", 5, 20);
    check("abcdef\033[3Gx\033[4dy", "abxdef|||   y", 3, 4);
    check("ab\0337\033[5;5Hx\0338c", "abc||||    x", 0, 3);

    // Erasing
    check("abcdef\033[3D\033[K", "abc", 0, 3);
    check("abcdef\033[3D\033[1K", "    ef", 0, 3);
    check("abcdef\033[3D\033[2K", "", 0, 3);
    check("1\n2\n3\033[2;1H\033[J", "1", 1, 0);
    check("1\n2\n3\033[2;1H\033[1J", "||3", 1, 0);
    check("1\n2\n3\033[2J", "", 2, 1);

    // Moving what is there
    check("abcdef\033[1;3H\033[2P", "abef", 0, 2);
    check("abcdef\033[1;3H\033[2@", "ab  cdef", 0, 2);
    check("abcdef\033[1;3H\033[2X", "ab  ef", 0, 2);
    check("1\n2\n3\n4\033[2;2H\033[L", "1||2|3|4", 1, 0);
    check("1\n2\n3\n4\033[2;2H\033[2M", "1|4", 1, 0);
    check("1\n2\n3\033[S", "2|3", 2, 1);
    check("1\n2\n3\033[2T", "||1|2|3", 2, 1);
    check("1\n2\n3\033[99M", "1|2", 2, 0);

    // Only some of the rows
    check("1\n2\n3\n4\n5\n6\033[2;4r\033[4;1H\nx", "1|3|4|x|5|6", 3, 1);
    check("1\n2\n3\n4\n5\n6\033[2;4r\033[2;1H\033Mx", "1|x|2|3|5|6", 1, 1);
    check("1\n2\n3\n4\n5\n6\033[2;4r\033[r\n\n\n\n\n\nx", "2|3|4|5|6|x", 5, 1);

    // The other screen
    check("one\033[?1049h\033[Htwo", "two", 0, 3);
    check("one\033[?1049h\033[H\n\ntwo\033[?1049l", "one", 0, 3);

    // Things that we don't know, or that are wrong
    check("a\033[12;34zb\033]0;title\ac\033(Bd", "abcd", 0, 4);
    check("\033[1;2;3;4;5;6;7;8;9;10;11;12mx", "x", 0, 1);
    check("\033[99999999999Bx", "|||||x", 5, 1);
    check("a\033\033[Cb", "a b", 0, 3);
    check("\033[5\nx", "|x", 1, 1);

    check_colors("\033[31mx", 0, 0xC04040, 0x000000);
    check_colors("\033[1;32;44mx", 0, 0x60E060, 0x5080E0);
    check_colors("\033[7mx", 0, 0x000000, 0xD0D0D0);
    check_colors("\033[31;7m\033[mx", 0, 0xD0D0D0, 0x000000);
    check_colors("\033[31;42m\033[39mx", 0, 0xD0D0D0, 0x40B040);
    check_colors("\033[38;5;9mx", 0, 0xFF6060, 0x000000);
    check_colors("\033[38;5;196mx", 0, 0xFF6060, 0x000000); // from the cube
    check_colors("\033[38;2;0;200;0;41mx", 0, 0x40B040, 0xC04040);
    check_colors("\033[44m\033[K", 5, 0xD0D0D0, 0x5080E0);
    check_colors("\033[?25l", 0, 0xD0D0D0, 0x000000); // no cursor

    print("\033c");
    if (fb.pixels[0] != (0xFF000000u | 0xD0D0D0)) {
        failures++;
        printf("FAIL: there is no cursor\n");
    }

    printf("%s: screen test\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
