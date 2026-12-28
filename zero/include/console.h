// The console: text output to both the serial port and the screen, and input from
// the serial port.
#pragma once

void console_init(void);
void console_putc(char c);

// Returns the next character typed, sleeping until there is one.
char console_getc(void);
