// Where key presses and mouse movements go: to the program that has /dev/input open, or to
// the terminal.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "file.h"
#include "input_event.h"

// These may be called from an interrupt.
void input_key(uint8_t key, uint8_t modifiers, char character, bool is_down);
void input_mouse(uint8_t buttons, int x, int y, int wheel);

// For /dev/input. Only one program can have it open.
int input_open(struct file *file);
int input_read(struct file *file, void *buffer, size_t size);
int input_poll(struct file *file);
void input_close(struct file *file);
