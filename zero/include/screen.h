// A scrolling text screen, drawn on the framebuffer.
#pragma once

#include <stdbool.h>

struct screen_info {
    unsigned width, height;  // in pixels
    unsigned columns, rows;  // in characters
};

// Returns false if there is no display. screen_putc() then does nothing.
bool screen_init(struct screen_info *info);

// Understands \n, \r, \t and \b. Like a terminal, \b only moves the cursor.
void screen_putc(char c);
