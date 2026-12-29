#include "screen.h"

#include "arch/mmu.h"
#include "escape.h"
#include "font.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "screen_info.h"
#include "user_memory.h"

#define TAB_WIDTH 8

// Enough for 1920 pixels across, and for 1080 down before the font is doubled.
#define MAX_COLUMNS (1920 / FONT_WIDTH)
#define MAX_ROWS    (1080 / FONT_HEIGHT)

static struct framebuffer fb;
static unsigned scale; // screen pixels per font pixel, in each direction
static unsigned columns, rows;

// What the screen shows. Scrolling works from this, because reading pixels back is very slow.
struct cell {
    char c;
    uint8_t colors; // from escape_pack_colors()
};

// The cursor's column equals `columns` after a line is filled exactly. The next
// character then wraps, but a newline doesn't leave a blank line behind.
struct contents {
    struct cell cells[MAX_ROWS][MAX_COLUMNS];
    unsigned column, row; // of the cursor
};
static struct contents now;

// Programs such as editors switch to another screen, so that the text from before comes back
// when they end. This is what the first one showed.
static struct contents before;
static bool is_other_screen;

static struct escape_parser parser;
static struct text_style style;
static unsigned top, bottom; // the first and last row that scroll. Usually all of them do
static unsigned saved_column, saved_row;
static bool cursor_is_hidden;

static bool is_lent; // to a program

static void draw_cell(unsigned column, unsigned row, bool inverted)
{
    if (is_lent)
        return;
    struct cell cell = now.cells[row][column];
    const uint8_t *glyph = font_glyphs[cell.c - FONT_FIRST];
    if (inverted)
        cell.colors = cell.colors << 4 | cell.colors >> 4;
    uint32_t on = 0xFF000000u | escape_colors[cell.colors & 0xF];
    uint32_t off = 0xFF000000u | escape_colors[cell.colors >> 4];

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
    if (now.column < columns && !cursor_is_hidden)
        draw_cell(now.column, now.row, visible);
}

// Only draws what changes.
static void set_cell(unsigned column, unsigned row, struct cell cell)
{
    struct cell *old = &now.cells[row][column];
    if (old->c == cell.c && old->colors == cell.colors)
        return;
    *old = cell;
    draw_cell(column, row, false);
}

// New empty places get the background color that text would have.
static struct cell empty_cell(void)
{
    return (struct cell){ ' ', escape_pack_colors((struct text_style){
        .foreground = default_style.foreground, .background = style.background }) };
}

static void erase(unsigned row, unsigned from_column, unsigned to_column)
{
    for (unsigned column = from_column; column < to_column; column++)
        set_cell(column, row, empty_cell());
}

static void erase_rows(unsigned from, unsigned to)
{
    for (unsigned row = from; row < to; row++)
        erase(row, 0, columns);
}

// Moves the rows from first to last up. What is moved out at the top is gone.
static void move_up(unsigned first, unsigned last, unsigned count)
{
    if (count > last - first + 1)
        count = last - first + 1;
    for (unsigned row = first; row + count <= last; row++) {
        for (unsigned column = 0; column < columns; column++)
            set_cell(column, row, now.cells[row + count][column]);
    }
    erase_rows(last + 1 - count, last + 1);
}

static void move_down(unsigned first, unsigned last, unsigned count)
{
    if (count > last - first + 1)
        count = last - first + 1;
    for (unsigned row = last; row >= first + count; row--) {
        for (unsigned column = 0; column < columns; column++)
            set_cell(column, row, now.cells[row - count][column]);
    }
    erase_rows(first, first + count);
}

static void new_line(void)
{
    now.column = 0;
    if (now.row == bottom)
        move_up(top, bottom, 1);
    else if (now.row + 1 < rows)
        now.row++;
}

static void put_visible(char c)
{
    if (now.column == columns)
        new_line();
    set_cell(now.column, now.row, (struct cell){ c, escape_pack_colors(style) });
    now.column++;
}

static void draw_everything(void)
{
    for (unsigned y = 0; y < fb.height; y++) {
        for (unsigned x = 0; x < fb.width; x++)
            fb.pixels[y * fb.stride + x] = 0xFF000000u | escape_colors[default_style.background];
    }
    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++) {
            struct cell cell = now.cells[row][column];
            if (cell.c != ' ' || cell.colors >> 4 != default_style.background)
                draw_cell(column, row, false);
        }
    }
    draw_cursor(true);
}

// Escape sequences

static unsigned limit(int value, unsigned end)
{
    return value < 0 ? 0 : (unsigned)value >= end ? end - 1 : (unsigned)value;
}

static void move_cursor(int column, int row)
{
    now.column = limit(column, columns);
    now.row = limit(row, rows);
}

static void switch_screen(bool to_other)
{
    if (to_other == is_other_screen)
        return;
    is_other_screen = to_other;
    if (to_other) {
        before = now;
        erase_rows(0, rows);
        return;
    }
    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++)
            set_cell(column, row, before.cells[row][column]);
    }
    now.column = before.column;
    now.row = before.row;
}

