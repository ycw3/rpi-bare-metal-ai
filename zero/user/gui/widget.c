#include "widget.h"

#include <stdlib.h>

#include "menu_bar.h"

void widget_add(struct window *window, struct widget *widget, const struct widget_type *type)
{
    widget->type = type;
    widget->window = window;
    // At the end, so that Tab goes through them in the order in which they were added.
    struct widget **link = &window->widgets;
    while (*link)
        link = &(*link)->next;
    *link = widget;
    if (type->takes_focus && !window->focused)
        window->focused = widget;
}

void widget_redraw(struct widget *widget)
{
    window_redraw_part(widget->window, widget->place);
}

bool widget_has_focus(const struct widget *widget)
{
    return widget->window->focused == widget && widget->window->has_focus;
}

static void tell_focus(struct widget *widget, bool has_focus)
{
    if (!widget)
        return;
    if (widget->type->focus_changed)
        widget->type->focus_changed(widget, has_focus);
    widget_redraw(widget);
}

void widget_focus(struct widget *widget)
{
    struct window *window = widget->window;
    if (window->focused == widget)
        return;
    struct widget *before = window->focused;
    window->focused = widget;
    if (window->has_focus) {
        tell_focus(before, false);
        tell_focus(widget, true);
    }
}

void widgets_focus_changed(struct window *window)
{
    if (!window->has_focus)
        menu_bar_close(window);
    tell_focus(window->focused, window->has_focus);
}

void widgets_draw(struct window *window)
{
    if (window->draw)
        window->draw(window);
    struct bitmap *to = &window->canvas;
    struct rect clip = to->clip;
    for (struct widget *w = window->widgets; w; w = w->next) {
        to->clip = rect_intersect(clip, w->place);
        if (!rect_is_empty(to->clip))
            w->type->draw(w, to);
    }
    to->clip = clip;
    menu_bar_draw(window);
}

void widgets_free(struct window *window)
{
    menu_bar_close(window);
    for (struct widget *w = window->widgets; w;) {
        struct widget *next = w->next;
        if (w->type->free)
            w->type->free(w);
        free(w);
        w = next;
    }
}

static struct widget *widget_at(struct window *window, int x, int y)
{
    for (struct widget *w = window->widgets; w; w = w->next) {
        if (rect_contains(w->place, x, y))
            return w;
    }
    return NULL;
}

void widgets_mouse(struct window *window, const struct mouse_event *event)
{
    if (menu_bar_mouse(window, event))
        return;

    // From when a button is pressed until it is released, one control gets everything.
    struct widget *w = window->captured ? window->captured
                                        : widget_at(window, event->x, event->y);
    if (event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE) {
        window->captured = w;
        if (w && w->type->takes_focus)
            widget_focus(w);
    } else if (event->action == MOUSE_UP) {
        window->captured = NULL;
    }

    static enum cursor cursor; // the last one that we told the server about
    static struct window *cursor_window;
    enum cursor wanted = w ? w->type->cursor : CURSOR_ARROW;
    if (wanted != cursor || window != cursor_window) {
        window_set_cursor(window, wanted);
        cursor = wanted;
        cursor_window = window;
    }

    if (w && w->type->mouse)
        w->type->mouse(w, event);
    else if (!w && window->mouse)
        window->mouse(window, event);
}

// Selects the next control that can have the keyboard, or the one before.
static void move_focus(struct window *window, bool backwards)
{
    struct widget *before = NULL, *after = NULL, *first = NULL, *last = NULL;
    bool is_past = false;
    for (struct widget *w = window->widgets; w; w = w->next) {
        if (!w->type->takes_focus)
            continue;
        first = first ? first : w;
        last = w;
        if (w == window->focused)
            is_past = true;
        else if (!is_past)
            before = w;
        else if (!after)
            after = w;
    }
    struct widget *next = backwards ? (before ? before : last) : (after ? after : first);
    if (next)
        widget_focus(next);
}

static bool press_button(struct widget *widget)
{
    struct button *button = (struct button *)widget;
    if (!button)
        return false;
    if (button->action)
        button->action(button);
    return true;
}

void widgets_key(struct window *window, const struct key_event *event)
{
    if (menu_bar_key(window, event))
        return;
    struct widget *focused = window->focused;
    if (focused && focused->type->key && focused->type->key(focused, event))
        return;
    if (event->is_down && event->key == KEY_TAB)
        move_focus(window, event->modifiers & MODIFIER_SHIFT);
    else if (event->is_down && event->key == KEY_ENTER && press_button(window->default_button))
        return;
    else if (event->is_down && event->key == KEY_ESCAPE && press_button(window->cancel_button))
        return;
    else if (event->is_down && button_press_letter(window, event->character))
        return;
    else if (window->key)
        window->key(window, event);
}
