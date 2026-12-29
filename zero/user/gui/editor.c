// Text that can be edited: one line, as in dialogs, or a whole document.
//
// The text is one long string. Positions in it are the number of characters before them. To
// find a line, we count from the start, which is fast enough for texts that people write.

#include <ctype.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "widget.h"

#define BLINK_MS       500
#define SIDE_SPACE     4
#define CLIPBOARD_NAME "/clipboard"
#define TAB_WIDTH      32 // pixels

static int minimum(int a, int b)
{
    return a < b ? a : b;
}

static int maximum(int a, int b)
{
    return a > b ? a : b;
}

// Where things are in the text

static int line_start(const struct editor *e, int at)
{
    while (at > 0 && e->text[at - 1] != '\n')
        at--;
    return at;
}

static int line_end(const struct editor *e, int at)
{
    while (at < e->length && e->text[at] != '\n')
        at++;
    return at;
}

static int line_number(const struct editor *e, int at)
{
    int number = 0;
    for (int i = 0; i < at; i++)
        number += e->text[i] == '\n';
    return number;
}

static int find_line(const struct editor *e, int number)
{
    int at = 0;
    while (number > 0 && at < e->length)
        number -= e->text[at++] == '\n';
    return number > 0 ? e->length : at;
}

static int width_of(const struct editor *e, int x, char c)
{
    return c == '\t' ? TAB_WIDTH - x % TAB_WIDTH : text_width_n(e->font, &c, 1);
}

// How far from the start of its line this position is, in pixels, and the other way round.
static int x_of(const struct editor *e, int at)
{
    int x = 0;
    for (int i = line_start(e, at); i < at; i++)
        x += width_of(e, x, e->text[i]);
    return x;
}

static int find_x(const struct editor *e, int start, int wanted)
{
    int x = 0, at = start;
    while (at < e->length && e->text[at] != '\n') {
        int width = width_of(e, x, e->text[at]);
        if (x + width / 2 >= wanted)
            break;
        x += width;
        at++;
    }
    return at;
}

static int selection_start(const struct editor *e)
{
    return minimum(e->cursor, e->anchor);
}

static int selection_end(const struct editor *e)
{
    return maximum(e->cursor, e->anchor);
}

bool editor_has_selection(const struct editor *e)
{
    return e->cursor != e->anchor;
}

// Drawing

static int row_height(const struct editor *e)
{
    return e->font->height + 1;
}

static struct rect text_place(const struct editor *e)
{
    struct rect r = rect_shrink(e->widget.place, 1);
    if (!e->is_single_line) {
        r.width -= SCROLL_BAR_WIDTH - 1;
        r.height -= SCROLL_BAR_WIDTH - 1;
    }
    return r;
}

static int top_space(const struct editor *e)
{
    return e->is_single_line ? (text_place(e).height - e->font->height) / 2 : 2;
}

static void update_bars(struct editor *e)
{
    struct rect all = e->widget.place, text = text_place(e);
    const int size = SCROLL_BAR_WIDTH;
    e->vertical.place = rect_make(all.x + all.width - size, all.y, size, all.height - size + 1);
    e->vertical.total = line_number(e, e->length) + 1;
    e->vertical.visible = maximum((text.height - 4) / row_height(e), 1);
    e->horizontal.place = rect_make(all.x, all.y + all.height - size, all.width - size + 1, size);
    e->horizontal.visible = text.width - 2 * SIDE_SPACE;
    int widest = 0;
    for (int at = 0; at <= e->length; at = line_end(e, at) + 1)
        widest = maximum(widest, x_of(e, line_end(e, at)) + 2);
    e->horizontal.total = widest;
    scroll_bar_move(&e->vertical, e->vertical.position);
    scroll_bar_move(&e->horizontal, e->horizontal.position);
}

static void draw_row(struct editor *e, struct bitmap *to, int at, int y)
{
    int x = 0, left = text_place(e).x + SIDE_SPACE - e->horizontal.position;
    bool has_focus = widget_has_focus(&e->widget);
    for (;; at++) {
        if (at == e->cursor && has_focus && e->is_cursor_visible)
            draw_fill(to, rect_make(left + x, y, 1, e->font->height), BLACK);
        if (at >= e->length || e->text[at] == '\n')
            break;
        int width = width_of(e, x, e->text[at]);
        bool is_selected = has_focus && at >= selection_start(e) && at < selection_end(e);
        if (is_selected)
            draw_fill(to, rect_make(left + x, y, width, row_height(e)), NAVY);
        if (e->text[at] != '\t')
            draw_text_n(to, left + x, y, e->font, is_selected ? WHITE : BLACK, &e->text[at], 1);
        x += width;
    }
}

