// A scrolling text screen, drawn on the framebuffer.
#pragma once

#include <stdbool.h>

#include "file.h"

// Returns false if there is no display. screen_putc() then does nothing.
bool screen_init(void);

// Shows what is wrong, even if a program has the screen.
void screen_take_back(void);

// For /dev/screen. While a program has it open, nothing is drawn here. After that, the text
// comes back, including what has been printed meanwhile.
int screen_open(struct file *file);
int screen_control(struct file *file, unsigned request, uintptr_t argument);
void *screen_page(struct file *file, uint32_t number);
void screen_close(struct file *file);

// How many characters fit on the screen. Both are 0 if there is no display.
void screen_get_size(unsigned *columns, unsigned *rows);

// Understands \n, \r, \t and \b, and the usual escape sequences. Like a terminal, \b only moves
// the cursor. Colors and so on stay as they are until something changes them.
void screen_putc(char c);
