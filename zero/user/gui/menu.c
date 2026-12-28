#include "menu.h"

#include <ctype.h>
#include <string.h>

#define ITEM_HEIGHT 18
#define LINE_HEIGHT 7
#define LEFT_SPACE  18 // for the check mark
#define RIGHT_SPACE 14

int label_width(const char *label)
{
    const char *mark = strchr(label, '&');
    return text_width(&font_bold, label) - (mark ? text_width(&font_bold, "&") : 0);
}

char label_key(const char *label)
{
    const char *mark = strchr(label, '&');
    return mark ? tolower((unsigned char)mark[1]) : 0;
}

void draw_label(struct bitmap *to, int x, int y, uint32_t color, const char *label)
{
    const char *mark = strchr(label, '&');
    if (!mark) {
        draw_text(to, x, y, &font_bold, color, label);
        return;
    }
    int before = mark - label;
    draw_text_n(to, x, y, &font_bold, color, label, before);
    x += text_width_n(&font_bold, label, before);
    draw_text(to, x, y, &font_bold, color, mark + 1);
    draw_fill(to, rect_make(x, y + font_bold.ascent + 1, text_width_n(&font_bold, mark + 1, 1) - 1, 1),
              color);
}

static int item_height(const struct menu_item *item)
{
    return item->text ? ITEM_HEIGHT : LINE_HEIGHT;
}

void menu_get_size(const struct menu *menu, int *width, int *height)
{
    int text = 0, shortcut = 0;
    *height = 2;
    for (int i = 0; i < menu->count; i++) {
        const struct menu_item *item = &menu->items[i];
        *height += item_height(item);
        if (item->text && label_width(item->text) > text)
            text = label_width(item->text);
        if (item->text && item->shortcut) {
            int needed = 20 + text_width(&font_bold, item->shortcut);
            shortcut = needed > shortcut ? needed : shortcut;
        }
    }
    *width = LEFT_SPACE + text + shortcut + RIGHT_SPACE;
}

void menu_draw(struct bitmap *to, struct rect r, const struct menu *menu, int selected)
{
    draw_fill(to, r, WHITE);
    draw_outline(to, r, BLACK);
    int y = r.y + 1;
    for (int i = 0; i < menu->count; i++) {
        const struct menu_item *item = &menu->items[i];
        int height = item_height(item);
        if (!item->text) {
            draw_fill(to, rect_make(r.x, y + height / 2, r.width, 1), BLACK);
        } else {
            if (i == selected)
                draw_fill(to, rect_make(r.x + 1, y, r.width - 2, height), NAVY);
            uint32_t color = item->is_disabled ? GRAY : i == selected ? WHITE : BLACK;
            draw_label(to, r.x + LEFT_SPACE, y + 2, color, item->text);
            if (item->shortcut)
                draw_text(to, r.x + r.width - RIGHT_SPACE - text_width(&font_bold, item->shortcut),
                          y + 2, &font_bold, color, item->shortcut);
            for (int j = 0; item->is_checked && j < 8; j++) // a check mark
                draw_fill(to, rect_make(r.x + 5 + j, y + (j < 3 ? 7 + j : 12 - j), 1, 3), color);
        }
        y += height;
    }
}

int menu_find(const struct menu *menu, struct rect r, int x, int y)
{
    if (!rect_contains(r, x, y))
        return -1;
    int top = r.y + 1;
    for (int i = 0; i < menu->count; i++) {
        const struct menu_item *item = &menu->items[i];
        int height = item_height(item);
        if (y >= top && y < top + height)
            return item->text && !item->is_disabled ? i : -1;
        top += height;
    }
    return -1;
}

int menu_next(const struct menu *menu, int selected, int direction)
{
    if (selected < 0)
        selected = direction > 0 ? -1 : menu->count;
    for (int tries = 0; tries < menu->count; tries++) {
        selected = (selected + direction + menu->count) % menu->count;
        if (menu->items[selected].text && !menu->items[selected].is_disabled)
            return selected;
    }
    return -1;
}

int menu_find_key(const struct menu *menu, char key)
{
    for (int i = 0; i < menu->count; i++) {
        const struct menu_item *item = &menu->items[i];
        if (item->text && !item->is_disabled && key && label_key(item->text) == key)
            return i;
    }
    return -1;
}
