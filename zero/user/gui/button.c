// Buttons to press.

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "widget.h"

static void draw(struct widget *widget, struct bitmap *to)
{
    struct button *button = (struct button *)widget;
    struct rect r = widget->place;
    bool is_default = widget->window->default_button == widget;

    // The corners stay as they are, which makes them look round.
    draw_fill(to, rect_make(r.x + 1, r.y, r.width - 2, 1), BLACK);
    draw_fill(to, rect_make(r.x + 1, r.y + r.height - 1, r.width - 2, 1), BLACK);
    draw_fill(to, rect_make(r.x, r.y + 1, 1, r.height - 2), BLACK);
    draw_fill(to, rect_make(r.x + r.width - 1, r.y + 1, 1, r.height - 2), BLACK);
    r = rect_shrink(r, 1);
    if (is_default) {
        draw_outline(to, r, BLACK);
        r = rect_shrink(r, 1);
    }
    draw_fill(to, r, SILVER);
    if (button->is_pressed)
        draw_sunken(to, r, 1);
    else
        draw_raised(to, r, 2);

    int width = label_width(button->label), offset = button->is_pressed;
    int x = r.x + (r.width - width) / 2 + offset;
    int y = r.y + (r.height - font_bold.height) / 2 + offset;
    draw_label(to, x, y, BLACK, button->label);
    if (widget_has_focus(widget)) { // a dotted line around the text
        struct rect line = rect_make(x - 3, y - 1, width + 5, font_bold.height + 2);
        for (int i = 0; i < line.width; i += 2) {
            draw_fill(to, rect_make(line.x + i, line.y, 1, 1), BLACK);
            draw_fill(to, rect_make(line.x + i, line.y + line.height - 1, 1, 1), BLACK);
        }
        for (int i = 0; i < line.height; i += 2) {
            draw_fill(to, rect_make(line.x, line.y + i, 1, 1), BLACK);
            draw_fill(to, rect_make(line.x + line.width - 1, line.y + i, 1, 1), BLACK);
        }
    }
}

static void set_pressed(struct button *button, bool is_pressed)
{
    if (button->is_pressed != is_pressed)
        widget_redraw(&button->widget);
    button->is_pressed = is_pressed;
}

static void mouse(struct widget *widget, const struct mouse_event *event)
{
    struct button *button = (struct button *)widget;
    bool is_inside = rect_contains(widget->place, event->x, event->y);
    if (event->action == MOUSE_UP) {
        bool was_pressed = button->is_pressed;
        set_pressed(button, false);
        if (was_pressed && button->action)
            button->action(button);
    } else if (widget->window->captured == widget) {
        set_pressed(button, is_inside);
    }
}

static bool key(struct widget *widget, const struct key_event *event)
{
    struct button *button = (struct button *)widget;
    if (!event->is_down || (event->character != ' ' && event->key != KEY_ENTER))
        return false;
    if (button->action)
        button->action(button);
    return true;
}

static const struct widget_type button_type = {
    .takes_focus = true, .draw = draw, .mouse = mouse, .key = key,
};

struct button *button_add(struct window *window, struct rect place, const char *label,
                          void (*action)(struct button *button))
{
    struct button *button = calloc(1, sizeof *button);
    if (!button)
        exit(1);
    button->widget.place = place;
    button->action = action;
    strncpy(button->label, label, sizeof button->label - 1);
    widget_add(window, &button->widget, &button_type);
    return button;
}

bool button_press_letter(struct window *window, char letter)
{
    for (struct widget *w = window->widgets; w; w = w->next) {
        struct button *button = (struct button *)w;
        if (w->type == &button_type && letter
            && label_key(button->label) == tolower((unsigned char)letter)) {
            if (button->action)
                button->action(button);
            return true;
        }
    }
    return false;
}

void button_make_default(struct button *button)
{
    button->widget.window->default_button = &button->widget;
}

void button_make_cancel(struct button *button)
{
    button->widget.window->cancel_button = &button->widget;
}
