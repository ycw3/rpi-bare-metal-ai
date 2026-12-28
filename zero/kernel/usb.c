// Finds out what is plugged in, and sets up the first keyboard it comes across, whether
// it is connected directly or through hubs.

#include "usb.h"

#include "kerrno.h"
#include "keyboard.h"
#include "kprintf.h"
#include "process.h"

// Requests that every device understands. The type says which way the data goes, and
// whether the request is a standard one, one for this class of devices, or for an
// interface or port of it.
#define GET_STATUS        0
#define CLEAR_FEATURE     1
#define SET_FEATURE       3
#define SET_ADDRESS       5
#define GET_DESCRIPTOR    6
#define SET_CONFIGURATION 9

#define TO_DEVICE         0x00
#define TO_INTERFACE      0x21
#define TO_HUB_PORT       0x23
#define FROM_DEVICE       0x80
#define FROM_HUB          0xA0
#define FROM_HUB_PORT     0xA3

// Descriptors: how devices describe themselves. Each one starts with its size and type.
#define DESCRIPTOR_DEVICE        1
#define DESCRIPTOR_CONFIGURATION 2
#define DESCRIPTOR_INTERFACE     4
#define DESCRIPTOR_ENDPOINT      5
#define DESCRIPTOR_HUB           0x29

struct device_descriptor {
    uint8_t size, type;
    uint16_t usb_version;
    uint8_t class, subclass, protocol;
    uint8_t packet_size;
    uint16_t vendor, product, version;
    uint8_t names[3];
    uint8_t configurations;
};

struct configuration_descriptor {
    uint8_t size, type;
    uint16_t total_size; // with all the descriptors that follow it
    uint8_t interfaces;
    uint8_t number;
    uint8_t name, attributes, power;
} __attribute__((packed));

struct interface_descriptor {
    uint8_t size, type;
    uint8_t number, alternative, endpoints;
    uint8_t class, subclass, protocol;
    uint8_t name;
};

struct endpoint_descriptor {
    uint8_t size, type;
    uint8_t address; // the highest bit means "to the host"
    uint8_t attributes;
    uint16_t packet_size;
    uint8_t interval;
} __attribute__((packed));

#define CLASS_KEYBOARDS_AND_SUCH 3
#define SUBCLASS_BOOT            1
#define PROTOCOL_KEYBOARD        1
#define CLASS_HUB                9

#define ENDPOINT_TO_HOST 0x80
#define ENDPOINT_KIND    0x03
#define ENDPOINT_POLLED  3

// For keyboards.
#define SET_IDLE     0x0A
#define SET_PROTOCOL 0x0B

// For hubs.
#define PORT_CONNECTION        0
#define PORT_RESET             4
#define PORT_POWER             8
#define PORT_CONNECTION_CHANGE 16
#define PORT_RESET_CHANGE      20
#define PORT_IS_LOW_SPEED      (1u << 9)
#define PORT_IS_HIGH_SPEED     (1u << 10)
#define MAX_HUB_PORTS          15
#define MAX_HUB_DEPTH          4

static bool quiet; // don't print, because we are only trying again
static uint8_t last_address;

