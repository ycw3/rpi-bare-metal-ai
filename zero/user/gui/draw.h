// Drawing into memory: rectangles, text and pictures. Whether that memory is the screen or
// a window's buffer makes no difference.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Colors are 0x00RRGGBB. These are the sixteen that the first graphics cards for PCs had.
enum {
    BLACK = 0x000000, MAROON = 0x800000, GREEN = 0x008000, OLIVE = 0x808000,
    NAVY = 0x000080, PURPLE = 0x800080, TEAL = 0x008080, GRAY = 0x808080,
    SILVER = 0xC0C0C0, RED = 0xFF0000, LIME = 0x00FF00, YELLOW = 0xFFFF00,
    BLUE = 0x0000FF, PINK = 0xFF00FF, CYAN = 0x00FFFF, WHITE = 0xFFFFFF,
};

struct rect {
    int x, y, width, height;
};

static inline struct rect rect_make(int x, int y, int width, int height)
{
    return (struct rect){ x, y, width, height };
}

// The same rectangle, but smaller by this much on every side.
static inline struct rect rect_shrink(struct rect r, int by)
{
    return (struct rect){ r.x + by, r.y + by, r.width - 2 * by, r.height - 2 * by };
}

static inline bool rect_is_empty(struct rect r)
{
    return r.width <= 0 || r.height <= 0;
}

static inline bool rect_contains(struct rect r, int x, int y)
{
    return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

struct rect rect_intersect(struct rect a, struct rect b); // the part that is in both
struct rect rect_unite(struct rect a, struct rect b);     // the smallest one around both

// Something to draw on.
struct bitmap {
    uint32_t *pixels;
    int width, height;
    int stride;       // pixels from the start of one row to the next
    struct rect clip; // nothing outside of this changes
};

struct bitmap bitmap_make(uint32_t *pixels, int width, int height, int stride);

void draw_fill(struct bitmap *to, struct rect r, uint32_t color);
void draw_outline(struct bitmap *to, struct rect r, uint32_t color); // one pixel wide
// Turns black into white and the other way round. Doing it again undoes it.
void draw_inverted(struct bitmap *to, struct rect r);
void draw_inverted_outline(struct bitmap *to, struct rect r, int width);

// Copies a part of another bitmap to this place.
void draw_bitmap(struct bitmap *to, int x, int y, const struct bitmap *from, struct rect part);

// Makes a rectangle look as if it was above or below the surface, with light from the top
// left. It draws only the edges.
void draw_raised(struct bitmap *to, struct rect r, int width);
void draw_sunken(struct bitmap *to, struct rect r, int width);

// Text. Fonts have the characters from space to ~. Anything else shows as a box.
#define FONT_FIRST_CHARACTER ' '
#define FONT_CHARACTERS      95

struct glyph {
    uint8_t width;     // up to 16
    uint16_t rows[16]; // the leftmost pixel is the highest bit
};

struct font {
    int height;
    int ascent; // from the top to the line that letters stand on
    const struct glyph *glyphs;
    const uint8_t (*narrow_glyphs)[16]; // or this: only the rows, and all are 8 pixels wide
};

extern const struct font font_bold;  // for titles and menus
extern const struct font font_plain; // smaller, for longer text
extern const struct font font_fixed; // every character has the same width

int text_width(const struct font *font, const char *text);
int text_width_n(const struct font *font, const char *text, int length);
void draw_text(struct bitmap *to, int x, int y, const struct font *font, uint32_t color,
               const char *text);
void draw_text_n(struct bitmap *to, int x, int y, const struct font *font, uint32_t color,
                 const char *text, int length);

// Text in the middle of a rectangle. If it's too long, the end is replaced with "...".
void draw_text_centered(struct bitmap *to, struct rect r, const struct font *font,
                        uint32_t color, const char *text);
// The same, but on the left.
void draw_text_left(struct bitmap *to, struct rect r, const struct font *font, uint32_t color,
                    const char *text);

// Icons: small pictures that are written down as text, with one character for each pixel.
// See icons.c.
#define ICON_SIZE 32

struct icon {
    const char *name;
    const char *rows[ICON_SIZE];
};

const struct icon *icon_find(const char *name); // or a plain one if there is none
void draw_icon(struct bitmap *to, int x, int y, const struct icon *icon);
