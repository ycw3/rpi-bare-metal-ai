#include "menu_bar.h"

#include <ctype.h>
#include <string.h>

#include "widget.h"

// The menu that is open is a window without a frame. There can be only one at a time, and
// while it is open, it gets all mouse events, wherever the mouse is.
static struct window *popup, *owner;
static int selected;

void window_set_menus(struct window *window, const struct menu *menus, int count)
{
    window->menus = menus;
    window->menu_count = count;
}

struct rect window_inside(const struct window *window)
{
    int top = window->menu_count ? MENU_BAR_HEIGHT : 0;
    return rect_make(0, top, window->canvas.width, window->canvas.height - top);
}

static struct rect title_place(const struct window *window, int number)
{
    int x = 4;
    for (int i = 0; i < number; i++)
        x += label_width(window->menus[i].title) + 16;
    return rect_make(x, 0, label_width(window->menus[number].title) + 16, MENU_BAR_HEIGHT - 1);
}

void menu_bar_draw(struct window *window)
{
    if (!window->menu_count)
        return;
    struct bitmap *to = &window->canvas;
    draw_fill(to, rect_make(0, 0, to->width, MENU_BAR_HEIGHT - 1), WHITE);
    draw_fill(to, rect_make(0, MENU_BAR_HEIGHT - 1, to->width, 1), BLACK);
    for (int i = 0; i < window->menu_count; i++) {
        struct rect r = title_place(window, i);
        bool is_open = i == window->open_menu;
        if (is_open)
            draw_fill(to, r, NAVY);
        draw_label(to, r.x + 8, r.y + 3, is_open ? WHITE : BLACK, window->menus[i].title);
    }
}

static void redraw_bar(struct window *window)
{
    window_redraw_part(window, rect_make(0, 0, window->canvas.width, MENU_BAR_HEIGHT));
}

void menu_bar_close(struct window *window)
{
    if (owner != window || !popup)
        return;
    window_close(popup);
    popup = owner = NULL;
    window->open_menu = -1;
    redraw_bar(window);
}

static const struct menu *open_menu(void)
{
    return &owner->menus[owner->open_menu];
}

static void draw_popup(struct window *window)
{
    if (window == popup)
        menu_draw(&window->canvas, rect_make(0, 0, window->canvas.width, window->canvas.height),
                  open_menu(), selected);
}

static void select_item(int item)
{
    if (item == selected)
        return;
    selected = item;
    window_redraw(popup);
}

static void choose(int item)
{
    if (item < 0)
        return;
    struct window *window = owner;
    int command = open_menu()->items[item].command;
    menu_bar_close(window);
    if (window->command)
        window->command(window, command);
}

static void open(struct window *window, int number);

static int title_at(const struct window *window, int x, int y)
{
    for (int i = 0; i < window->menu_count; i++) {
        if (rect_contains(title_place(window, i), x, y))
            return i;
    }
    return -1;
}

static void popup_mouse(struct window *window, const struct mouse_event *event)
{
    if (window != popup)
        return; // it has just been closed
    struct rect inside = rect_make(0, 0, window->canvas.width, window->canvas.height);
    int item = menu_find(open_menu(), inside, event->x, event->y);
    int title = title_at(owner, event->x + window->x, event->y + window->y);

    if (title >= 0 && title != owner->open_menu && event->buttons) {
        open(owner, title); // moving along the bar with the button down opens the others
    } else if (event->action == MOUSE_MOVE) {
        select_item(item);
    } else if (event->action == MOUSE_UP) {
        choose(item);
    } else if (event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE) {
        if (rect_contains(inside, event->x, event->y))
            select_item(item);
        else
            menu_bar_close(owner);
    }
}

static void open(struct window *window, int number)
{
    menu_bar_close(window);
    if (window->prepare_menus)
        window->prepare_menus(window);
    int width, height;
    menu_get_size(&window->menus[number], &width, &height);
    struct rect title = title_place(window, number);
    struct window *new = window_open("", title.x, MENU_BAR_HEIGHT - 1, width, height, WINDOW_POPUP);
    if (!new)
        return;
    new->x = title.x;
    new->y = MENU_BAR_HEIGHT - 1;
    new->draw = draw_popup;
    new->mouse = popup_mouse;
    popup = new;
    owner = window;
    window->open_menu = number;
    selected = -1;
    redraw_bar(window);
}

bool menu_bar_mouse(struct window *window, const struct mouse_event *event)
{
    if (!window->menu_count || window->captured || event->y >= MENU_BAR_HEIGHT || event->y < 0)
        return false;
    int title = title_at(window, event->x, event->y);
    if (title >= 0 && event->action == MOUSE_DOWN)
        open(window, title);
    return true;
}

// Shortcuts are written as "Ctrl+S", "F5" or "Del", which is what the menu shows.
static bool is_shortcut(const char *shortcut, const struct key_event *event)
{
    int modifiers = 0;
    if (strncmp(shortcut, "Ctrl+", 5) == 0) {
        modifiers = MODIFIER_CTRL;
        shortcut += 5;
    }
    if (strcmp(shortcut, "Del") == 0)
        return !event->modifiers && event->key == KEY_DELETE;
    if (shortcut[0] == 'F' && isdigit((unsigned char)shortcut[1]))
        return !event->modifiers && event->key == KEY_F1 + shortcut[1] - '1';
    // With Ctrl, the characters of the letters are the numbers from 1.
    return modifiers && (event->modifiers & MODIFIER_CTRL) && !shortcut[1]
        && event->character == shortcut[0] - '@';
}

static bool use_shortcut(struct window *window, const struct key_event *event)
{
    if (window->prepare_menus)
        window->prepare_menus(window);
    for (int i = 0; i < window->menu_count; i++) {
        const struct menu *menu = &window->menus[i];
        for (int j = 0; j < menu->count; j++) {
            const struct menu_item *item = &menu->items[j];
            if (item->text && item->shortcut && !item->is_disabled
                && is_shortcut(item->shortcut, event) && window->command) {
                window->command(window, item->command);
                return true;
            }
        }
    }
    return false;
}

static void handle_key_in_menu(struct window *window, const struct key_event *event)
{
    int count = window->menu_count, number = window->open_menu;
    switch (event->key) {
    case KEY_DOWN:   select_item(menu_next(open_menu(), selected, 1)); break;
    case KEY_UP:     select_item(menu_next(open_menu(), selected, -1)); break;
    case KEY_LEFT:   open(window, (number + count - 1) % count); break;
    case KEY_RIGHT:  open(window, (number + 1) % count); break;
    case KEY_ENTER:  choose(selected); break;
    case KEY_ESCAPE: menu_bar_close(window); break;
    default:
        choose(menu_find_key(open_menu(), tolower((unsigned char)event->character)));
    }
}

bool menu_bar_key(struct window *window, const struct key_event *event)
{
    if (!window->menu_count)
        return false;
    if (popup && owner == window) {
        if (event->is_down)
            handle_key_in_menu(window, event);
        return true;
    }
    if (!event->is_down)
        return false;
    if (event->key == KEY_F10) {
        open(window, 0);
        return true;
    }
    if (event->modifiers & MODIFIER_ALT) {
        for (int i = 0; i < window->menu_count; i++) {
            if (label_key(window->menus[i].title) == tolower((unsigned char)event->character)) {
                open(window, i);
                return true;
            }
        }
        return false;
    }
    return use_shortcut(window, event);
}
