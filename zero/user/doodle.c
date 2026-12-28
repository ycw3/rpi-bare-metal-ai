// doodle: a window to draw in with the mouse. The right button erases.

#include <stdlib.h>

#include "gui/window.h"

#define PALETTE_HEIGHT 28

static const uint32_t colors[] = { BLACK, RED, YELLOW, LIME, CYAN, BLUE, PINK, GRAY };
#define COLOR_COUNT 8

// The window can be covered or change its size, so the drawing itself is kept here.
static struct bitmap paper;
static int selected;
static int last_x, last_y;

static struct rect color_place(int i)
{
    return rect_make(4 + i * 26, 4, 22, 20);
}

static void draw(struct window *window)
{
    struct bitmap *to = &window->canvas;
    draw_fill(to, rect_make(0, 0, to->width, PALETTE_HEIGHT), SILVER);
    draw_fill(to, rect_make(0, PALETTE_HEIGHT - 1, to->width, 1), BLACK);
    for (int i = 0; i < COLOR_COUNT; i++) {
        struct rect r = color_place(i);
        draw_fill(to, r, colors[i]);
        if (i == selected)
            draw_outline(to, rect_shrink(r, -2), BLACK);
        else
            draw_sunken(to, r, 1);
    }
    draw_fill(to, rect_make(0, PALETTE_HEIGHT, to->width, to->height), GRAY);
    draw_bitmap(to, 0, PALETTE_HEIGHT, &paper, paper.clip);
}

// Draws a line of spots from the last place to this one.
static void draw_line(int x, int y, uint32_t color, int size)
{
    int steps = abs(x - last_x) > abs(y - last_y) ? abs(x - last_x) : abs(y - last_y);
    for (int i = 0; i <= steps; i++) {
        int at_x = steps ? last_x + (x - last_x) * i / steps : x;
        int at_y = steps ? last_y + (y - last_y) * i / steps : y;
        draw_fill(&paper, rect_make(at_x - size / 2, at_y - size / 2, size, size), color);
    }
}

static void mouse(struct window *window, const struct mouse_event *event)
{
    int x = event->x, y = event->y - PALETTE_HEIGHT;
    if (event->action == MOUSE_DOWN && y < 0) {
        for (int i = 0; i < COLOR_COUNT; i++) {
            if (rect_contains(color_place(i), event->x, event->y))
                selected = i;
        }
        window_redraw_part(window, rect_make(0, 0, window->canvas.width, PALETTE_HEIGHT));
        return;
    }
    if (event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE) {
        last_x = x;
        last_y = y;
    }
    if (!event->buttons)
        return;
    int size = event->buttons & BUTTON_RIGHT ? 15 : 3;
    draw_line(x, y, event->buttons & BUTTON_RIGHT ? WHITE : colors[selected], size);

    int left = x < last_x ? x : last_x, top = y < last_y ? y : last_y;
    struct rect changed = rect_make(left, top + PALETTE_HEIGHT, abs(x - last_x) + 1,
                                    abs(y - last_y) + 1);
    window_redraw_part(window, rect_shrink(changed, -size));
    last_x = x;
    last_y = y;
}

int main(void)
{
    const int width = 480, height = 300;
    uint32_t *pixels = malloc(width * height * sizeof *pixels);
    if (!pixels)
        return 1;
    paper = bitmap_make(pixels, width, height, width);
    draw_fill(&paper, paper.clip, WHITE);

    struct window *window = window_open("Doodle", ANYWHERE, ANYWHERE, width,
                                        height + PALETTE_HEIGHT, WINDOW_NORMAL);
    if (!window)
        return 1;
    window->draw = draw;
    window->mouse = mouse;
    window_set_icon(window, "notepad");
    return gui_run();
}