static void draw(struct widget *widget, struct bitmap *to)
{
    struct editor *e = (struct editor *)widget;
    update_bars(e);
    draw_fill(to, widget->place, WHITE);

    struct rect text = text_place(e), clip = to->clip;
    to->clip = rect_intersect(clip, text);
    int at = find_line(e, e->vertical.position);
    for (int y = text.y + top_space(e); y < text.y + text.height; y += row_height(e)) {
        draw_row(e, to, at, y);
        at = line_end(e, at) + 1;
        if (at > e->length)
            break;
    }
    to->clip = clip;
    draw_outline(to, widget->place, BLACK);
    if (!e->is_single_line) {
        scroll_bar_draw(&e->vertical, to);
        scroll_bar_draw(&e->horizontal, to);
        struct rect corner = rect_make(e->vertical.place.x + 1, e->horizontal.place.y + 1,
                                       SCROLL_BAR_WIDTH - 2, SCROLL_BAR_WIDTH - 2);
        draw_fill(to, corner, SILVER);
    }
}

// Moving the cursor

static void show_cursor(struct editor *e)
{
    update_bars(e);
    int line = line_number(e, e->cursor), x = x_of(e, e->cursor);
    if (line < e->vertical.position)
        scroll_bar_move(&e->vertical, line);
    else if (line >= e->vertical.position + e->vertical.visible)
        scroll_bar_move(&e->vertical, line - e->vertical.visible + 1);
    if (x < e->horizontal.position)
        scroll_bar_move(&e->horizontal, x - 20);
    else if (x >= e->horizontal.position + e->horizontal.visible)
        scroll_bar_move(&e->horizontal, x - e->horizontal.visible + 20);
    e->is_cursor_visible = true;
    widget_redraw(&e->widget);
}

// With extend set, everything between the old and the new position is selected too.
static void move_cursor(struct editor *e, int at, bool extend)
{
    e->cursor = minimum(maximum(at, 0), e->length);
    if (!extend)
        e->anchor = e->cursor;
    e->wanted_x = x_of(e, e->cursor);
    e->is_typing = false;
    show_cursor(e);
}

static void move_lines(struct editor *e, int lines, bool extend)
{
    int line = maximum(line_number(e, e->cursor) + lines, 0);
    int wanted = e->wanted_x;
    int start = line_start(e, find_line(e, line));
    move_cursor(e, find_x(e, start, wanted), extend);
    e->wanted_x = wanted; // so that a short line on the way doesn't change the column
}

