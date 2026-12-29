// terminal: a window with a shell in it. "terminal PROGRAM..." runs a program instead, and
// keeps the window open when it has ended.

#include <fcntl.h>
#include <pty.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "escape.h"
#include "gui/widget.h"

#define CELL_WIDTH   8
#define CELL_HEIGHT  16
#define SPACE        3
#define MAX_COLUMNS  240
#define MAX_ROWS     100
#define MAX_LINES    500 // that can be scrolled back to

enum { COPY, PASTE, CLEAR, EXIT };

static struct menu_item terminal_items[] = {
    { "&Clear", NULL, CLEAR, false, false },
    { NULL, NULL, 0, false, false },
    { "E&xit", NULL, EXIT, false, false },
};
static struct menu_item edit_items[] = {
    { "&Copy", NULL, COPY, false, false },
    { "&Paste", NULL, PASTE, false, false },
};
static const struct menu menus[] = {
    { "&Terminal", terminal_items, 3 },
    { "&Edit", edit_items, 2 },
};

static int master = -1; // our side of the pseudo terminal, or -1 when the program has ended
static bool keep_open;

struct cell {
    char c;
    uint8_t colors; // from escape_pack_colors()
};

// Everything that was printed, as lines. The array is used in a circle: when it's full, the
// oldest line makes room for a new one. The program can only change the last ones, as many as
// fit in the window. Those are the "screen", and its rows start at 0.
struct text {
    struct cell (*lines)[MAX_COLUMNS];
    int max_lines;
    int first_line, line_count;
    int column, row; // where the next character goes
};

static struct cell normal_lines[MAX_LINES][MAX_COLUMNS], other_lines[MAX_ROWS][MAX_COLUMNS];
static struct text normal = { .lines = normal_lines, .max_lines = MAX_LINES, .line_count = 1 };
// Programs such as editors switch to this one, so that the text from before comes back when
// they end. It has no lines to scroll back to.
static struct text other = { .lines = other_lines };
static struct text *text = &normal;

static struct escape_parser parser;
static struct text_style style;
static int top, bottom; // the first and last row that scroll. Usually all of them do
static int saved_column, saved_row;
static bool cursor_is_hidden;

static int columns = 80, rows = 25; // that fit in the window
static struct scroll_bar bar = { .step = 1 };

// What is selected, as positions: line * MAX_COLUMNS + column.
static int selection_start, selection_end;

static struct cell *get_line(int number)
{
    return text->lines[(text->first_line + number) % text->max_lines];
}

// Printing

static int limit(int value, int end)
{
    return value < 0 ? 0 : value >= end ? end - 1 : value;
}

// New empty places get the background color that text would have.
static void erase(struct cell *line, int from, int to)
{
    struct text_style empty = { .foreground = default_style.foreground,
                                .background = style.background };
    for (int i = from; i < to; i++)
        line[i] = (struct cell){ ' ', escape_pack_colors(empty) };
}

static void add_line(void)
{
    if (text->line_count < text->max_lines)
        text->line_count++;
    else
        text->first_line = (text->first_line + 1) % text->max_lines;
    erase(get_line(text->line_count - 1), 0, MAX_COLUMNS);
}

static int first_row(void) // the line that it is
{
    return text->line_count > rows ? text->line_count - rows : 0;
}

// The lines of the screen appear when they are used for the first time.
static struct cell *get_row(int row)
{
    while (first_row() + row >= text->line_count)
        add_line();
    return get_line(first_row() + row);
}

// Moves the rows from first to last up, or down if count is negative.
static void move_rows(int first, int last, int count)
{
    get_row(last);
    int size = last - first + 1;
    int distance = count < 0 ? -count : count;
    distance = distance > size ? size : distance;
    for (int i = 0; i < size; i++) {
        int to = count > 0 ? first + i : last - i;
        int from = count > 0 ? to + distance : to - distance;
        if (from >= first && from <= last)
            memcpy(get_row(to), get_row(from), sizeof *text->lines);
        else
            erase(get_row(to), 0, MAX_COLUMNS);
    }
}

static void new_line(void)
{
    text->column = 0;
    if (text->row != bottom) {
        if (text->row + 1 < rows)
            text->row++;
    } else if (top > 0 || bottom < rows - 1) {
        move_rows(top, bottom, 1);
    } else { // the line at the top is kept, to scroll back to
        get_row(bottom);
        add_line();
    }
}

static void print_text(char c)
{
    switch (c) {
    case '\n':
        new_line();
        get_row(text->row);
        break;
    case '\r':
        text->column = 0;
        break;
    case '\b':
        if (text->column > 0)
            text->column--;
        break;
    case '\t':
        do
            print_text(' ');
        while (text->column % 8 != 0);
        break;
    default:
        if (c < ' ')
            break;
        if (text->column >= columns)
            new_line();
        get_row(text->row)[text->column++] = (struct cell){ c, escape_pack_colors(style) };
    }
}

