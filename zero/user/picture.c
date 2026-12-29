// picture: draws on the whole screen, until a key or a mouse button is pressed.

#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "gui/draw.h"
#include "input_event.h"
#include "screen_info.h"

static void draw_example(struct bitmap *screen)
{
    // The colors, from the top left.
    static const uint32_t colors[] = {
        BLACK, MAROON, GREEN, OLIVE, NAVY, PURPLE, TEAL, GRAY,
        SILVER, RED, LIME, YELLOW, BLUE, PINK, CYAN, WHITE,
    };
    draw_fill(screen, rect_make(0, 0, screen->width, screen->height), TEAL);
    for (int i = 0; i < 16; i++)
        draw_fill(screen, rect_make(20 + i * 24, 20, 20, 20), colors[i]);

    // Edges, light from above.
    struct rect board = rect_make(20, 60, 400, 230);
    draw_fill(screen, board, SILVER);
    draw_raised(screen, board, 2);
    draw_outline(screen, rect_shrink(board, -1), BLACK);
    draw_sunken(screen, rect_make(35, 75, 370, 50), 1);

    static const char *const icons[] = {
        "programs", "files", "folder", "document", "notepad", "terminal", "drive",
    };
    for (int i = 0; i < 7; i++)
        draw_icon(screen, 45 + i * 50, 84, icon_find(icons[i]));

    static const char text[] = "The quick brown fox jumps over the lazy dog.";
    draw_text(screen, 35, 140, &font_bold, BLACK, text);
    draw_text(screen, 35, 160, &font_plain, NAVY, text);
    draw_text(screen, 35, 180, &font_fixed, MAROON, text);

    struct rect button = rect_make(35, 210, 120, 28);
    draw_raised(screen, button, 2);
    draw_outline(screen, rect_shrink(button, -1), BLACK);
    draw_text_centered(screen, button, &font_bold, BLACK, "A button");
    struct rect narrow = rect_make(175, 210, 120, 28);
    draw_sunken(screen, narrow, 2);
    draw_text_left(screen, rect_shrink(narrow, 6), &font_bold, BLACK, "This doesn't quite fit");

    // Only what is inside the clip rectangle changes.
    screen->clip = rect_make(315, 205, 90, 40);
    for (int i = 0; i < 12; i++)
        draw_fill(screen, rect_make(300 + i * 10, 195 + i * 5, 60, 4), colors[i + 1]);
    screen->clip = rect_make(0, 0, screen->width, screen->height);
    draw_inverted(screen, rect_make(35, 255, 200, 20));
    draw_text(screen, 40, 258, &font_bold, YELLOW, "Press any key");
}

int main(void)
{
    int screen_fd = open("/dev/screen", O_RDWR);
    struct screen_info info;
    if (screen_fd < 0 || ioctl(screen_fd, SCREEN_GET_INFO, &info) < 0) {
        perror("/dev/screen");
        return 1;
    }
    uint32_t *pixels = mmap(NULL, info.size, PROT_READ | PROT_WRITE, MAP_SHARED, screen_fd, 0);
    int input = open("/dev/input", O_RDONLY);
    if (pixels == MAP_FAILED || input < 0) {
        perror("picture");
        return 1;
    }

    struct bitmap screen = bitmap_make(pixels, info.width, info.height, info.stride);
    draw_example(&screen);
    printf("Press any key.\n");

    struct input_event event;
    while (read(input, &event, sizeof event) == sizeof event) {
        if ((event.type == INPUT_KEY && event.is_down) || event.buttons)
            break;
    }
    return 0;
}
