// The hardware interface. Everything in kernel/ reaches the board through these
// functions, so supporting another board means implementing this file again.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern const char board_name[];

// Serial port.
void serial_init(void);
void serial_putc(char c);
// Calls handler from the interrupt for each byte that arrives.
void serial_on_input(void (*handler)(char c));

// Display. Each pixel is 0xFFRRGGBB.
struct framebuffer {
    uint32_t *pixels;
    unsigned width;
    unsigned height;
    unsigned stride; // pixels from the start of one row to the next
};
bool framebuffer_init(struct framebuffer *fb); // false if there is no display

// How much memory the CPU may use, starting at address 0. The GPU has the rest.
uintptr_t memory_size(void);

// Status LED.
void led_init(void);
void led_set(bool on);

// The SD card, one block at a time. These return false if something goes wrong.
#define SDCARD_BLOCK_SIZE 512
bool sdcard_init(void);
bool sdcard_read(uint32_t block, void *buffer);
bool sdcard_write(uint32_t block, const void *buffer);

// Random numbers that nobody can predict. After random_init(), it can take a moment until there
// are any, and also after many calls. Then random_get() returns false.
void random_init(void);
bool random_get(uint32_t *number);

// Time since power-on.
uint64_t timer_us(void);
void delay_us(uint32_t us);
// Calls handler from the timer interrupt, again and again.
void timer_every(uint32_t interval_us, void (*handler)(void));

// Runs the handlers for all devices that are asking for attention.
void interrupts_dispatch(void);