// Everything except for the text goes back to normal.
static void reset_modes(void)
{
    parser = (struct escape_parser){ 0 };
    style = default_style;
    top = 0;
    bottom = rows - 1;
    cursor_is_hidden = false;
}

static void run_private_command(void)
{
    bool on = parser.command == 'h';
    if (parser.command != 'h' && parser.command != 'l')
        return;
    if (parser.numbers[0] == 25)
        cursor_is_hidden = !on;
    else if (parser.numbers[0] == 1049 || parser.numbers[0] == 47)
        switch_screen(on);
}

// Sequences that consist of the Escape and one character.
static void run_short_command(void)
{
    switch (parser.command) {
    case '7':
        saved_column = now.column;
        saved_row = now.row;
        break;
    case '8':
        move_cursor(saved_column, saved_row);
        break;
    case 'D':
    case 'E': {
        unsigned column = now.column;
        new_line();
        now.column = parser.command == 'D' ? column : 0;
        break;
    }
    case 'M':
        if (now.row == top)
            move_down(top, bottom, 1);
        else if (now.row > 0)
            now.row--;
        break;
    case 'c':
        switch_screen(false);
        reset_modes();
        erase_rows(0, rows);
        move_cursor(0, 0);
        break;
    }
}

static void run_command(void)
{
    if (parser.is_short) {
        run_short_command();
        return;
    }
    if (parser.is_private) {
        run_private_command();
        return;
    }

    if (parser.command == 'm') {
        escape_change_style(&parser, &style);
        return;
    }

    // After a line is filled exactly, the cursor counts as being on the last character.
    now.column = limit(now.column, columns);
    int column = now.column, row = now.row;
    int n = escape_number(&parser, 0, 1);
    int count = (int)columns - column < n ? (int)columns - column : n;
    switch (parser.command) {
    case 'A': move_cursor(column, row - n); break;
    case 'B': move_cursor(column, row + n); break;
    case 'C': move_cursor(column + n, row); break;
    case 'D': move_cursor(column - n, row); break;
    case 'E': move_cursor(0, row + n); break;
    case 'F': move_cursor(0, row - n); break;
    case 'G': move_cursor(n - 1, row); break;
    case 'd': move_cursor(column, n - 1); break;
    case 'H':
    case 'f': move_cursor(escape_number(&parser, 1, 1) - 1, n - 1); break;

    case 'J': // erase the screen after the cursor, before it, or all of it
        n = escape_number(&parser, 0, 0);
        if (n != 1)
            erase(row, n == 0 ? column : 0, columns);
        else
            erase(row, 0, column + 1);
        erase_rows(n == 0 ? row + 1 : 0, n == 1 ? (unsigned)row : rows);
        break;
    case 'K': // the same for the line
        n = escape_number(&parser, 0, 0);
        erase(row, n == 0 ? column : 0, n == 1 ? (unsigned)column + 1 : columns);
        break;
    case 'X':
        erase(row, column, column + count);
        break;
    case 'P': // take out characters, and move the rest of the line
        for (int i = column; i + count < (int)columns; i++)
            set_cell(i, row, now.cells[row][i + count]);
        erase(row, columns - count, columns);
        break;
    case '@': // make room for some
        for (int i = columns - 1; i >= column + count; i--)
            set_cell(i, row, now.cells[row][i - count]);
        erase(row, column, column + count);
        break;
    case 'L': // the same for lines
    case 'M':
        if (now.row < top || now.row > bottom)
            break;
        (parser.command == 'L' ? move_down : move_up)(now.row, bottom, n);
        now.column = 0;
        break;
    case 'S': move_up(top, bottom, n); break;
    case 'T': move_down(top, bottom, n); break;

    case 'r': // only these rows scroll from now on
        n = limit(n - 1, rows);
        row = limit(escape_number(&parser, 1, rows) - 1, rows);
        if (n < row) {
            top = n;
            bottom = row;
            move_cursor(0, 0);
        }
        break;
    case 's':
        saved_column = now.column;
        saved_row = now.row;
        break;
    case 'u': move_cursor(saved_column, saved_row); break;
    }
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

    reset_modes();
    for (unsigned row = 0; row < rows; row++) {
        for (unsigned column = 0; column < columns; column++)
            now.cells[row][column] = empty_cell();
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

    enum escape_result result = escape_parse(&parser, c);
    if (result == ESCAPE_MORE)
        return;

    draw_cursor(false);
    if (result == ESCAPE_DONE) {
        run_command();
        draw_cursor(true);
        return;
    }
    switch (c) {
    case '\n':
        new_line();
        break;
    case '\r':
        now.column = 0;
        break;
    case '\b':
        if (now.column > 0)
            now.column--;
        break;
    case '\t':
        do
            put_visible(' ');
        while (now.column % TAB_WIDTH != 0 && now.column < columns);
        break;
    case '\a': // there is no bell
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
    // A program may have been in the middle of something with the text, too.
    if (rows > 0)
        reset_modes();
    if (!is_lent)
        return;
    is_lent = false;
    draw_everything();
}
