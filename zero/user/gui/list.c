// Lists of things to choose from.

#include <ctype.h>
#include <stdlib.h>

#include "widget.h"

#define WHEEL_ROWS 3

static struct rect rows_place(const struct list *list)
{
    struct rect r = rect_shrink(list->widget.place, 1);
    r.width -= SCROLL_BAR_WIDTH - 1;
    return r;
}

static int visible_rows(const struct list *list)
{
    int rows = rows_place(list).height / list->row_height;
    return rows > 0 ? rows : 1;
}

// The program may have changed the size since the last time.
static void update_bar(struct list *list)
{
    struct rect r = list->widget.place;
    list->bar.place = rect_make(r.x + r.width - SCROLL_BAR_WIDTH, r.y, SCROLL_BAR_WIDTH, r.height);
    list->bar.total = list->count;
    list->bar.visible = visible_rows(list);
    scroll_bar_move(&list->bar, list->bar.position);
}

static void draw(struct widget *widget, struct bitmap *to)
{
    struct list *list = (struct list *)widget;
    update_bar(list);
    draw_fill(to, widget->place, WHITE);

    struct rect clip = to->clip, rows = rows_place(list);
    to->clip = rect_intersect(clip, rows);
    for (int i = 0; i <= visible_rows(list); i++) {
        int row = list->bar.position + i;
        if (row >= list->count)
            break;
        struct rect r = rect_make(rows.x, rows.y + i * list->row_height, rows.width,
                                  list->row_height);
        bool is_selected = row == list->selected;
        if (is_selected && widget_has_focus(widget))
            draw_fill(to, r, NAVY);
        else if (is_selected)
            draw_outline(to, r, NAVY);
        if (list->draw_row)
            list->draw_row(list, row, to, r, is_selected && widget_has_focus(widget) ? WHITE : BLACK);
    }
    to->clip = clip;
    draw_outline(to, widget->place, BLACK);
    scroll_bar_draw(&list->bar, to);
}

void list_select(struct list *list, int row)
{
    if (row >= list->count)
        row = list->count - 1;
    bool has_changed = row != list->selected;
    list->selected = row;
    update_bar(list);
    int first = list->bar.position, visible = visible_rows(list);
    if (row >= 0 && row < first)
        scroll_bar_move(&list->bar, row);
    else if (row >= first + visible)
        scroll_bar_move(&list->bar, row - visible + 1);
    widget_redraw(&list->widget);
    if (has_changed && list->selection_changed)
        list->selection_changed(list);
}

void list_set_count(struct list *list, int count)
{
    list->count = count;
    list->selected = count > 0 ? 0 : -1;
    list->bar.position = 0;
    widget_redraw(&list->widget);
    if (list->selection_changed)
        list->selection_changed(list);
}

static void mouse(struct widget *widget, const struct mouse_event *event)
{
    struct list *list = (struct list *)widget;
    if (event->action == MOUSE_WHEEL) {
        if (scroll_bar_move(&list->bar, list->bar.position + event->wheel * WHEEL_ROWS))
            widget_redraw(widget);
        return;
    }
    bool is_press = event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE;
    if (list->bar.held_part || (is_press && rect_contains(list->bar.place, event->x, event->y))) {
        scroll_bar_mouse(&list->bar, event);
        return;
    }

    struct rect rows = rows_place(list);
    int row = list->bar.position + (event->y - rows.y) / list->row_height;
    if (row < 0 || row >= list->count || event->y < rows.y)
        return;
    if (is_press || (event->action == MOUSE_MOVE && (event->buttons & BUTTON_LEFT)))
        list_select(list, row);
    if (event->action == MOUSE_DOUBLE && list->opened)
        list->opened(list);
}

// Goes to the next row that starts with this letter.
static bool go_to_letter(struct list *list, char c)
{
    if (!list->get_text || !isgraph((unsigned char)c))
        return false;
    for (int i = 1; i <= list->count; i++) {
        int row = (list->selected + i) % list->count;
        if (tolower((unsigned char)list->get_text(list, row)[0]) == tolower((unsigned char)c)) {
            list_select(list, row);
            return true;
        }
    }
    return true;
}

static bool key(struct widget *widget, const struct key_event *event)
{
    struct list *list = (struct list *)widget;
    if (!event->is_down || list->count == 0 || (event->modifiers & (MODIFIER_CTRL | MODIFIER_ALT)))
        return false;
    int page = visible_rows(list) - 1;
    int row = list->selected;
    switch (event->key) {
    case KEY_UP:        row -= 1; break;
    case KEY_DOWN:      row += 1; break;
    case KEY_PAGE_UP:   row -= page; break;
    case KEY_PAGE_DOWN: row += page; break;
    case KEY_HOME:      row = 0; break;
    case KEY_END:       row = list->count - 1; break;
    case KEY_ENTER:
        if (!list->opened || list->selected < 0)
            return false;
        list->opened(list);
        return true;
    default:
        return go_to_letter(list, event->character);
    }
    list_select(list, row < 0 ? 0 : row);
    return true;
}

static void bar_changed(void *owner)
{
    widget_redraw(owner);
}

static void free_list(struct widget *widget)
{
    scroll_bar_release(&((struct list *)widget)->bar);
}

static const struct widget_type list_type = {
    .takes_focus = true, .draw = draw, .mouse = mouse, .key = key, .free = free_list,
};

struct list *list_add(struct window *window, struct rect place)
{
    struct list *list = calloc(1, sizeof *list);
    if (!list)
        exit(1);
    list->widget.place = place;
    list->selected = -1;
    list->row_height = 18;
    list->bar.step = 1;
    list->bar.changed = bar_changed;
    list->bar.owner = &list->widget;
    widget_add(window, &list->widget, &list_type);
    return list;
}