// Escape sequences. kernel/screen.c understands the same ones, and explains them.

static void move_cursor(int column, int row)
{
    text->column = limit(column, columns);
    text->row = limit(row, rows);
}

static void empty_other_screen(void)
{
    // With exactly this many lines, adding one always takes away the first.
    other = (struct text){ .lines = other_lines, .max_lines = rows };
    get_row(rows - 1);
}

static void switch_screen(bool to_other)
{
    if (to_other == (text == &other))
        return;
    int column = text->column, row = text->row;
    text = to_other ? &other : &normal;
    if (to_other) {
        empty_other_screen();
        move_cursor(column, row);
    }
}

static void run_short_command(void)
{
    int column = text->column;
    switch (parser.command) {
    case '7':
        saved_column = text->column;
        saved_row = text->row;
        break;
    case '8': move_cursor(saved_column, saved_row); break;
    case 'D':
        new_line();
        text->column = column;
        break;
    case 'E': new_line(); break;
    case 'M':
        if (text->row == top)
            move_rows(top, bottom, -1);
        else if (text->row > 0)
            text->row--;
        break;
    case 'c':
        switch_screen(false);
        style = default_style;
        cursor_is_hidden = false;
        top = 0;
        bottom = rows - 1;
        for (int i = 0; i < rows; i++)
            erase(get_row(i), 0, MAX_COLUMNS);
        move_cursor(0, 0);
        break;
    }
}

static void answer_position(void)
{
    char answer[32];
    int length = snprintf(answer, sizeof answer, "\033[%d;%dR", text->row + 1, text->column + 1);
    if (master >= 0)
        write(master, answer, length);
}

static void run_command(void)
{
    if (parser.is_short) {
        run_short_command();
        return;
    }
    if (parser.is_private) {
        bool on = parser.command == 'h';
        if (parser.numbers[0] == 25)
            cursor_is_hidden = !on;
        else if (parser.numbers[0] == 1049 || parser.numbers[0] == 47)
            switch_screen(on);
        return;
    }
    if (parser.command == 'm') {
        escape_change_style(&parser, &style);
        return;
    }

    text->column = limit(text->column, columns);
    int column = text->column, row = text->row;
    int n = escape_number(&parser, 0, 1);
    int count = columns - column < n ? columns - column : n;
    struct cell *line = get_row(row);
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
    case 'J':
        n = escape_number(&parser, 0, 0);
        erase(line, n == 0 ? column : 0, n == 1 ? column + 1 : MAX_COLUMNS);
        for (int i = n == 0 ? row + 1 : 0; i < (n == 1 ? row : rows); i++)
            erase(get_row(i), 0, MAX_COLUMNS);
        break;
    case 'K':
        n = escape_number(&parser, 0, 0);
        erase(line, n == 0 ? column : 0, n == 1 ? column + 1 : MAX_COLUMNS);
        break;
    case 'X': erase(line, column, column + count); break;
    case 'P':
        memmove(line + column, line + column + count, (columns - column - count) * sizeof *line);
        erase(line, columns - count, columns);
        break;
    case '@':
        memmove(line + column + count, line + column, (columns - column - count) * sizeof *line);
        erase(line, column, column + count);
        break;
    case 'L':
    case 'M':
        if (row < top || row > bottom)
            break;
        move_rows(row, bottom, parser.command == 'L' ? -n : n);
        text->column = 0;
        break;
    case 'S': move_rows(top, bottom, n); break;
    case 'T': move_rows(top, bottom, -n); break;
    case 'r':
        n = limit(n - 1, rows);
        row = limit(escape_number(&parser, 1, rows) - 1, rows);
        if (n < row) {
            top = n;
            bottom = row;
            move_cursor(0, 0);
        }
        break;
    case 's':
        saved_column = column;
        saved_row = row;
        break;
    case 'u': move_cursor(saved_column, saved_row); break;
    case 'n':
        if (n == 6)
            answer_position();
        break;
    }
}

static void print(char c)
{
    switch (escape_parse(&parser, c)) {
    case ESCAPE_TEXT: print_text(c); break;
    case ESCAPE_DONE: run_command(); break;
    case ESCAPE_MORE: break;
    }
}

// The window

static struct rect text_place(const struct window *window)
{
    struct rect r = window_inside(window);
    r.width -= SCROLL_BAR_WIDTH;
    return r;
}

