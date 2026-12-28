// The terminal: turns single key presses into lines of input.
#pragma once

#include <stddef.h>

void tty_init(void);

// Reads one line, or as much of it as fits. The rest is returned by the next call.
// Waits until the user presses Enter, showing what they type and letting them
// correct it with Backspace. Returns 0, meaning "end of file", for Ctrl-D on an
// empty line.
int tty_read(char *buffer, size_t size);
