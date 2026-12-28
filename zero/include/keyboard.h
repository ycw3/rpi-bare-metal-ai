// USB keyboards.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "usb.h"

// Starts listening to a keyboard. The interface and endpoint are from its description.
void keyboard_connect(const struct usb_device *device, uint8_t interface, uint8_t endpoint,
                      size_t packet_size);
void keyboard_disconnect(void);

// Whether there is one, and it still answers.
bool keyboard_is_connected(void);

// Called for each timer tick, from the interrupt.
void keyboard_tick(void);

// Turns the keyboard's lights on or off if that is needed. Not for use in an interrupt.
void keyboard_update_lights(void);
