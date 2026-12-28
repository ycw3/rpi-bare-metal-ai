#include "win.h"

#include <time.h>

struct overlay overlay = { .mouse_x = 200, .mouse_y = 200, .menu_selected = -1 };

enum { COMMAND_RESTORE, COMMAND_MINIMIZE, COMMAND_MAXIMIZE, COMMAND_CLOSE };

static struct menu_item window_menu_items[] = {
    { "&Restore", NULL, COMMAND_RESTORE, false, false },
    { "Mi&nimize", NULL, COMMAND_MINIMIZE, false, false },
    { "Ma&ximize", NULL, COMMAND_MAXIMIZE, false, false },
    { NULL, NULL, 0, false, false },
    { "&Close", "Alt+F4", COMMAND_CLOSE, false, false },
};
const struct menu window_menu = { "", window_menu_items, 5 };

// What the user is in the middle of, while a mouse button is down.
static enum { NOTHING, MOVING, RESIZING, PRESSING, USING_CONTENTS } activity;
static struct window *busy_window;
static int busy_edges;
static enum frame_part busy_part;
static int start_x, start_y; // where the button was pressed

static uint8_t buttons;

#define DOUBLE_CLICK_MS 400

static long milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

// The overlay

static struct rect pointer_place(void)
{
    const struct pointer *pointer = &pointers[overlay.cursor];
    return rect_make(overlay.mouse_x - pointer->x, overlay.mouse_y - pointer->y, 17, 17);
}

static void damage_outline(void)
{
    struct rect r = overlay.outline;
    damage(rect_make(r.x, r.y, r.width, 3));
    damage(rect_make(r.x, r.y + r.height - 3, r.width, 3));
    damage(rect_make(r.x, r.y, 3, r.height));
    damage(rect_make(r.x + r.width - 3, r.y, 3, r.height));
}

static void show_outline(struct rect r)
{
    if (overlay.has_outline)
        damage_outline();
    overlay.has_outline = true;
    overlay.outline = r;
    damage_outline();
}

static void hide_outline(void)
{
    if (overlay.has_outline)
        damage_outline();
    overlay.has_outline = false;
}

static void show_pressed(struct window *w, enum frame_part part)
{
    if (overlay.pressed_window)
        damage(overlay.pressed_window->outside);
    overlay.pressed_window = part == PART_NONE ? NULL : w;
    overlay.pressed = part;
    if (overlay.pressed_window)
        damage(w->outside);
}

// The menu in the corner

static void close_menu(void)
{
    if (overlay.menu_window)
        damage(overlay.menu_place);
    overlay.menu_window = NULL;
}

static void open_menu(struct window *w)
{
    close_menu();
    window_menu_items[0].is_disabled = !w->is_minimized && !w->is_maximized;
    window_menu_items[1].is_disabled = w->is_minimized || !(w->options & WINDOW_MINIMIZE);
    window_menu_items[2].is_disabled = w->is_maximized || !(w->options & WINDOW_MAXIMIZE);
    int width, height;
    menu_get_size(&window_menu, &width, &height);
    struct rect contents = window_contents(w);
    int x = contents.x, y = contents.y - 1;
    if (w->is_minimized) {
        struct rect icon = window_icon_place(w);
        x = icon.x;
        y = icon.y - height;
    }
    overlay.menu_window = w;
    overlay.menu_place = rect_make(x < 0 ? 0 : x, y, width, height);
    overlay.menu_selected = -1;
    damage(overlay.menu_place);
}

static void select_in_menu(int item)
{
    if (item != overlay.menu_selected)
        damage(overlay.menu_place);
    overlay.menu_selected = item;
}

static void choose_in_menu(int item)
{
    struct window *w = overlay.menu_window;
    close_menu();
    if (item < 0)
        return;
    switch (window_menu_items[item].command) {
    case COMMAND_RESTORE:  window_restore(w); break;
    case COMMAND_MINIMIZE: window_minimize(w); break;
    case COMMAND_MAXIMIZE: window_restore(w); window_toggle_maximized(w); break;
    case COMMAND_CLOSE:    window_ask_to_close(w); break;
    }
}