// While starting up, these are part of the boot messages. Later, they appear in the
// middle of whatever is on the screen, so they need a line of their own.
static bool starting = true;
#define REPORT(format, ...)                                              \
    do {                                                                 \
        if (!quiet)                                                      \
            kprintf("%susb     " format "\n", starting ? "  " : "\n[kernel] ", \
                    ##__VA_ARGS__);                                      \
    } while (0)

static const char *speed_name(enum usb_speed speed)
{
    return speed == USB_LOW_SPEED ? "low speed" : speed == USB_FULL_SPEED ? "full speed"
                                                                         : "high speed";
}

static void report_failure(const char *what, int error)
{
    const char *reason = error == -ETIMEDOUT ? "no answer"
                       : error == -EPIPE     ? "refused"
                                             : "transmission error";
    REPORT("%s failed: %s (0x%lx)", what, reason, (unsigned long)usb_last_events());
}

// What came of looking for a keyboard somewhere.
enum outcome { FOUND, NOT_FOUND, FAILED };

static enum outcome find_keyboard(const struct usb_device *device, int depth);

// Starts what is connected to one port of a hub, and looks for a keyboard there.
static enum outcome explore_port(const struct usb_device *hub, unsigned port, int depth)
{
    uint32_t status = 0; // and what has changed about it, in the upper half
    int result = usb_control(hub, FROM_HUB_PORT, GET_STATUS, 0, port, &status, 4);
    if (result < 0) {
        report_failure("asking a hub about a port", result);
        return FAILED;
    }
    if (!(status & (1u << PORT_CONNECTION)))
        return NOT_FOUND;

    process_sleep_ms(100); // let the contacts settle
    usb_control(hub, TO_HUB_PORT, CLEAR_FEATURE, PORT_CONNECTION_CHANGE, port, NULL, 0);
    result = usb_control(hub, TO_HUB_PORT, SET_FEATURE, PORT_RESET, port, NULL, 0);
    if (result < 0) {
        report_failure("resetting a hub's port", result);
        return FAILED;
    }
    for (int i = 0; i < 20; i++) {
        process_sleep_ms(20);
        result = usb_control(hub, FROM_HUB_PORT, GET_STATUS, 0, port, &status, 4);
        if (result >= 0 && (status >> 16 & (1u << PORT_RESET)))
            break;
    }
    usb_control(hub, TO_HUB_PORT, CLEAR_FEATURE, PORT_RESET_CHANGE, port, NULL, 0);
    process_sleep_ms(30);

    struct usb_device device = {
        .speed = status & PORT_IS_LOW_SPEED    ? USB_LOW_SPEED
               : status & PORT_IS_HIGH_SPEED ? USB_HIGH_SPEED
                                             : USB_FULL_SPEED,
    };
    return find_keyboard(&device, depth + 1);
}

static enum outcome explore_hub(const struct usb_device *hub, int depth)
{
    if (depth == MAX_HUB_DEPTH)
        return NOT_FOUND;

    uint8_t descriptor[16] = { 0 };
    int result = usb_control(hub, FROM_HUB, GET_DESCRIPTOR, DESCRIPTOR_HUB << 8, 0, descriptor,
                             sizeof descriptor);
    if (result < 7) {
        report_failure("asking a hub about itself", result);
        return FAILED;
    }
    unsigned ports = descriptor[2];
    unsigned power_delay = descriptor[5] * 2; // in ms
    REPORT("hub with %u ports, %s", ports, speed_name(hub->speed));
    if (ports > MAX_HUB_PORTS)
        ports = MAX_HUB_PORTS;

    for (unsigned port = 1; port <= ports; port++)
        usb_control(hub, TO_HUB_PORT, SET_FEATURE, PORT_POWER, port, NULL, 0);
    process_sleep_ms(power_delay + 100);

    enum outcome all = NOT_FOUND;
    for (unsigned port = 1; port <= ports; port++) {
        enum outcome outcome = explore_port(hub, port, depth);
        if (outcome == FOUND)
            return FOUND;
        if (outcome == FAILED)
            all = FAILED;
    }
    return all;
}

// Looks through a configuration for an interface that is a keyboard, and starts it.
// One device can have several interfaces: a wireless receiver is often a keyboard and a
// mouse at once.
static bool start_keyboard(const struct usb_device *device, const uint8_t *descriptors,
                           size_t size)
{
    const struct interface_descriptor *interface = NULL;

    for (size_t at = 0; at + 2 <= size && descriptors[at] >= 2; at += descriptors[at]) {
        uint8_t type = descriptors[at + 1];
        size_t left = size - at;

        if (type == DESCRIPTOR_INTERFACE && left >= sizeof *interface) {
            interface = (const struct interface_descriptor *)(descriptors + at);
            if (interface->class != CLASS_KEYBOARDS_AND_SUCH
                || interface->subclass != SUBCLASS_BOOT
                || interface->protocol != PROTOCOL_KEYBOARD)
                interface = NULL;
        } else if (type == DESCRIPTOR_ENDPOINT && interface
                   && left >= sizeof(struct endpoint_descriptor)) {
            const struct endpoint_descriptor *endpoint =
                (const struct endpoint_descriptor *)(descriptors + at);
            if (!(endpoint->address & ENDPOINT_TO_HOST)
                || (endpoint->attributes & ENDPOINT_KIND) != ENDPOINT_POLLED)
                continue;

            // Use the simple kind of reports, and only report changes. Some keyboards
            // refuse one or the other, but work anyway.
            usb_control(device, TO_INTERFACE, SET_PROTOCOL, 0, interface->number, NULL, 0);
            usb_control(device, TO_INTERFACE, SET_IDLE, 0, interface->number, NULL, 0);
            keyboard_connect(device, interface->number, endpoint->address & 0xF,
                             endpoint->packet_size & 0x7FF);
            return true;
        }
    }
    return false;
}

// Gets a device that has just been reset ready for use, and looks for a keyboard in it or
// behind it.
static enum outcome find_keyboard(const struct usb_device *new_device, int depth)
{
    struct usb_device device = *new_device;
    device.address = 0;
    device.packet_size = 8; // always works, for the first 8 bytes

    struct device_descriptor descriptor = { 0 };
    int result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR, DESCRIPTOR_DEVICE << 8, 0,
                             &descriptor, 8);
    if (result < 8) {
        report_failure("asking a device about itself", result);
        return FAILED;
    }
    if (descriptor.packet_size >= 8)
        device.packet_size = descriptor.packet_size;

    // After a reset, every device answers to address 0. Move this one out of the way of
    // the next.
    uint8_t address = ++last_address;
    result = usb_control(&device, TO_DEVICE, SET_ADDRESS, address, 0, NULL, 0);
    if (result < 0) {
        report_failure("giving a device an address", result);
        return FAILED;
    }
    process_sleep_ms(20);
    device.address = address;

    result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR, DESCRIPTOR_DEVICE << 8, 0,
                         &descriptor, sizeof descriptor);
    if (result < (int)sizeof descriptor) {
        report_failure("asking a device for its details", result);
        return FAILED;
    }

    static uint8_t configuration[USB_MAX_DATA] __attribute__((aligned(4)));
    const struct configuration_descriptor *header = (const void *)configuration;
    result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR, DESCRIPTOR_CONFIGURATION << 8, 0,
                         configuration, sizeof *header);
    if (result >= (int)sizeof *header)
        result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR,
                             DESCRIPTOR_CONFIGURATION << 8, 0, configuration,
                             header->total_size);
    if (result < (int)sizeof *header) {
        report_failure("asking a device what it can do", result);
        return FAILED;
    }
    size_t size = result;

    result = usb_control(&device, TO_DEVICE, SET_CONFIGURATION, header->number, 0, NULL, 0);
    if (result < 0) {
        report_failure("turning on a device", result);
        return FAILED;
    }

    if (descriptor.class == CLASS_HUB)
        return explore_hub(&device, depth);
    if (start_keyboard(&device, configuration, size)) {
        quiet = false;
        REPORT("keyboard connected (%04x:%04x, %s)", descriptor.vendor, descriptor.product,
               speed_name(device.speed));
        return FOUND;
    }
    REPORT("%04x:%04x is not a keyboard", descriptor.vendor, descriptor.product);
    return NOT_FOUND;
}

