#include "draw.h"

#include <string.h>

static int min(int a, int b)
{
    return a < b ? a : b;
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

struct rect rect_intersect(struct rect a, struct rect b)
{
    int x = max(a.x, b.x), y = max(a.y, b.y);
    int right = min(a.x + a.width, b.x + b.width);
    int bottom = min(a.y + a.height, b.y + b.height);
    return rect_make(x, y, max(right - x, 0), max(bottom - y, 0));
}

struct rect rect_unite(struct rect a, struct rect b)
{
    if (rect_is_empty(a))
        return b;
    if (rect_is_empty(b))
        return a;
    int x = min(a.x, b.x), y = min(a.y, b.y);
    int right = max(a.x + a.width, b.x + b.width);
    int bottom = max(a.y + a.height, b.y + b.height);
    return rect_make(x, y, right - x, bottom - y);
}

struct bitmap bitmap_make(uint32_t *pixels, int width, int height, int stride)
{
    return (struct bitmap){ pixels, width, height, stride, { 0, 0, width, height } };
}

// The part of a rectangle that may be drawn.
static struct rect visible(const struct bitmap *to, struct rect r)
{
    r = rect_intersect(r, to->clip);
    return rect_intersect(r, rect_make(0, 0, to->width, to->height));
}

void draw_fill(struct bitmap *to, struct rect r, uint32_t color)
{
    r = visible(to, r);
    for (int y = r.y; y < r.y + r.height; y++) {
        uint32_t *row = to->pixels + y * to->stride + r.x;
        for (int i = 0; i < r.width; i++)
            row[i] = color;
    }
}

void draw_inverted(struct bitmap *to, struct rect r)
{
    r = visible(to, r);
    for (int y = r.y; y < r.y + r.height; y++) {
        uint32_t *row = to->pixels + y * to->stride + r.x;
        for (int i = 0; i < r.width; i++)
            row[i] ^= 0xFFFFFF;
    }
}

// Calls a function for each of the four sides of a rectangle, without overlapping.
static void for_each_side(struct bitmap *to, struct rect r, int width, uint32_t color,
                          void (*function)(struct bitmap *to, struct rect side, uint32_t color))
{
    int inner = r.height - 2 * width;
    function(to, rect_make(r.x, r.y, r.width, width), color);
    function(to, rect_make(r.x, r.y + r.height - width, r.width, width), color);
    function(to, rect_make(r.x, r.y + width, width, inner), color);
    function(to, rect_make(r.x + r.width - width, r.y + width, width, inner), color);
}

void draw_outline(struct bitmap *to, struct rect r, uint32_t color)
{
    for_each_side(to, r, 1, color, draw_fill);
}

static void invert_side(struct bitmap *to, struct rect side, uint32_t unused)
{
    (void)unused;
    draw_inverted(to, side);
}

void draw_inverted_outline(struct bitmap *to, struct rect r, int width)
{
    for_each_side(to, r, width, 0, invert_side);
}

void draw_bitmap(struct bitmap *to, int x, int y, const struct bitmap *from, struct rect part)
{
    // Leave out what isn't there, then what isn't visible.
    struct rect source = rect_intersect(part, rect_make(0, 0, from->width, from->height));
    x += source.x - part.x;
    y += source.y - part.y;
    struct rect r = visible(to, rect_make(x, y, source.width, source.height));

    for (int row = 0; row < r.height; row++) {
        memcpy(to->pixels + (r.y + row) * to->stride + r.x,
               from->pixels + (source.y + r.y - y + row) * from->stride + source.x + r.x - x,
               r.width * sizeof(uint32_t));
    }
}

static void draw_edges(struct bitmap *to, struct rect r, int width, uint32_t top_left,
                       uint32_t bottom_right)
{
    for (int i = 0; i < width; i++) {
        draw_fill(to, rect_make(r.x, r.y, r.width - 1, 1), top_left);
        draw_fill(to, rect_make(r.x, r.y, 1, r.height - 1), top_left);
        draw_fill(to, rect_make(r.x, r.y + r.height - 1, r.width, 1), bottom_right);
        draw_fill(to, rect_make(r.x + r.width - 1, r.y, 1, r.height), bottom_right);
        r = rect_shrink(r, 1);
    }
}

void draw_raised(struct bitmap *to, struct rect r, int width)
{
    draw_edges(to, r, width, WHITE, GRAY);
}

void draw_sunken(struct bitmap *to, struct rect r, int width)
{
    draw_edges(to, r, width, GRAY, WHITE);
}

// Text

static struct glyph find_glyph(const struct font *font, char c)
{
    unsigned index = (unsigned char)c - FONT_FIRST_CHARACTER;
    if (index >= FONT_CHARACTERS)
        return (struct glyph){
            8, { 0, 0, 0x7C00, 0x4400, 0x4400, 0x4400, 0x4400, 0x4400, 0x4400, 0x7C00 },
        };
    if (font->glyphs)
        return font->glyphs[index];
    struct glyph glyph = { .width = 8 };
    for (int row = 0; row < 16; row++)
        glyph.rows[row] = font->narrow_glyphs[index][row] << 8;
    return glyph;
}

int text_width_n(const struct font *font, const char *text, int length)
{
    int width = 0;
    for (int i = 0; i < length; i++)
        width += find_glyph(font, text[i]).width;
    return width;
}

int text_width(const struct font *font, const char *text)
{
    return text_width_n(font, text, strlen(text));
}

void draw_text_n(struct bitmap *to, int x, int y, const struct font *font, uint32_t color,
                 const char *text, int length)
{
    for (int i = 0; i < length; i++) {
        struct glyph glyph = find_glyph(font, text[i]);
        struct rect r = visible(to, rect_make(x, y, 16, font->height));
        for (int row = r.y; row < r.y + r.height; row++) {
            uint32_t bits = glyph.rows[row - y] << (r.x - x);
            uint32_t *pixel = to->pixels + row * to->stride + r.x;
            for (int left = r.width; left > 0 && (bits & 0xFFFF); left--, pixel++, bits <<= 1) {
                if (bits & 0x8000)
                    *pixel = color;
            }
        }
        x += glyph.width;
    }
}

void draw_text(struct bitmap *to, int x, int y, const struct font *font, uint32_t color,
               const char *text)
{
    draw_text_n(to, x, y, font, color, text, strlen(text));
}

static void draw_text_in(struct bitmap *to, struct rect r, const struct font *font,
                         uint32_t color, const char *text, bool centered)
{
    static const char dots[] = "...";
    int length = strlen(text), y = r.y + (r.height - font->height) / 2;
    int width = text_width(font, text);
    int dots_width = 0;
    if (width > r.width) {
        dots_width = text_width(font, dots);
        while (length > 0 && (width = text_width_n(font, text, length)) + dots_width > r.width)
            length--;
    }
    int x = r.x + (centered && !dots_width ? (r.width - width) / 2 : 0);
    draw_text_n(to, x, y, font, color, text, length);
    if (dots_width)
        draw_text(to, x + width, y, font, color, dots);
}

void draw_text_centered(struct bitmap *to, struct rect r, const struct font *font,
                        uint32_t color, const char *text)
{
    draw_text_in(to, r, font, color, text, true);
}

void draw_text_left(struct bitmap *to, struct rect r, const struct font *font, uint32_t color,
                    const char *text)
{
    draw_text_in(to, r, font, color, text, false);
}

// Icons

// Which color each character stands for. A space is transparent.
static uint32_t icon_color(char c)
{
    static const char names[] = "kmgonptGSrlybPcw";
    static const uint32_t colors[] = {
        BLACK, MAROON, GREEN, OLIVE, NAVY, PURPLE, TEAL, GRAY,
        SILVER, RED, LIME, YELLOW, BLUE, PINK, CYAN, WHITE,
    };
    const char *found = strchr(names, c);
    return found ? colors[found - names] : BLACK;
}

void draw_icon(struct bitmap *to, int x, int y, const struct icon *icon)
{
    struct rect r = visible(to, rect_make(x, y, ICON_SIZE, ICON_SIZE));
    for (int row = r.y; row < r.y + r.height; row++) {
        const char *line = icon->rows[row - y];
        for (int column = r.x; column < r.x + r.width; column++) {
            char c = line[column - x];
            if (c != ' ')
                to->pixels[row * to->stride + column] = icon_color(c);
        }
    }
}
