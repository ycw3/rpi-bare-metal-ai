// USB keyboards.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "usb.h"

#define KEYBOARD_REPORT_SIZE 8

struct keyboard {
    uint8_t last_report[KEYBOARD_REPORT_SIZE];
    uint8_t held_key; // the one that is repeating, or 0
    int repeat_in;    // ticks
    bool caps_lock_light;
};

// Finds out what has changed since the last report, and passes it on. May be called from
// an interrupt, like the next two.
void keyboard_report(struct keyboard *keyboard, const uint8_t *report);

// Called for each timer tick. Repeats a key that is held down.
void keyboard_tick(struct keyboard *keyboard);

// For when it doesn't answer any more. Otherwise, a key would seem to be down forever.
void keyboard_release_all(struct keyboard *keyboard);

// Turns the keyboard's lights on or off if that is needed. Not for use in an interrupt.
void keyboard_update_lights(struct keyboard *keyboard, const struct usb_device *device,
                            uint8_t interface);