static void update_bar(struct window *window, bool follow)
{
    struct rect r = window_inside(window);
    bar.place = rect_make(r.x + r.width - SCROLL_BAR_WIDTH + 1, r.y - 1, SCROLL_BAR_WIDTH,
                          r.height + 2);
    bar.total = text->line_count;
    bar.visible = rows;
    scroll_bar_move(&bar, follow ? text->line_count : bar.position);
}

// Draws the text of one line, and what is behind it. Neighbors with the same colors are drawn
// together.
static void draw_line(struct bitmap *to, int x, int y, const struct cell *line)
{
    char part[MAX_COLUMNS];
    for (int start = 0, end; start < columns; start = end) {
        uint8_t colors = line[start].colors;
        for (end = start; end < columns && line[end].colors == colors; end++)
            part[end - start] = line[end].c;
        if (colors >> 4 != default_style.background)
            draw_fill(to, rect_make(x + start * CELL_WIDTH, y, (end - start) * CELL_WIDTH,
                                    CELL_HEIGHT), escape_colors[colors >> 4]);
        draw_text_n(to, x + start * CELL_WIDTH, y, &font_fixed, escape_colors[colors & 0xF],
                    part, end - start);
    }
}

static void draw(struct window *window)
{
    struct bitmap *to = &window->canvas;
    struct rect place = text_place(window);
    draw_fill(to, place, BLACK);
    int from = selection_start < selection_end ? selection_start : selection_end;
    int until = selection_start < selection_end ? selection_end : selection_start;
    for (int row = 0; row < rows && bar.position + row < text->line_count; row++) {
        int line = bar.position + row, y = place.y + SPACE + row * CELL_HEIGHT;
        draw_line(to, place.x + SPACE, y, get_line(line));

        int start = from - line * MAX_COLUMNS, end = until - line * MAX_COLUMNS;
        start = start < 0 ? 0 : start;
        end = end > columns ? columns : end;
        if (start < end)
            draw_inverted(to, rect_make(place.x + SPACE + start * CELL_WIDTH, y,
                                        (end - start) * CELL_WIDTH, CELL_HEIGHT));
    }
    if (master >= 0 && !cursor_is_hidden) {
        int row = first_row() + text->row - bar.position;
        struct rect cursor = rect_make(place.x + SPACE + text->column * CELL_WIDTH,
                                       place.y + SPACE + row * CELL_HEIGHT, CELL_WIDTH,
                                       CELL_HEIGHT);
        if (window->has_focus)
            draw_inverted(to, rect_intersect(cursor, place));
        else
            draw_outline(to, rect_intersect(cursor, place),
                         escape_colors[default_style.foreground]);
    }
    scroll_bar_draw(&bar, to);
}

static void resized(struct window *window)
{
    struct rect place = text_place(window);
    int cursor_line = first_row() + text->row;
    columns = limit((place.width - 2 * SPACE) / CELL_WIDTH, MAX_COLUMNS + 1);
    rows = limit((place.height - 2 * SPACE) / CELL_HEIGHT, MAX_ROWS + 1);
    columns = columns < 1 ? 1 : columns;
    rows = rows < 1 ? 1 : rows;
    top = 0;
    bottom = rows - 1;
    // The program draws the other screen again when it hears about the new size.
    if (text == &other)
        empty_other_screen();
    move_cursor(text->column, text == &other ? 0 : cursor_line - first_row());
    update_bar(window, true);
    struct winsize size = { .ws_row = rows, .ws_col = columns };
    if (master >= 0)
        ioctl(master, TIOCSWINSZ, &size);
}

static void bar_changed(void *window)
{
    window_redraw(window);
}

// The program on the other side

static void program_ended(struct window *window)
{
    gui_unwatch(master);
    close(master);
    master = -1;
    if (!keep_open) {
        window_close(window);
        return;
    }
    for (const char *c = "\n[The program has ended.]"; *c; c++)
        print(*c);
}

static void read_output(void *data)
{
    struct window *window = data;
    char output[4096];
    int size = read(master, output, sizeof output);
    for (int i = 0; i < size; i++)
        print(output[i]);
    if (size <= 0)
        program_ended(window);
    selection_start = selection_end = 0; // the lines may have moved
    update_bar(window, true);
    window_redraw(window);
}

static bool start_program(char **program)
{
    struct winsize size = { .ws_row = rows, .ws_col = columns };
    pid_t pid = forkpty(&master, NULL, NULL, &size);
    if (pid == 0) {
        execvp(program[0], program);
        perror(program[0]);
        _exit(127);
    }
    return pid > 0;
}

// The clipboard. See editor.c.