static bool is_word(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

static int next_word(const struct editor *e, int at, int direction)
{
    int before = direction < 0 ? -1 : 0;
    while (at + before >= 0 && at + before < e->length && !is_word(e->text[at + before]))
        at += direction;
    while (at + before >= 0 && at + before < e->length && is_word(e->text[at + before]))
        at += direction;
    return at;
}

void editor_select(struct editor *e, int start, int end)
{
    e->anchor = minimum(maximum(start, 0), e->length);
    move_cursor(e, end, true);
}

// Changing the text

static void check(const void *memory)
{
    if (!memory)
        exit(1); // out of memory
}

static void remember_for_undo(struct editor *e)
{
    free(e->undo_text);
    e->undo_text = malloc(e->length + 1);
    check(e->undo_text);
    memcpy(e->undo_text, e->text, e->length);
    e->undo_length = e->length;
    e->undo_cursor = e->cursor;
}

static void after_change(struct editor *e)
{
    e->is_modified = true;
    e->wanted_x = x_of(e, e->cursor);
    show_cursor(e);
    if (e->changed)
        e->changed(e);
}

static void replace(struct editor *e, int start, int end, const char *text, int length)
{
    int new_length = e->length - (end - start) + length;
    if (new_length + 1 > e->capacity) {
        e->capacity = new_length * 2 + 64;
        e->text = realloc(e->text, e->capacity);
        check(e->text);
    }
    memmove(e->text + start + length, e->text + end, e->length - end);
    memcpy(e->text + start, text, length);
    e->length = new_length;
    e->cursor = e->anchor = start + length;
    after_change(e);
}

void editor_insert(struct editor *e, const char *text, int length)
{
    remember_for_undo(e);
    e->is_typing = false;
    replace(e, selection_start(e), selection_end(e), text, length);
}

// Undo takes back everything that was typed since the cursor was last moved.
static void type(struct editor *e, char c)
{
    if (!e->is_typing || editor_has_selection(e))
        remember_for_undo(e);
    replace(e, selection_start(e), selection_end(e), &c, 1);
    e->is_typing = true;
}

static void delete(struct editor *e, int direction)
{
    if (!editor_has_selection(e))
        e->anchor = minimum(maximum(e->cursor + direction, 0), e->length);
    if (!editor_has_selection(e))
        return;
    remember_for_undo(e);
    e->is_typing = false;
    replace(e, selection_start(e), selection_end(e), "", 0);
}

void editor_undo(struct editor *e)
{
    if (!e->undo_text)
        return;
    // Undoing it a second time brings it back.
    char *text = e->undo_text;
    int length = e->undo_length, cursor = e->undo_cursor;
    e->undo_text = NULL;
    remember_for_undo(e);
    replace(e, 0, e->length, text, length);
    free(text);
    move_cursor(e, cursor, false);
}

void editor_set_text(struct editor *e, const char *text, int length)
{
    replace(e, 0, e->length, text, length);
    free(e->undo_text);
    e->undo_text = NULL;
    e->is_modified = false;
    move_cursor(e, e->is_single_line ? length : 0, false);
}

const char *editor_get_text(struct editor *e)
{
    e->text[e->length] = '\0'; // there is always room for this
    return e->text;
}

// The clipboard is a file in memory, so that all programs can use it.

void editor_copy(struct editor *e)
{
    if (!editor_has_selection(e))
        return;
    int fd = shm_open(CLIPBOARD_NAME, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;
    write(fd, e->text + selection_start(e), selection_end(e) - selection_start(e));
    close(fd);
}

void editor_paste(struct editor *e)
{
    struct stat info;
    int fd = shm_open(CLIPBOARD_NAME, O_RDONLY, 0);
    if (fd < 0)
        return;
    char *text = fstat(fd, &info) == 0 ? malloc(info.st_size + 1) : NULL;
    int length = text ? read(fd, text, info.st_size) : 0;
    close(fd);
    for (int i = 0; e->is_single_line && i < length; i++) {
        if (text[i] == '\n')
            length = i;
    }
    if (length > 0)
        editor_insert(e, text, length);
    free(text);
}

// The mouse and the keyboard

static int position_at(const struct editor *e, int x, int y)
{
    struct rect text = text_place(e);
    int row = (y - text.y - top_space(e)) / row_height(e);
    if (y < text.y + top_space(e))
        row = -1;
    int start = find_line(e, maximum(e->vertical.position + (e->is_single_line ? 0 : row), 0));
    return find_x(e, line_start(e, start), x - text.x - SIDE_SPACE + e->horizontal.position);
}

static void mouse(struct widget *widget, const struct mouse_event *event)
{
    struct editor *e = (struct editor *)widget;
    if (event->action == MOUSE_WHEEL) {
        if (scroll_bar_move(&e->vertical, e->vertical.position + 3 * event->wheel))
            widget_redraw(widget);
        return;
    }

    bool is_press = event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE;
    struct scroll_bar *bars[] = { &e->vertical, &e->horizontal };
    for (int i = 0; i < 2 && !e->is_single_line; i++) {
        if (bars[i]->held_part
            || (is_press && rect_contains(bars[i]->place, event->x, event->y))) {
            scroll_bar_mouse(bars[i], event);
            return;
        }
    }

    int at = position_at(e, event->x, event->y);
    if (event->action == MOUSE_DOWN)
        move_cursor(e, at, false);
    else if (event->action == MOUSE_DOUBLE)
        editor_select(e, next_word(e, at < e->length && is_word(e->text[at]) ? at + 1 : at, -1),
                      next_word(e, at, 1));
    else if (event->action == MOUSE_MOVE && (event->buttons & BUTTON_LEFT))
        move_cursor(e, at, true);
}

static bool key(struct widget *widget, const struct key_event *event)
{
    struct editor *e = (struct editor *)widget;
    bool shift = event->modifiers & MODIFIER_SHIFT, ctrl = event->modifiers & MODIFIER_CTRL;
    if (!event->is_down || (event->modifiers & MODIFIER_ALT))
        return false;

    int page = maximum(e->vertical.visible - 1, 1);
    switch (event->key) {
    case KEY_LEFT:
        move_cursor(e, ctrl ? next_word(e, e->cursor, -1) : e->cursor - 1, shift);
        return true;
    case KEY_RIGHT:
        move_cursor(e, ctrl ? next_word(e, e->cursor, 1) : e->cursor + 1, shift);
        return true;
    case KEY_HOME:
        move_cursor(e, ctrl ? 0 : line_start(e, e->cursor), shift);
        return true;
    case KEY_END:
        move_cursor(e, ctrl ? e->length : line_end(e, e->cursor), shift);
        return true;
    case KEY_BACKSPACE:
        delete(e, -1);
        return true;
    case KEY_DELETE:
        delete(e, 1);
        return true;
    }
    if (!e->is_single_line) {
        switch (event->key) {
        case KEY_UP:        move_lines(e, -1, shift); return true;
        case KEY_DOWN:      move_lines(e, 1, shift); return true;
        case KEY_PAGE_UP:   move_lines(e, -page, shift); return true;
        case KEY_PAGE_DOWN: move_lines(e, page, shift); return true;
        case KEY_ENTER:     type(e, '\n'); return true;
        case KEY_TAB:       type(e, '\t'); return true;
        }
    }
    if (ctrl) { // in documents, the menu usually has these too
        switch (event->character + '@') {
        case 'A': editor_select(e, 0, e->length); return true;
        case 'C': editor_copy(e); return true;
        case 'V': editor_paste(e); return true;
        case 'X': editor_copy(e); delete(e, 0); return true;
        case 'Z': editor_undo(e); return true;
        }
        return false;
    }
    if (event->character < ' ' || event->character > '~')
        return false;
    type(e, event->character);
    return true;
}

static void blink(void *data)
{
    struct editor *e = data;
    e->is_cursor_visible = !e->is_cursor_visible;
    // Only the cursor, so that this costs almost nothing.
    struct rect text = text_place(e);
    int row = line_number(e, e->cursor) - e->vertical.position;
    int x = text.x + SIDE_SPACE + x_of(e, e->cursor) - e->horizontal.position;
    window_redraw_part(e->widget.window,
                       rect_intersect(text, rect_make(x, text.y + top_space(e) + row * row_height(e),
                                                      1, row_height(e))));
}

static void focus_changed(struct widget *widget, bool has_focus)
{
    struct editor *e = (struct editor *)widget;
    e->is_cursor_visible = true;
    if (has_focus)
        gui_every(BLINK_MS, blink, e);
    else
        gui_stop(blink, e);
}

static void free_editor(struct widget *widget)
{
    struct editor *e = (struct editor *)widget;
    gui_stop(blink, e);
    scroll_bar_release(&e->vertical);
    scroll_bar_release(&e->horizontal);
    free(e->text);
    free(e->undo_text);
}

static void bar_changed(void *owner)
{
    widget_redraw(owner);
}

static const struct widget_type editor_type = {
    .takes_focus = true, .cursor = CURSOR_TEXT, .draw = draw, .mouse = mouse, .key = key,
    .focus_changed = focus_changed, .free = free_editor,
};

struct editor *editor_add(struct window *window, struct rect place, bool is_single_line)
{
    struct editor *e = calloc(1, sizeof *e);
    check(e);
    e->widget.place = place;
    e->is_single_line = is_single_line;
    e->font = is_single_line ? &font_bold : &font_fixed;
    e->capacity = 64;
    e->text = malloc(e->capacity);
    check(e->text);
    e->vertical = (struct scroll_bar){ .step = 1, .changed = bar_changed, .owner = e };
    e->horizontal = (struct scroll_bar){
        .is_horizontal = true, .step = 24, .changed = bar_changed, .owner = e,
    };
    widget_add(window, &e->widget, &editor_type);
    return e;
}
