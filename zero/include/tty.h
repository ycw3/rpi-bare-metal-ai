// The terminal: turns single key presses into lines of input.
#pragma once

#include <stddef.h>
#include <stdint.h>

void tty_init(void);

// Adds a character that the user typed. May be called from an interrupt.
void tty_key_typed(char c);

// Reads one line, or as much of it as fits. The rest is returned by the next call.
// Waits until the user presses Enter, showing what they type and letting them
// correct it with Backspace. Returns 0, meaning "end of file", for Ctrl-D on an
// empty line.
//
// Ctrl-C stops the processes in the foreground group. If they all ignore that, as a
// shell does, it starts a new line instead, and the reader gets an empty one.
int tty_read(char *buffer, size_t size);

// Whether reading would have to wait. See poll() in file.h. Someone has to call this or
// tty_read() for the user to see what they type.
int tty_poll(void);

// For ioctl().
int tty_control(unsigned request, uintptr_t argument);