static void copy(void)
{
    int from = selection_start < selection_end ? selection_start : selection_end;
    int until = selection_start < selection_end ? selection_end : selection_start;
    int fd = shm_open("/clipboard", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    for (int line = from / MAX_COLUMNS; fd >= 0 && line * MAX_COLUMNS < until; line++) {
        const struct cell *cells = get_line(line);
        int start = from - line * MAX_COLUMNS, end = until - line * MAX_COLUMNS;
        start = start < 0 ? 0 : start;
        bool is_whole = end > columns;
        end = is_whole ? columns : end;
        while (end > start && cells[end - 1].c == ' ') // the lines are filled up with spaces
            end--;
        char copied[MAX_COLUMNS];
        for (int i = start; i < end; i++)
            copied[i - start] = cells[i].c;
        write(fd, copied, end > start ? end - start : 0);
        if (is_whole)
            write(fd, "\n", 1);
    }
    close(fd);
}

static void paste(void)
{
    char copied[512]; // not more, because it goes through the keyboard's buffer
    int fd = shm_open("/clipboard", O_RDONLY, 0);
    int size = fd >= 0 ? read(fd, copied, sizeof copied) : 0;
    if (size > 0)
        write(master, copied, size);
    close(fd);
}

// What the user does

static void command(struct window *window, int command)
{
    switch (command) {
    case COPY:  copy(); break;
    case PASTE: paste(); break;
    case EXIT:  window_close(window); break;
    case CLEAR:
        if (text == &other)
            break; // it belongs to the program
        memmove(text->lines[0], get_row(text->row), sizeof *text->lines);
        text->first_line = text->row = 0;
        text->line_count = 1;
        update_bar(window, true);
        window_redraw(window);
        break;
    }
}

static void prepare_menus(struct window *window)
{
    (void)window;
    edit_items[0].is_disabled = selection_start == selection_end;
    edit_items[1].is_disabled = master < 0;
}

static int position_at(const struct window *window, int x, int y)
{
    struct rect place = text_place(window);
    int at_column = limit((x - place.x - SPACE + CELL_WIDTH / 2) / CELL_WIDTH, columns + 1);
    int line = limit(bar.position + (y - place.y - SPACE) / CELL_HEIGHT, text->line_count);
    return line * MAX_COLUMNS + at_column;
}

static void mouse(struct window *window, const struct mouse_event *event)
{
    bool is_press = event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE;
    if (event->action == MOUSE_WHEEL) {
        scroll_bar_move(&bar, bar.position + 3 * event->wheel);
    } else if (bar.held_part || (is_press && rect_contains(bar.place, event->x, event->y))) {
        scroll_bar_mouse(&bar, event);
        return;
    } else if (is_press) {
        selection_start = selection_end = position_at(window, event->x, event->y);
    } else if (event->action == MOUSE_MOVE && (event->buttons & BUTTON_LEFT)) {
        selection_end = position_at(window, event->x, event->y);
    } else {
        return;
    }
    window_redraw(window);
}

static void key(struct window *window, const struct key_event *event)
{
    if (!event->is_down)
        return;
    const char *escape = escape_for_key(event->key);
    bool is_page_key = event->key == KEY_PAGE_UP || event->key == KEY_PAGE_DOWN;
    if (is_page_key && text == &normal) {
        scroll_bar_move(&bar, bar.position + (event->key == KEY_PAGE_UP ? 1 - rows : rows - 1));
        window_redraw(window);
    } else if (escape && master >= 0) {
        write(master, escape, strlen(escape));
    } else if (event->character && master >= 0) {
        write(master, &event->character, 1);
    }
}

int main(int argc, char **argv)
{
    static char *shell[] = { "sh", NULL };
    char **program = argc > 1 ? argv + 1 : shell;
    keep_open = argc > 1;
    style = default_style;
    bottom = rows - 1;
    erase(get_line(0), 0, MAX_COLUMNS);

    char title[64] = "Terminal";
    if (argc > 1)
        snprintf(title, sizeof title, "Terminal - %.50s", argv[1]);
    struct window *window = window_open(title, ANYWHERE, ANYWHERE,
                                        columns * CELL_WIDTH + 2 * SPACE + SCROLL_BAR_WIDTH,
                                        rows * CELL_HEIGHT + 2 * SPACE + MENU_BAR_HEIGHT,
                                        WINDOW_NORMAL);
    if (!window)
        return 1;
    window_set_icon(window, "terminal");
    window_set_menus(window, menus, 2);
    window->draw = draw;
    window->resized = resized;
    window->mouse = mouse;
    window->key = key;
    window->command = command;
    window->prepare_menus = prepare_menus;
    bar.changed = bar_changed;
    bar.owner = window;

    if (!start_program(program)) {
        dialog_error("Terminal", "There are too many terminals already.");
        return 1;
    }
    gui_watch(master, read_output, window);
    return gui_run();
}