void input_forget(const struct window *w)
{
    if (overlay.menu_window == w)
        close_menu();
    if (overlay.pressed_window == w)
        show_pressed(NULL, PART_NONE);
    if (overlay.next_window == w) {
        overlay.next_window = NULL;
        damage(switcher_place());
    }
    if (busy_window == w) {
        hide_outline();
        busy_window = NULL;
        activity = NOTHING;
    }
}

void input_popup_opened(struct window *popup)
{
    // The button that opened it may still be down. When it's released over an item of the
    // menu, the menu has to know.
    if (activity == USING_CONTENTS)
        busy_window = popup;
}

// The mouse

static struct window *window_at(int x, int y)
{
    for (int i = stack_size - 1; i >= 0; i--) {
        if (!stack[i]->is_minimized && rect_contains(stack[i]->outside, x, y))
            return stack[i];
    }
    for (int i = 0; i < stack_size; i++) { // icons are behind all windows
        if (stack[i]->is_minimized && rect_contains(window_icon_place(stack[i]), x, y))
            return stack[i];
    }
    return NULL;
}

// While a program shows a menu, it gets everything that the mouse does, even outside of it.
static struct window *find_popup(void)
{
    for (int i = stack_size - 1; i >= 0; i--) {
        if (stack[i]->options & WINDOW_POPUP)
            return stack[i];
    }
    return NULL;
}

static void send_mouse(const struct window *w, enum mouse_action action, int wheel)
{
    struct rect contents = window_contents(w);
    send_message(w, &(struct message){
        .type = MESSAGE_MOUSE, .value = action, .flags = buttons, .width = wheel,
        .x = overlay.mouse_x - contents.x, .y = overlay.mouse_y - contents.y,
    });
}

static bool is_double_click(uint8_t pressed)
{
    static long last_time;
    static int last_x, last_y;
    static uint8_t last_button;
    long now = milliseconds();
    int x = overlay.mouse_x - last_x, y = overlay.mouse_y - last_y;
    bool is_double = pressed == last_button && now - last_time < DOUBLE_CLICK_MS
                  && x * x + y * y < 25;
    last_time = is_double ? 0 : now; // a third press starts again
    last_x = overlay.mouse_x;
    last_y = overlay.mouse_y;
    last_button = pressed;
    return is_double;
}

static void press_on_icon(struct window *w, bool is_double)
{
    if (is_double)
        window_restore(w);
    else
        window_activate(w);
}

static void press(uint8_t pressed)
{
    int x = overlay.mouse_x, y = overlay.mouse_y;
    bool is_double = is_double_click(pressed);

    if (overlay.menu_window) {
        struct window *w = overlay.menu_window;
        if (rect_contains(overlay.menu_place, x, y))
            return; // the item is chosen when the button is released
        close_menu();
        // The second click on the box closes the window.
        if (window_at(x, y) == w && is_double && !w->is_minimized) {
            window_ask_to_close(w);
            return;
        }
    }
    struct window *popup = find_popup();
    if (popup) {
        busy_window = popup;
        activity = USING_CONTENTS;
        send_mouse(popup, is_double ? MOUSE_DOUBLE : MOUSE_DOWN, 0);
        return;
    }

    struct window *w = window_at(x, y);
    if (!w)
        return;
    if (w->is_minimized) {
        press_on_icon(w, is_double);
        return;
    }
    window_activate(w);
    if (w != active)
        return; // a dialog is in the way

    int edges = 0;
    enum frame_part part = frame_find(w->outside, window_frame_flags(w), x, y, &edges);
    busy_window = w;
    busy_edges = edges;
    busy_part = part;
    start_x = x;
    start_y = y;
    activity = NOTHING;
    if (part == PART_CONTENTS) {
        activity = USING_CONTENTS;
        send_mouse(w, is_double ? MOUSE_DOUBLE : MOUSE_DOWN, 0);
    } else if (!(pressed & BUTTON_LEFT)) {
        return;
    } else if (part == PART_MENU) {
        open_menu(w);
    } else if (part == PART_TITLE && is_double) {
        window_toggle_maximized(w);
    } else if (part == PART_TITLE && !w->is_maximized) {
        activity = MOVING;
    } else if (part == PART_BORDER) {
        activity = RESIZING;
    } else if (part == PART_MINIMIZE || part == PART_MAXIMIZE) {
        activity = PRESSING;
        show_pressed(w, part);
    }
}

