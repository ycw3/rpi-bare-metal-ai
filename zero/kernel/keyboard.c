// Turns the reports of a USB keyboard into characters.
//
// Keyboards describe their reports in a complicated language. But all of them also know
// a simple one, the "boot protocol", meant for exactly this situation. Its reports are 8
// bytes: which of Shift, Ctrl and so on are down, an unused byte, and up to six keys that
// are down. It says nothing about what changed, so we compare it with the one before.

#include "keyboard.h"

#include "input.h"
#include "kstring.h"

#define FIRST_KEY 2

#define KEY_A           0x04
#define KEY_Z           0x1D
#define KEY_CAPS_LOCK   0x39
#define TOO_MANY_KEYS   0x01 // sent in place of every key

#define LIGHT_CAPS_LOCK (1u << 1)

// The keys have numbers that say where they are, not what is printed on them. This is
// the American layout, from KEY_A up. 0 means that the key does nothing here.
static const char plain[] =
    "abcdefghijklmnopqrstuvwxyz1234567890"
    "\r\x1B\x7F\t -=[]\\#;'`,./" // Enter, Escape, Backspace, Tab, Space
    "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x7F\0\0\0\0\0\0" // Caps Lock to Up; Delete
    "\0/*-+\r1234567890."; // the number pad
static const char shifted[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()"
    "\r\x1B\x7F\t _+{}|~:\"~<>?"
    "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x7F\0\0\0\0\0\0"
    "\0/*-+\r1234567890.";
_Static_assert(sizeof plain == sizeof shifted, "the two layouts must match");
_Static_assert(KEY_A + sizeof plain - 1 == 0x64, "the layout has the wrong length");

// A key that is held down starts repeating after a while. Both are in ticks.
#define REPEAT_DELAY    40
#define REPEAT_INTERVAL 3

// All keyboards share this one.
static volatile bool caps_lock;

static char character_for(uint8_t key, uint8_t modifiers)
{
    if (key < KEY_A || key >= KEY_A + sizeof plain - 1)
        return 0;

    bool shift = modifiers & MODIFIER_SHIFT;
    if (caps_lock && key <= KEY_Z)
        shift = !shift;
    char c = (shift ? shifted : plain)[key - KEY_A];

    // Ctrl keeps only the lowest five bits. That is why Ctrl-C is 3, as in "the third
    // letter".
    if ((modifiers & MODIFIER_CTRL) && c >= '@' && c <= '~')
        c &= 0x1F;
    return c;
}

static void send(uint8_t key, uint8_t modifiers, bool is_down)
{
    input_key(key, modifiers, character_for(key, modifiers), is_down);
}

static bool contains(const uint8_t *report, uint8_t key)
{
    for (int i = FIRST_KEY; i < KEYBOARD_REPORT_SIZE; i++) {
        if (report[i] == key)
            return true;
    }
    return false;
}

void keyboard_report(struct keyboard *keyboard, const uint8_t *report)
{
    const uint8_t *last = keyboard->last_report;
    uint8_t modifiers = report[0];
    if (report[FIRST_KEY] == TOO_MANY_KEYS)
        return;

    // Shift, Ctrl and so on are keys too, but the report has only one bit for each.
    for (int bit = 0; bit < 8; bit++) {
        if ((modifiers ^ last[0]) & 1u << bit)
            send(KEY_FIRST_MODIFIER + bit, modifiers, modifiers & 1u << bit);
    }
    for (int i = FIRST_KEY; i < KEYBOARD_REPORT_SIZE; i++) {
        if (last[i] && !contains(report, last[i]))
            send(last[i], modifiers, false);
    }
    for (int i = FIRST_KEY; i < KEYBOARD_REPORT_SIZE; i++) {
        uint8_t key = report[i];
        if (key == 0 || contains(last, key))
            continue;
        if (key == KEY_CAPS_LOCK)
            caps_lock = !caps_lock;
        send(key, modifiers, true);
        keyboard->held_key = key == KEY_CAPS_LOCK ? 0 : key;
        keyboard->repeat_in = REPEAT_DELAY;
    }
    if (keyboard->held_key && !contains(report, keyboard->held_key))
        keyboard->held_key = 0;
    memcpy(keyboard->last_report, report, KEYBOARD_REPORT_SIZE);
}

void keyboard_tick(struct keyboard *keyboard)
{
    if (keyboard->held_key && --keyboard->repeat_in <= 0) {
        send(keyboard->held_key, keyboard->last_report[0], true);
        keyboard->repeat_in = REPEAT_INTERVAL;
    }
}

void keyboard_release_all(struct keyboard *keyboard)
{
    static const uint8_t nothing[KEYBOARD_REPORT_SIZE];
    keyboard_report(keyboard, nothing);
}

void keyboard_update_lights(struct keyboard *keyboard, const struct usb_device *device,
                            uint8_t interface)
{
    if (caps_lock == keyboard->caps_lock_light)
        return;
    keyboard->caps_lock_light = caps_lock;
    uint8_t lights = caps_lock ? LIGHT_CAPS_LOCK : 0;
    // Set_Report, for the output report. If it fails, the light is wrong. Too bad.
    usb_control(device, 0x21, 0x09, 0x0200, interface, &lights, 1);
}
