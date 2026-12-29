// What programs can read from /dev/input. Shared by the kernel and the programs.
//
// While a program has this file open, the keyboard and the mouse belong to it. Nothing that
// is typed on a USB keyboard reaches the terminal then.
#pragma once

#include <stdint.h>

enum input_type {
    INPUT_KEY,
    INPUT_MOUSE,
};

struct input_event {
    uint8_t type;

    // For keys.
    uint8_t is_down;   // pressed, or still held and repeating. Otherwise released
    uint8_t key;       // which one. The numbers are from the USB standard
    uint8_t modifiers; // which of Shift, Ctrl, Alt and so on are down
    uint8_t character; // what it means, or 0

    // For the mouse.
    uint8_t buttons;     // which ones are down
    int16_t x, y, wheel; // how far it has moved since the last event: right and down
};

#define MODIFIER_CTRL  0x11 // left or right
#define MODIFIER_SHIFT 0x22
#define MODIFIER_ALT   0x44

#define BUTTON_LEFT   0x01
#define BUTTON_RIGHT  0x02
#define BUTTON_MIDDLE 0x04

// Some of the keys that have no character. KEY_FIRST_MODIFIER is followed by seven others,
// in the order of the bits in modifiers.
#define KEY_ENTER          0x28
#define KEY_ESCAPE         0x29
#define KEY_BACKSPACE      0x2A
#define KEY_TAB            0x2B
#define KEY_F1             0x3A
#define KEY_F4             0x3D
#define KEY_F10            0x43
#define KEY_INSERT         0x49
#define KEY_HOME           0x4A
#define KEY_PAGE_UP        0x4B
#define KEY_DELETE         0x4C
#define KEY_END            0x4D
#define KEY_PAGE_DOWN      0x4E
#define KEY_RIGHT          0x4F
#define KEY_LEFT           0x50
#define KEY_DOWN           0x51
#define KEY_UP             0x52
#define KEY_FIRST_MODIFIER 0xE0
