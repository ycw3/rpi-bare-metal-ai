// USB, from the host's side.
//
// The host does all the talking: a device only ever answers. So a keyboard can't
// report a key press by itself. Instead, we ask it 100 times a second.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- For the rest of the kernel. See kernel/usb.c.

// Starts USB, looks for a keyboard, and prints what it finds. Call this before
// threads_run().
void usb_init(void);

// Starts a kernel process that notices when something is plugged in or out.
void usb_start_watching(void);

// ---- The controller. See board/usb_controller.c.

enum usb_speed { USB_HIGH_SPEED, USB_FULL_SPEED, USB_LOW_SPEED };

struct usb_device {
    uint8_t address; // 0 until it has been given one
    enum usb_speed speed;
    uint8_t packet_size; // the most it can handle at once in a control transfer
};

bool usb_controller_init(void); // false if it doesn't respond

// The one port on the board.
bool usb_port_is_connected(void);
bool usb_port_reset(enum usb_speed *speed); // makes the device start over, as address 0

// A control transfer: how devices are asked about themselves and set up. The first four
// values are explained in chapter 9 of the USB 2.0 specification. Data goes to or from
// the device, depending on the highest bit of type. Returns how many bytes that was, or
// a negative error number: EPIPE if the device refused, ETIMEDOUT if it didn't answer,
// or EIO if the transmission failed.
//
// The buffer can be anywhere, but only up to USB_MAX_DATA bytes are transferred.
#define USB_MAX_DATA 512
int usb_control(const struct usb_device *device, uint8_t type, uint8_t request,
                uint16_t value, uint16_t index, void *data, size_t size);

// Asking a device for news, again and again. Only one device at a time.
#define USB_MAX_REPORT 64
void usb_poll_start(const struct usb_device *device, uint8_t endpoint, size_t packet_size);
void usb_poll_stop(void);
// Collects the answer to the last question, and asks the next one. Never waits, so it
// can be called from an interrupt. Returns how many bytes the device had to say, 0 if it
// answered that there is nothing new, or a negative error number. EAGAIN means that
// there is no answer yet.
int usb_poll(uint8_t report[USB_MAX_REPORT]);

// What the controller said about the last control transfer that failed.
uint32_t usb_last_events(void);