#define MINIMUM_WIDTH  120
#define MINIMUM_HEIGHT 60

// Where the window would be if the button was released now.
static struct rect new_place(void)
{
    struct rect r = busy_window->outside;
    int x = overlay.mouse_x - start_x, y = overlay.mouse_y - start_y;
    if (activity == MOVING) {
        r.x += x;
        r.y += y;
        return r;
    }
    int right = r.x + r.width, bottom = r.y + r.height;
    if (busy_edges & EDGE_RIGHT)
        r.width = r.width + x > MINIMUM_WIDTH ? r.width + x : MINIMUM_WIDTH;
    if (busy_edges & EDGE_BOTTOM)
        r.height = r.height + y > MINIMUM_HEIGHT ? r.height + y : MINIMUM_HEIGHT;
    if (busy_edges & EDGE_LEFT) {
        r.width = r.width - x > MINIMUM_WIDTH ? r.width - x : MINIMUM_WIDTH;
        r.x = right - r.width;
    }
    if (busy_edges & EDGE_TOP) {
        r.height = r.height - y > MINIMUM_HEIGHT ? r.height - y : MINIMUM_HEIGHT;
        r.y = bottom - r.height;
    }
    return r;
}

static void release(void)
{
    if (overlay.menu_window) {
        int item = menu_find(&window_menu, overlay.menu_place, overlay.mouse_x, overlay.mouse_y);
        if (item >= 0)
            choose_in_menu(item);
    }

    struct window *w = busy_window;
    if (!w)
        return;
    switch (activity) {
    case MOVING:
    case RESIZING:
        if (overlay.has_outline) // otherwise the mouse hasn't moved
            window_move(w, new_place());
        hide_outline();
        break;
    case PRESSING:
        // It only counts if the mouse is still on the button.
        if (overlay.pressed == PART_MINIMIZE && overlay.pressed_window) {
            show_pressed(NULL, PART_NONE);
            window_minimize(w);
        } else if (overlay.pressed == PART_MAXIMIZE && overlay.pressed_window) {
            show_pressed(NULL, PART_NONE);
            window_toggle_maximized(w);
        }
        break;
    case USING_CONTENTS:
        send_mouse(w, MOUSE_UP, 0);
        break;
    case NOTHING:
        break;
    }
    activity = NOTHING;
    busy_window = NULL;
}

static enum cursor cursor_for(int edges)
{
    bool horizontal = edges & (EDGE_LEFT | EDGE_RIGHT), vertical = edges & (EDGE_TOP | EDGE_BOTTOM);
    if (horizontal && vertical)
        return !(edges & EDGE_LEFT) == !(edges & EDGE_TOP) ? CURSOR_DIAGONAL_DOWN
                                                           : CURSOR_DIAGONAL_UP;
    return horizontal ? CURSOR_HORIZONTAL : vertical ? CURSOR_VERTICAL : CURSOR_ARROW;
}

static enum cursor choose_cursor(void)
{
    if (activity == RESIZING)
        return cursor_for(busy_edges);
    if (activity == USING_CONTENTS)
        return busy_window->cursor;
    if (activity != NOTHING || overlay.menu_window || find_popup())
        return CURSOR_ARROW;
    const struct window *w = window_at(overlay.mouse_x, overlay.mouse_y);
    if (!w || w->is_minimized)
        return CURSOR_ARROW;
    int edges = 0;
    enum frame_part part = frame_find(w->outside, window_frame_flags(w), overlay.mouse_x,
                                      overlay.mouse_y, &edges);
    return part == PART_CONTENTS ? w->cursor : part == PART_BORDER ? cursor_for(edges)
                                                                   : CURSOR_ARROW;
}

