// Escape sequences: what programs and terminals say to each other besides plain text. They start
// with the character Escape. A program sends "\033[5;10H" to move the cursor to row 5 and
// column 10, and the terminal sends "\033[A" when the user presses the key with the arrow up.
// The first terminal that worked like this was the VT100 from 1978.
//
// The kernel uses this for the text screen, and the program "terminal" for its window.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define ESCAPE_NUMBERS 8

struct escape_parser {
    uint8_t state;
    uint8_t count;                      // of numbers
    uint16_t numbers[ESCAPE_NUMBERS];   // separated by ; in the sequence
    bool is_private;                    // it has a ? before the numbers
    bool is_short;                      // it has no [ after the Escape
    char command;                       // the last character, which says what to do
};

enum escape_result {
    ESCAPE_TEXT, // this character is not part of a sequence
    ESCAPE_MORE, // it is, but the sequence goes on
    ESCAPE_DONE, // the sequence is complete, and in the parser
};

// Takes the next character. Start with a parser that is all zeros.
enum escape_result escape_parse(struct escape_parser *parser, char c);

// One of the numbers. Most sequences allow leaving them out. Then this returns the default, and
// also for 0, which nearly always means the same.
int escape_number(const struct escape_parser *parser, int index, int default_value);

// How the text looks that is printed from now on.
struct text_style {
    uint8_t foreground, background; // numbers of colors
    bool is_bold, is_inverted;
};

extern const struct text_style default_style;
extern const uint32_t escape_colors[16]; // 0xRRGGBB

// Changes the style as the command m says. The numbers are 31 for red text, 42 for a green
// background, 7 for "inverted", 0 for "back to normal", and so on.
void escape_change_style(const struct escape_parser *parser, struct text_style *style);

// Puts the two colors into one number: the foreground in the low four bits.
uint8_t escape_pack_colors(struct text_style style);

// What a terminal sends for a key that doesn't have a character, or NULL. The numbers of the
// keys are in input_event.h.
const char *escape_for_key(uint8_t key);
