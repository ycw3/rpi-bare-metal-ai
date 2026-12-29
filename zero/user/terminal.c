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

#include "gui/widget.h"

#define CELL_WIDTH   8
#define CELL_HEIGHT  16
#define SPACE        3
#define MAX_COLUMNS  240
#define MAX_LINES    500 // that can be scrolled back to
#define TEXT_COLOR   0xD0D0D0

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

// Everything that was printed, as lines. The array is used in a circle: when it's full, the
// oldest line makes room for a new one.
static char lines[MAX_LINES][MAX_COLUMNS];
static int first_line, line_count = 1;
static int column; // where the next character goes, in the last line

static int columns = 80, rows = 25; // that fit in the window
static struct scroll_bar bar = { .step = 1 };

// What is selected, as positions: line * MAX_COLUMNS + column.
static int selection_start, selection_end;

static char *get_line(int number)
{
    return lines[(first_line + number) % MAX_LINES];
}

// Printing

static void new_line(void)
{
    column = 0;
    if (line_count < MAX_LINES)
        line_count++;
    else
        first_line = (first_line + 1) % MAX_LINES;
    memset(get_line(line_count - 1), ' ', MAX_COLUMNS);
}

static void print(char c)
{
    switch (c) {
    case '\n':
        new_line();
        break;
    case '\r':
        column = 0;
        break;
    case '\b':
        if (column > 0)
            column--;
        break;
    case '\t':
        do
            print(' ');
        while (column % 8 != 0);
        break;
    default:
        if (c < ' ')
            break;
        if (column >= columns)
            new_line();
        get_line(line_count - 1)[column++] = c;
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
    bar.total = line_count;
    bar.visible = rows;
    scroll_bar_move(&bar, follow ? line_count : bar.position);
}

static void draw(struct window *window)
{
    struct bitmap *to = &window->canvas;
    struct rect text = text_place(window);
    draw_fill(to, text, BLACK);
    int from = selection_start < selection_end ? selection_start : selection_end;
    int until = selection_start < selection_end ? selection_end : selection_start;
    for (int row = 0; row < rows && bar.position + row < line_count; row++) {
        int line = bar.position + row, y = text.y + SPACE + row * CELL_HEIGHT;
        draw_text_n(to, text.x + SPACE, y, &font_fixed, TEXT_COLOR, get_line(line), columns);

        int start = from - line * MAX_COLUMNS, end = until - line * MAX_COLUMNS;
        start = start < 0 ? 0 : start;
        end = end > columns ? columns : end;
        if (start < end)
            draw_inverted(to, rect_make(text.x + SPACE + start * CELL_WIDTH, y,
                                        (end - start) * CELL_WIDTH, CELL_HEIGHT));
    }
    if (master >= 0) {
        int row = line_count - 1 - bar.position;
        struct rect cursor = rect_make(text.x + SPACE + column * CELL_WIDTH,
                                       text.y + SPACE + row * CELL_HEIGHT, CELL_WIDTH, CELL_HEIGHT);
        if (window->has_focus)
            draw_inverted(to, rect_intersect(cursor, text));
        else
            draw_outline(to, rect_intersect(cursor, text), TEXT_COLOR);
    }
    scroll_bar_draw(&bar, to);
}

static void resized(struct window *window)
{
    struct rect text = text_place(window);
    columns = (text.width - 2 * SPACE) / CELL_WIDTH;
    rows = (text.height - 2 * SPACE) / CELL_HEIGHT;
    columns = columns < 1 ? 1 : columns > MAX_COLUMNS ? MAX_COLUMNS : columns;
    rows = rows < 1 ? 1 : rows;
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
    char text[4096];
    int size = read(master, text, sizeof text);
    for (int i = 0; i < size; i++)
        print(text[i]);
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
        const char *text = get_line(line);
        int start = from - line * MAX_COLUMNS, end = until - line * MAX_COLUMNS;
        start = start < 0 ? 0 : start;
        bool is_whole = end > columns;
        end = is_whole ? columns : end;
        while (end > start && text[end - 1] == ' ') // the lines are filled up with spaces
            end--;
        write(fd, text + start, end - start);
        if (is_whole)
            write(fd, "\n", 1);
    }
    close(fd);
}

static void paste(void)
{
    char text[512]; // not more, because it goes through the keyboard's buffer
    int fd = shm_open("/clipboard", O_RDONLY, 0);
    int size = fd >= 0 ? read(fd, text, sizeof text) : 0;
    if (size > 0)
        write(master, text, size);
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
        if (line_count > 1)
            memcpy(lines[0], get_line(line_count - 1), MAX_COLUMNS);
        first_line = 0;
        line_count = 1;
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
    struct rect text = text_place(window);
    int at_column = (x - text.x - SPACE + CELL_WIDTH / 2) / CELL_WIDTH;
    int line = bar.position + (y - text.y - SPACE) / CELL_HEIGHT;
    at_column = at_column < 0 ? 0 : at_column > columns ? columns : at_column;
    line = line < 0 ? 0 : line >= line_count ? line_count - 1 : line;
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
    if (event->key == KEY_PAGE_UP || event->key == KEY_PAGE_DOWN) {
        scroll_bar_move(&bar, bar.position + (event->key == KEY_PAGE_UP ? 1 - rows : rows - 1));
        window_redraw(window);
    } else if (event->character && master >= 0) {
        write(master, &event->character, 1);
    }
}

int main(int argc, char **argv)
{
    static char *shell[] = { "sh", NULL };
    char **program = argc > 1 ? argv + 1 : shell;
    keep_open = argc > 1;
    memset(lines, ' ', sizeof lines);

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
