#include "frame.h"

#include <stddef.h>

// A black line, two pixels to hold on to, and another black line. Windows with a fixed size
// have only one line.
static int border_width(unsigned flags)
{
    return flags & FRAME_RESIZABLE ? 4 : 1;
}

struct rect frame_contents(struct rect outside, unsigned flags)
{
    struct rect r = rect_shrink(outside, border_width(flags));
    int title = FRAME_TITLE_HEIGHT + 1; // with the line below it
    return rect_make(r.x, r.y + title, r.width, r.height - title);
}

struct rect frame_around(struct rect contents, unsigned flags)
{
    int title = FRAME_TITLE_HEIGHT + 1;
    struct rect r = rect_make(contents.x, contents.y - title, contents.width,
                              contents.height + title);
    return rect_shrink(r, -border_width(flags));
}

static struct rect title_bar(struct rect outside, unsigned flags)
{
    struct rect r = rect_shrink(outside, border_width(flags));
    return rect_make(r.x, r.y, r.width, FRAME_TITLE_HEIGHT);
}

// Where a part of the title bar is. The result is empty if this window doesn't have it.
static struct rect find_button(struct rect outside, unsigned flags, enum frame_part part)
{
    const int size = FRAME_TITLE_HEIGHT;
    struct rect bar = title_bar(outside, flags);
    int right = bar.x + bar.width;
    if (part == PART_MENU)
        return rect_make(bar.x, bar.y, size, size);
    if (part == PART_MAXIMIZE && (flags & FRAME_MAXIMIZE))
        return rect_make(right - size, bar.y, size, size);
    if (part == PART_MINIMIZE && (flags & FRAME_MINIMIZE))
        return rect_make(right - size - (flags & FRAME_MAXIMIZE ? size + 1 : 0), bar.y, size, size);
    return rect_make(0, 0, 0, 0);
}

// A triangle of this many rows that points up or down.
static void draw_triangle(struct bitmap *to, int center_x, int y, int rows, bool points_up)
{
    for (int i = 0; i < rows; i++) {
        int half = points_up ? i : rows - 1 - i;
        draw_fill(to, rect_make(center_x - half, y + i, 2 * half + 1, 1), BLACK);
    }
}

static void draw_button(struct bitmap *to, struct rect r, unsigned flags, enum frame_part part,
                        bool is_pressed)
{
    if (rect_is_empty(r))
        return;
    draw_fill(to, r, SILVER);
    if (part == PART_MENU) {
        draw_fill(to, rect_make(r.x + r.width, r.y, 1, r.height), BLACK);
        struct rect bar = rect_make(r.x + 3, r.y + 7, 12, 4);
        draw_fill(to, rect_make(bar.x + 1, bar.y + 1, bar.width, bar.height), GRAY);
        draw_fill(to, bar, WHITE);
        draw_outline(to, bar, BLACK);
        if (is_pressed)
            draw_inverted(to, r);
        return;
    }

    draw_fill(to, rect_make(r.x - 1, r.y, 1, r.height), BLACK);
    if (is_pressed)
        draw_sunken(to, r, 1);
    else
        draw_raised(to, r, 2);
    int x = r.x + r.width / 2 - 1 + is_pressed, y = r.y + 7 + is_pressed;
    if (part == PART_MAXIMIZE && (flags & FRAME_MAXIMIZED)) {
        draw_triangle(to, x, y - 3, 4, true);
        draw_triangle(to, x, y + 2, 4, false);
    } else {
        draw_triangle(to, x, y, 4, part == PART_MAXIMIZE);
    }
}

static void draw_border(struct bitmap *to, struct rect outside, unsigned flags)
{
    draw_outline(to, outside, BLACK);
    int width = border_width(flags);
    if (width == 1)
        return;
    struct rect r = outside;
    draw_outline(to, rect_shrink(r, 1), SILVER);
    draw_outline(to, rect_shrink(r, 2), SILVER);
    draw_outline(to, rect_shrink(r, 3), BLACK);

    // Near the corners, both directions can be changed at once. These lines show where.
    int corner = width + FRAME_TITLE_HEIGHT;
    int right = r.x + r.width - 1 - corner, bottom = r.y + r.height - 1 - corner;
    for (int i = 0; i < 2; i++) {
        int x = i ? right : r.x + corner, y = i ? bottom : r.y + corner;
        draw_fill(to, rect_make(x, r.y, 1, width), BLACK);
        draw_fill(to, rect_make(x, r.y + r.height - width, 1, width), BLACK);
        draw_fill(to, rect_make(r.x, y, width, 1), BLACK);
        draw_fill(to, rect_make(r.x + r.width - width, y, width, 1), BLACK);
    }
}

void frame_draw(struct bitmap *to, struct rect outside, unsigned flags, const char *title,
                enum frame_part pressed)
{
    bool active = flags & FRAME_ACTIVE;
    draw_border(to, outside, flags);

    struct rect bar = title_bar(outside, flags);
    draw_fill(to, bar, active ? NAVY : WHITE);
    draw_fill(to, rect_make(bar.x, bar.y + bar.height, bar.width, 1), BLACK);
    static const enum frame_part buttons[] = { PART_MENU, PART_MINIMIZE, PART_MAXIMIZE };
    int left = bar.x, right = bar.x + bar.width;
    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        struct rect r = find_button(outside, flags, buttons[i]);
        draw_button(to, r, flags, buttons[i], pressed == buttons[i]);
        if (buttons[i] == PART_MENU)
            left = r.x + r.width + 1;
        else if (!rect_is_empty(r) && r.x - 1 < right)
            right = r.x - 1;
    }
    struct rect text = rect_make(left + 4, bar.y, right - left - 8, bar.height);
    draw_text_centered(to, text, &font_bold, active ? WHITE : BLACK, title);
}

enum frame_part frame_find(struct rect outside, unsigned flags, int x, int y, int *edges)
{
    if (!rect_contains(outside, x, y))
        return PART_NONE;
    if (rect_contains(frame_contents(outside, flags), x, y))
        return PART_CONTENTS;
    static const enum frame_part buttons[] = { PART_MENU, PART_MINIMIZE, PART_MAXIMIZE };
    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (rect_contains(find_button(outside, flags, buttons[i]), x, y))
            return buttons[i];
    }
    if (rect_contains(title_bar(outside, flags), x, y) || !(flags & FRAME_RESIZABLE)
        || (flags & FRAME_MAXIMIZED))
        return PART_TITLE;

    int corner = border_width(flags) + FRAME_TITLE_HEIGHT;
    int from_right = outside.x + outside.width - 1 - x;
    int from_bottom = outside.y + outside.height - 1 - y;
    *edges = (x - outside.x < corner ? EDGE_LEFT : from_right < corner ? EDGE_RIGHT : 0)
           | (y - outside.y < corner ? EDGE_TOP : from_bottom < corner ? EDGE_BOTTOM : 0);
    // On a long side, away from the corners, only that side moves.
    int width = border_width(flags);
    if (x - outside.x >= width && from_right >= width && (*edges & (EDGE_LEFT | EDGE_RIGHT))
        && !(*edges & (EDGE_TOP | EDGE_BOTTOM)))
        *edges = 0;
    return *edges ? PART_BORDER : PART_TITLE;
}
