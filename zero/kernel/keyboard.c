// Turns the reports of a USB keyboard into characters.
//
// Keyboards describe their reports in a complicated language. But all of them also know
// a simple one, the "boot protocol", meant for exactly this situation. Its reports are 8
// bytes: which of Shift, Ctrl and so on are down, an unused byte, and up to six keys that
// are down. It says nothing about what changed, so we compare it with the one before.

#include "keyboard.h"

#include "kerrno.h"
#include "kstring.h"
#include "tty.h"

#define REPORT_SIZE 8
#define FIRST_KEY   2

#define MODIFIER_CTRL  0x11 // left or right
#define MODIFIER_SHIFT 0x22

#define KEY_A           0x04
#define KEY_Z           0x1D
#define KEY_ENTER       0x28
#define KEY_CAPS_LOCK   0x39
#define KEY_NUM_ENTER   0x58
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

static struct usb_device keyboard;
static uint8_t keyboard_interface;
static volatile bool connected;
static volatile int errors; // in a row
#define MAX_ERRORS    25    // a quarter of a second
#define TIMEOUT_COUNT 10    // a timeout takes longer than other errors, so it counts for more

static uint8_t last_report[REPORT_SIZE];
static uint8_t held_key; // the one that is repeating, or 0
static int repeat_in;    // ticks

static volatile bool caps_lock;
static bool caps_lock_light;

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

static void type(uint8_t key, uint8_t modifiers)
{
    char c = character_for(key, modifiers);
    if (c)
        tty_key_typed(c);
}

static bool is_down(const uint8_t *report, uint8_t key)
{
    for (int i = FIRST_KEY; i < REPORT_SIZE; i++) {
        if (report[i] == key)
            return true;
    }
    return false;
}

static void handle_report(const uint8_t *report)
{
    if (report[FIRST_KEY] == TOO_MANY_KEYS)
        return;

    for (int i = FIRST_KEY; i < REPORT_SIZE; i++) {
        uint8_t key = report[i];
        if (key == 0 || is_down(last_report, key))
            continue;
        if (key == KEY_CAPS_LOCK) {
            caps_lock = !caps_lock;
            continue;
        }
        type(key, report[0]);
        held_key = key;
        repeat_in = REPEAT_DELAY;
    }
    if (held_key && !is_down(report, held_key))
        held_key = 0;
    memcpy(last_report, report, REPORT_SIZE);
}

void keyboard_tick(void)
{
    if (!connected)
        return;

    uint8_t report[USB_MAX_REPORT] = { 0 };
    int size = usb_poll(report);
    if (size == -EAGAIN) {
        // no answer yet
    } else if (size < 0) {
        errors += size == -ETIMEDOUT ? TIMEOUT_COUNT : 1;
        held_key = 0; // or it would repeat forever if the keyboard is gone
    } else {
        errors = 0;
        if (size > FIRST_KEY)
            handle_report(report);
    }

    if (held_key && --repeat_in <= 0) {
        type(held_key, last_report[0]);
        repeat_in = REPEAT_INTERVAL;
    }
}

bool keyboard_is_connected(void)
{
    return connected && errors < MAX_ERRORS;
}

void keyboard_connect(const struct usb_device *device, uint8_t interface, uint8_t endpoint,
                      size_t packet_size)
{
    keyboard = *device;
    keyboard_interface = interface;
    memset(last_report, 0, sizeof last_report);
    held_key = 0;
    errors = 0;
    caps_lock = caps_lock_light = false;
    usb_poll_start(device, endpoint, packet_size);
    connected = true;
}

void keyboard_disconnect(void)
{
    connected = false;
    usb_poll_stop();
}

void keyboard_update_lights(void)
{
    if (!connected || caps_lock == caps_lock_light)
        return;
    caps_lock_light = caps_lock;
    uint8_t lights = caps_lock_light ? LIGHT_CAPS_LOCK : 0;
    // Set_Report, for the output report. If it fails, the light is wrong. Too bad.
    usb_control(&keyboard, 0x21, 0x09, 0x0200, keyboard_interface, &lights, 1);
}
