#include "screen.h"

#include "arch/mmu.h"
#include "font.h"
#include "hal.h"
#include "kerrno.h"
#include "screen_info.h"
#include "user_memory.h"

#define FOREGROUND 0xFFD0D0D0u
#define BACKGROUND 0xFF000000u
#define TAB_WIDTH  8

// Enough for 1920 pixels across, and for 1080 down before the font is doubled.
#define MAX_COLUMNS (1920 / FONT_WIDTH)
#define MAX_ROWS    (1080 / FONT_HEIGHT)

static struct framebuffer fb;
static unsigned scale; // screen pixels per font pixel, in each direction
static unsigned columns, rows;

// The cursor's column equals `columns` after a line is filled exactly. The next
// character then wraps, but a newline doesn't leave a blank line behind.
static unsigned cursor_column, cursor_row;

static bool is_lent; // to a program

// What the screen shows. Scrolling works from this, because reading pixels back
// is very slow.
static char cells[MAX_ROWS][MAX_COLUMNS];

static void draw_cell(unsigned column, unsigned row, bool inverted)
{
    if (is_lent)
        return;
    const uint8_t *glyph = font_glyphs[cells[row][column] - FONT_FIRST];
    uint32_t on = inverted ? BACKGROUND : FOREGROUND;
    uint32_t off = inverted ? FOREGROUND : BACKGROUND;

    uint32_t *line = fb.pixels + row * FONT_HEIGHT * scale * fb.stride
                   + column * FONT_WIDTH * scale;

    for (unsigned y = 0; y < FONT_HEIGHT; y++) {
        for (unsigned repeat_y = 0; repeat_y < scale; repeat_y++) {
            uint32_t *pixel = line;
            for (unsigned bit = 1u << (FONT_WIDTH - 1); bit; bit >>= 1) {
                uint32_t color = glyph[y] & bit ? on : off;
                for (unsigned repeat_x = 0; repeat_x < scale; repeat_x++)
                    *pixel++ = color;
            }
            line += fb.stride;
        }
    }
}

static void draw_cursor(bool visible)
{
    if (cursor_column < columns)
        draw_cell(cursor_column, cursor_row, visible);
}

// Moves every line up by one, redrawing only the characters that change.
static void scroll(void)
{
    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++) {
            char c = row + 1 < rows ? cells[row + 1][column] : ' ';
            if (cells[row][column] != c) {
                cells[row][column] = c;
                draw_cell(column, row, false);
            }
        }
    }
}

static void new_line(void)
{
    cursor_column = 0;
    if (cursor_row + 1 < rows)
        cursor_row++;
    else
        scroll();
}

static void put_visible(char c)
{
    if (cursor_column == columns)
        new_line();
    cells[cursor_row][cursor_column] = c;
    draw_cell(cursor_column, cursor_row, false);
    cursor_column++;
}

static void draw_everything(void)
{
    for (unsigned y = 0; y < fb.height; y++) {
        for (unsigned x = 0; x < fb.width; x++)
            fb.pixels[y * fb.stride + x] = BACKGROUND;
    }
    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++) {
            if (cells[row][column] != ' ')
                draw_cell(column, row, false);
        }
    }
    draw_cursor(true);
}

bool screen_init(void)
{
    if (!framebuffer_init(&fb))
        return false;

    // Double the font at 1080p, where 8x16 pixels would be tiny.
    scale = fb.height / 540;
    if (scale == 0)
        scale = 1;

    columns = fb.width / (FONT_WIDTH * scale);
    if (columns > MAX_COLUMNS)
        columns = MAX_COLUMNS;
    rows = fb.height / (FONT_HEIGHT * scale);
    if (rows > MAX_ROWS)
        rows = MAX_ROWS;

    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++)
            cells[row][column] = ' ';
    }
    draw_everything();
    return true;
}

void screen_get_size(unsigned *columns_result, unsigned *rows_result)
{
    *columns_result = columns;
    *rows_result = rows;
}

void screen_putc(char c)
{
    if (rows == 0) // no display
        return;

    draw_cursor(false);
    switch (c) {
    case '\n':
        new_line();
        break;
    case '\r':
        cursor_column = 0;
        break;
    case '\b':
        if (cursor_column > 0)
            cursor_column--;
        break;
    case '\t':
        do
            put_visible(' ');
        while (cursor_column % TAB_WIDTH != 0 && cursor_column < columns);
        break;
    default:
        put_visible(c >= FONT_FIRST && c <= FONT_LAST ? c : '?');
        break;
    }
    draw_cursor(true);
}

// Lending the screen to a program

int screen_open(struct file *file)
{
    (void)file;
    if (rows == 0)
        return -ENODEV;
    if (is_lent)
        return -EBUSY;
    is_lent = true;
    return 0;
}

int screen_control(struct file *file, unsigned request, uintptr_t argument)
{
    (void)file;
    if (request != SCREEN_GET_INFO)
        return -ENOTTY;
    struct screen_info info = {
        .width = fb.width, .height = fb.height, .stride = fb.stride,
        .size = PAGE_ROUND_UP(fb.height * fb.stride * sizeof *fb.pixels),
    };
    return copy_to_program(argument, &info, sizeof info);
}

void *screen_page(struct file *file, uint32_t number)
{
    (void)file;
    uint32_t count = PAGE_ROUND_UP(fb.height * fb.stride * sizeof *fb.pixels) / PAGE_SIZE;
    return number < count ? (uint8_t *)fb.pixels + number * PAGE_SIZE : NULL;
}

void screen_close(struct file *file)
{
    (void)file;
    screen_take_back();
}

void screen_take_back(void)
{
    if (!is_lent)
        return;
    is_lent = false;
    draw_everything();
}
