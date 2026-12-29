#include "escape.h"

#include <stddef.h>

#include "input_event.h"

enum {
    STATE_TEXT,
    STATE_ESCAPE,  // after the Escape
    STATE_NUMBERS, // after the [
    STATE_SKIP,    // the next character belongs to it, but means nothing to us
    STATE_TITLE,   // text that some terminals show in the title of their window
};

enum escape_result escape_parse(struct escape_parser *parser, char c)
{
    if (c == '\033') { // this always starts a new one, even in the middle of another
        *parser = (struct escape_parser){ .state = STATE_ESCAPE };
        return ESCAPE_MORE;
    }

    switch (parser->state) {
    case STATE_ESCAPE:
        parser->state = c == '[' ? STATE_NUMBERS : c == ']' ? STATE_TITLE
                      : c == '(' || c == ')' || c == '#' ? STATE_SKIP : STATE_TEXT;
        if (parser->state != STATE_TEXT)
            return ESCAPE_MORE;
        parser->is_short = true;
        parser->command = c;
        return ESCAPE_DONE;

    case STATE_NUMBERS:
        if (c >= '0' && c <= '9') {
            if (parser->count == 0)
                parser->count = 1;
            uint16_t *number = &parser->numbers[parser->count - 1];
            if (*number < 1000) // so it can't get too large
                *number = *number * 10 + (c - '0');
        } else if (c == ';') {
            if (parser->count == 0)
                parser->count = 1;
            if (parser->count < ESCAPE_NUMBERS)
                parser->numbers[parser->count++] = 0;
        } else if (c == '?') {
            parser->is_private = true;
        } else if (c >= '@' && c <= '~') {
            parser->state = STATE_TEXT;
            parser->command = c;
            return ESCAPE_DONE;
        } else if (c < ' ') { // something is wrong with it
            parser->state = STATE_TEXT;
            return ESCAPE_TEXT;
        }
        return ESCAPE_MORE;

    case STATE_SKIP:
        parser->state = STATE_TEXT;
        return ESCAPE_MORE;

    case STATE_TITLE:
        if (c == '\a')
            parser->state = STATE_TEXT;
        return ESCAPE_MORE;

    default:
        return ESCAPE_TEXT;
    }
}

int escape_number(const struct escape_parser *parser, int index, int default_value)
{
    return index < parser->count && parser->numbers[index] ? parser->numbers[index]
                                                           : default_value;
}

// Colors. The bits of a number say which of red, green and blue are in it, and 8 more makes it
// brighter.

#define BRIGHT 8

const struct text_style default_style = { .foreground = 7 };

const uint32_t escape_colors[16] = {
    0x000000, 0xC04040, 0x40B040, 0xC0A040, 0x5080E0, 0xB060C0, 0x40B0B0, 0xD0D0D0,
    0x808080, 0xFF6060, 0x60E060, 0xFFE060, 0x80B0FF, 0xE080FF, 0x60E0E0, 0xFFFFFF,
};

static uint8_t find_nearest(int red, int green, int blue)
{
    int largest = red > green ? red : green;
    largest = blue > largest ? blue : largest;
    int limit = largest / 2;
    if (largest < 60)
        return 0;
    return (red > limit ? 1 : 0) | (green > limit ? 2 : 0) | (blue > limit ? 4 : 0)
         | (largest > 200 ? BRIGHT : 0);
}

// Programs for terminals with more colors use "38;5;N", with N up to 255, or "38;2;R;G;B".
// Returns how many numbers belong to it.
static int find_other_color(const uint16_t *numbers, int count, uint8_t *color)
{
    if (count >= 3 && numbers[1] == 5) {
        int n = numbers[2] & 0xFF;
        if (n < 16)
            *color = n;
        else if (n < 232) // a cube with six steps for each of red, green and blue
            *color = find_nearest((n - 16) / 36 * 51, (n - 16) / 6 % 6 * 51, (n - 16) % 6 * 51);
        else // shades of gray
            *color = n < 236 ? 0 : n < 244 ? 8 : n < 252 ? 7 : 15;
        return 3;
    }
    if (count >= 5 && numbers[1] == 2) {
        *color = find_nearest(numbers[2], numbers[3], numbers[4]);
        return 5;
    }
    return count;
}

void escape_change_style(const struct escape_parser *parser, struct text_style *style)
{
    if (parser->count == 0)
        *style = default_style;
    for (int i = 0; i < parser->count; i++) {
        int n = parser->numbers[i];
        if (n == 0)
            *style = default_style;
        else if (n == 1 || n == 22)
            style->is_bold = n == 1;
        else if (n == 7 || n == 27)
            style->is_inverted = n == 7;
        else if (n >= 30 && n <= 37)
            style->foreground = n - 30;
        else if (n >= 40 && n <= 47)
            style->background = n - 40;
        else if (n >= 90 && n <= 97)
            style->foreground = n - 90 + BRIGHT;
        else if (n >= 100 && n <= 107)
            style->background = n - 100 + BRIGHT;
        else if (n == 39)
            style->foreground = default_style.foreground;
        else if (n == 49)
            style->background = default_style.background;
        else if (n == 38 || n == 48)
            i += find_other_color(parser->numbers + i, parser->count - i,
                                  n == 38 ? &style->foreground : &style->background) - 1;
    }
}

uint8_t escape_pack_colors(struct text_style style)
{
    uint8_t foreground = style.foreground | (style.is_bold ? BRIGHT : 0);
    return style.is_inverted ? style.background | foreground << 4
                             : foreground | style.background << 4;
}

const char *escape_for_key(uint8_t key)
{
    switch (key) {
    case KEY_UP:        return "\033[A";
    case KEY_DOWN:      return "\033[B";
    case KEY_RIGHT:     return "\033[C";
    case KEY_LEFT:      return "\033[D";
    case KEY_HOME:      return "\033[H";
    case KEY_END:       return "\033[F";
    case KEY_INSERT:    return "\033[2~";
    case KEY_DELETE:    return "\033[3~";
    case KEY_PAGE_UP:   return "\033[5~";
    case KEY_PAGE_DOWN: return "\033[6~";
    default:            return NULL;
    }
}
