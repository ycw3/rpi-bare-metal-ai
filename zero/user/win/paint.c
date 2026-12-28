#include "win.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "screen_info.h"

#define DESKTOP_COLOR SILVER

static struct screen_info screen;
static uint32_t *screen_pixels;
static int scale; // screen pixels for each of ours, in both directions

struct rect desktop;

// Everything is put together here first, and then copied to the screen in one go. Otherwise,
// the user would see windows being painted over each other.
static struct bitmap picture;

bool screen_open(void)
{
    int fd = open("/dev/screen", O_RDWR | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, SCREEN_GET_INFO, &screen) < 0) {
        perror("/dev/screen");
        return false;
    }
    screen_pixels = mmap(NULL, screen.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

    // On a large screen, everything would be tiny. The kernel does the same with its text.
    scale = screen.height / 540 ? screen.height / 540 : 1;
    desktop = rect_make(0, 0, screen.width / scale, screen.height / scale);
    uint32_t *pixels = malloc(desktop.width * desktop.height * sizeof *pixels);
    if (screen_pixels == MAP_FAILED || !pixels) {
        perror("win");
        return false;
    }
    picture = bitmap_make(pixels, desktop.width, desktop.height, desktop.width);
    damage(desktop);
    return true;
}

// The parts that have to be painted again. If there are too many, some get merged.
#define MAX_DAMAGED 12
static struct rect damaged[MAX_DAMAGED];
static int damaged_count;

void damage(struct rect r)
{
    r = rect_intersect(r, desktop);
    if (rect_is_empty(r))
        return;
    for (int i = 0; i < damaged_count; i++) {
        if (!rect_is_empty(rect_intersect(damaged[i], r)) || damaged_count == MAX_DAMAGED) {
            r = rect_unite(damaged[i], r);
            damaged[i] = damaged[--damaged_count];
            i = -1; // it's larger now, so it may touch some of the others
        }
    }
    damaged[damaged_count++] = r;
}

static void paint_icon(const struct window *w)
{
    struct rect place = window_icon_place(w);
    draw_icon(&picture, place.x + (place.width - ICON_SIZE) / 2, place.y, w->icon);
    int width = text_width(&font_plain, w->title);
    width = width < place.width - 8 ? width : place.width - 8;
    struct rect label = rect_make(place.x + (place.width - width) / 2 - 2, place.y + ICON_SIZE + 4,
                                  width + 4, font_plain.height + 2);
    if (w == active)
        draw_fill(&picture, label, NAVY);
    draw_text_centered(&picture, rect_make(label.x + 2, label.y, width, label.height), &font_plain,
                       w == active ? WHITE : BLACK, w->title);
}

static void paint_window(const struct window *w)
{
    if (w->is_minimized) {
        paint_icon(w);
        return;
    }
    if (!(w->options & WINDOW_POPUP))
        frame_draw(&picture, w->outside, window_frame_flags(w), w->title,
                   overlay.pressed_window == w ? overlay.pressed : PART_NONE);

    // The program may not have drawn the contents in their new size yet.
    struct rect contents = window_contents(w);
    struct rect clip = picture.clip;
    picture.clip = rect_intersect(clip, contents);
    if (w->contents.width < contents.width || w->contents.height < contents.height)
        draw_fill(&picture, contents, WHITE);
    draw_bitmap(&picture, contents.x, contents.y, &w->contents,
                rect_make(0, 0, contents.width, contents.height));
    picture.clip = clip;
}

struct rect switcher_place(void)
{
    return rect_make(desktop.width / 2 - 170, desktop.height / 2 - 26, 340, 52);
}

static void paint_overlay(void)
{
    if (overlay.menu_window)
        menu_draw(&picture, overlay.menu_place, &window_menu, overlay.menu_selected);
    if (overlay.next_window) {
        struct rect r = switcher_place();
        draw_fill(&picture, r, WHITE);
        draw_outline(&picture, r, BLACK);
        draw_outline(&picture, rect_shrink(r, 2), NAVY);
        draw_icon(&picture, r.x + 12, r.y + 10, overlay.next_window->icon);
        draw_text_left(&picture, rect_make(r.x + 56, r.y, r.width - 68, r.height), &font_bold,
                       BLACK, overlay.next_window->title);
    }
    if (overlay.has_outline)
        draw_inverted_outline(&picture, overlay.outline, 3);

    const struct pointer *pointer = &pointers[overlay.cursor];
    for (int y = 0; y < 17; y++) {
        for (int x = 0; x < 17; x++) {
            char c = pointer->rows[y][x];
            if (c != ' ')
                draw_fill(&picture, rect_make(overlay.mouse_x - pointer->x + x,
                                              overlay.mouse_y - pointer->y + y, 1, 1),
                          c == 'k' ? BLACK : WHITE);
        }
    }
}

static void copy_to_screen(struct rect r)
{
    static uint32_t row[4096];
    for (int y = r.y; y < r.y + r.height; y++) {
        const uint32_t *from = picture.pixels + y * picture.stride + r.x;
        uint32_t *to = screen_pixels + y * scale * screen.stride + r.x * scale;
        if (scale > 1) {
            for (int x = 0; x < r.width * scale; x++)
                row[x] = from[x / scale];
            from = row;
        }
        for (int i = 0; i < scale; i++, to += screen.stride)
            memcpy(to, from, r.width * scale * sizeof *to);
    }
}

void paint(void)
{
    for (int i = 0; i < damaged_count; i++) {
        picture.clip = damaged[i];

        // Nothing behind a window that covers all of this can be seen.
        int first = stack_size - 1;
        while (first >= 0 && !window_covers(stack[first], damaged[i]))
            first--;
        if (first < 0)
            draw_fill(&picture, damaged[i], DESKTOP_COLOR);
        for (int j = 0; first < 0 && j < stack_size; j++) { // icons are behind all windows
            if (stack[j]->is_minimized)
                paint_window(stack[j]);
        }
        for (int j = first < 0 ? 0 : first; j < stack_size; j++) {
            if (!stack[j]->is_minimized)
                paint_window(stack[j]);
        }
        paint_overlay();
        copy_to_screen(damaged[i]);
    }
    damaged_count = 0;
}