static void move(void)
{
    int edges = 0;
    if (overlay.menu_window)
        select_in_menu(menu_find(&window_menu, overlay.menu_place, overlay.mouse_x,
                                 overlay.mouse_y));
    struct window *popup = find_popup();
    struct window *w = busy_window ? busy_window : popup ? popup
                     : window_at(overlay.mouse_x, overlay.mouse_y);
    if (!w)
        return;
    switch (activity) {
    case MOVING:
    case RESIZING:
        show_outline(new_place());
        break;
    case PRESSING: // the button goes up while the mouse isn't on it
        if (frame_find(w->outside, window_frame_flags(w), overlay.mouse_x, overlay.mouse_y,
                       &edges) == busy_part)
            show_pressed(w, busy_part);
        else
            show_pressed(NULL, PART_NONE);
        break;
    default:
        if (!w->is_minimized && !overlay.menu_window
            && (busy_window || popup
                || rect_contains(window_contents(w), overlay.mouse_x, overlay.mouse_y)))
            send_mouse(w, MOUSE_MOVE, 0);
        break;
    }
}

static int limit(int value, int maximum)
{
    return value < 0 ? 0 : value > maximum ? maximum : value;
}

static void handle_mouse(const struct input_event *event)
{
    damage(pointer_place());
    if (event->x || event->y) {
        overlay.mouse_x = limit(overlay.mouse_x + event->x, desktop.width - 1);
        overlay.mouse_y = limit(overlay.mouse_y + event->y, desktop.height - 1);
        move();
    }

    uint8_t pressed = event->buttons & ~buttons, released = buttons & ~event->buttons;
    buttons = event->buttons;
    if (pressed)
        press(pressed);
    if (released && !buttons)
        release();
    if (event->wheel) {
        struct window *w = window_at(overlay.mouse_x, overlay.mouse_y);
        if (w && !w->is_minimized)
            send_mouse(w, MOUSE_WHEEL, event->wheel);
    }
    overlay.cursor = choose_cursor();
    damage(pointer_place());
}

// The keyboard

// Each time that Tab is pressed while Alt is down, this goes one window further back.
static void choose_next_window(void)
{
    int from = stack_size - 1;
    for (int i = 0; i < stack_size; i++) {
        if (stack[i] == (overlay.next_window ? overlay.next_window : active))
            from = i;
    }
    for (int i = 1; i <= stack_size; i++) {
        struct window *w = stack[(from - i + stack_size) % stack_size];
        if (!(w->options & WINDOW_POPUP)) {
            overlay.next_window = w;
            break;
        }
    }
    damage(switcher_place());
}

static void switch_to_chosen(void)
{
    struct window *w = overlay.next_window;
    overlay.next_window = NULL;
    damage(switcher_place());
    if (w->is_minimized)
        window_restore(w);
    else
        window_activate(w);
}

static void handle_menu_key(const struct input_event *event)
{
    int item;
    switch (event->key) {
    case KEY_DOWN:   select_in_menu(menu_next(&window_menu, overlay.menu_selected, 1)); break;
    case KEY_UP:     select_in_menu(menu_next(&window_menu, overlay.menu_selected, -1)); break;
    case KEY_ENTER:  choose_in_menu(overlay.menu_selected); break;
    case KEY_ESCAPE: close_menu(); break;
    default:
        item = menu_find_key(&window_menu, event->character);
        if (item >= 0)
            choose_in_menu(item);
    }
}

static void handle_key(const struct input_event *event)
{
    bool alt = event->modifiers & MODIFIER_ALT;
    if (overlay.next_window && !alt) {
        switch_to_chosen();
    } else if (alt && event->is_down && event->key == KEY_TAB && stack_size > 0) {
        choose_next_window();
    } else if (alt && event->is_down && event->key == KEY_F4 && active) {
        window_ask_to_close(active);
    } else if (alt && event->is_down && event->character == ' ' && active) {
        open_menu(active);
    } else if (overlay.menu_window) {
        if (event->is_down)
            handle_menu_key(event);
    } else if (active) {
        send_message(active, &(struct message){
            .type = MESSAGE_KEY, .value = event->is_down, .key = event->key,
            .modifiers = event->modifiers, .character = event->character,
        });
    }
}

void input_handle(const struct input_event *event)
{
    if (event->type == INPUT_MOUSE)
        handle_mouse(event);
    else
        handle_key(event);
}