static void explore(void)
{
    // Some devices don't get it right the first time.
    for (int attempt = 0; attempt < 3; attempt++) {
        struct usb_device device = { 0 };
        last_address = 0;
        if (!usb_port_reset(&device.speed))
            REPORT("the port didn't turn on");
        else if (find_keyboard(&device, 0) != FAILED)
            return;
    }
}

static bool available;

void usb_init(void)
{
    available = usb_controller_init();
    if (!available) {
        REPORT("the controller doesn't respond");
        return;
    }

    for (int i = 0; i < 50 && !usb_port_is_connected(); i++)
        process_sleep_ms(10);
    if (usb_port_is_connected())
        explore();
    else
        REPORT("nothing is plugged in");
}

// How long to wait before looking again at devices that weren't a keyboard. One may have
// been plugged into a hub since.
#define LOOK_AGAIN_MS 2000
#define CHECK_MS      100

// Runs as a process of its own, because it has to wait a lot.
static void watch(void)
{
    starting = false;
    bool had_keyboard = keyboard_is_connected();
    bool was_plugged_in = usb_port_is_connected();
    int look_again_in = LOOK_AGAIN_MS;

    for (;;) {
        process_sleep_ms(CHECK_MS);
        bool plugged_in = usb_port_is_connected();

        if (plugged_in && keyboard_is_connected()) {
            keyboard_update_lights();
            had_keyboard = was_plugged_in = true;
            continue;
        }

        quiet = true; // the second time, there is nothing new to say
        if (had_keyboard) {
            quiet = false;
            keyboard_disconnect();
            REPORT("keyboard disconnected");
            had_keyboard = false;
            look_again_in = 0;
        }
        if (plugged_in != was_plugged_in) {
            quiet = false;
            was_plugged_in = plugged_in;
            look_again_in = 0;
        }

        look_again_in -= CHECK_MS;
        if (plugged_in && look_again_in <= 0) {
            explore();
            look_again_in = LOOK_AGAIN_MS;
        }
    }
}

void usb_start_watching(void)
{
    if (available)
        process_start_kernel("usb", watch);
}
