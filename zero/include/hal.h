// The hardware interface. Everything in kernel/ reaches the board through these
// functions, so supporting another board means implementing this file again.
#pragma once

#include <stdbool.h>
#include <stdint.h>

extern const char board_name[];

// Text console.
void console_init(void);
void console_putc(char c);
int console_try_getc(void); // next received byte, or -1 if there is none

// Status LED.
void led_init(void);
void led_set(bool on);

// Time since power-on.
uint64_t timer_us(void);
void delay_us(uint32_t us);
