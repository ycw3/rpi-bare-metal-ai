// Finds out what is plugged in, directly or through hubs, and sets up all keyboards and
// mice.

#include "usb.h"

#include "arch/cpu.h"
#include "input.h"
#include "kerrno.h"
#include "keyboard.h"
#include "kprintf.h"
#include "kstring.h"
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
#define PROTOCOL_MOUSE           2
#define CLASS_HUB                9

#define ENDPOINT_TO_HOST 0x80
#define ENDPOINT_KIND    0x03
#define ENDPOINT_POLLED  3

// For keyboards and mice.
#define SET_IDLE     0x0A
#define SET_PROTOCOL 0x0B

// For hubs.
#define PORT_CONNECTION        0
#define PORT_RESET             4
#define PORT_POWER             8
#define PORT_CHANGES           16 // the first of five, in the same order as the above
#define PORT_IS_LOW_SPEED      (1u << 9)
#define PORT_IS_HIGH_SPEED     (1u << 10)
#define MAX_HUB_PORTS          15
#define MAX_HUB_DEPTH          4

// Everything that is plugged in. A device that is two things at once, like the receiver of a
// wireless keyboard and mouse, is here twice.
enum kind { HUB, KEYBOARD, MOUSE, OTHER };

struct connection {
    enum kind kind;
    uint32_t path; // the ports on the way there, with one hexadecimal digit for each
    uint16_t vendor, product;
    struct usb_device device;
    unsigned ports; // of a hub

    // For everything that we ask for news. That doesn't include OTHER.
    bool is_polled;
    unsigned poll; // see usb_poll()
    int errors;    // in a row
    uint8_t interface;
    struct keyboard keyboard;
};

#define MAX_CONNECTIONS 16
static struct connection connections[MAX_CONNECTIONS];
static unsigned connection_count;
static unsigned polls_used;
static volatile bool is_listening; // usb_tick() may use the above
static volatile bool hub_has_news;

#define MAX_ERRORS    25 // a quarter of a second
#define TIMEOUT_COUNT 10 // a timeout takes longer than other errors, so it counts for more

static bool quiet; // don't print, because we are only trying again
static uint8_t last_address;

// While starting up, these are part of the boot messages. Later, they appear in the
// middle of whatever is on the screen, so they need a line of their own.
static bool starting = true;
#define REPORT(format, ...)                                              \
    kprintf("%susb     " format "\n", starting ? "  " : "\n[kernel] ", ##__VA_ARGS__)

static void report_failure(const char *what, int error)
{
    const char *reason = error == -ETIMEDOUT ? "no answer"
                       : error == -EPIPE     ? "refused"
                                             : "transmission error";
    if (!quiet)
        REPORT("%s failed: %s (0x%lx)", what, reason, (unsigned long)usb_last_events());
}

// Exploring. These return false if a device didn't work as it should.

static bool explore_device(enum usb_speed speed, uint32_t path);

static struct connection *add_connection(enum kind kind, uint32_t path,
                                         const struct usb_device *device,
                                         const struct device_descriptor *descriptor)
{
    static struct connection too_many;
    struct connection *connection = connection_count < MAX_CONNECTIONS
                                  ? &connections[connection_count++] : &too_many;
    *connection = (struct connection){
        .kind = kind, .path = path, .device = *device,
        .vendor = descriptor->vendor, .product = descriptor->product,
    };
    return connection;
}

// Starts asking for news, if there is room for one more.
static void start_polling(struct connection *connection, const struct endpoint_descriptor *endpoint)
{
    if (polls_used == USB_POLLS)
        return;
    connection->poll = polls_used++;
    connection->is_polled = true;
    usb_poll_start(connection->poll, &connection->device, endpoint->address & 0xF,
                   endpoint->packet_size & 0x7FF);
}

// Tells a hub that we know about all changes to this port.
static void accept_changes(const struct usb_device *hub, unsigned port, uint32_t status)
{
    for (int change = 0; change < 5; change++) {
        if (status >> 16 & 1u << change)
            usb_control(hub, TO_HUB_PORT, CLEAR_FEATURE, PORT_CHANGES + change, port, NULL, 0);
    }
}

// Starts what is connected to one port of a hub.
static bool explore_port(const struct usb_device *hub, unsigned port, uint32_t path)
{
    uint32_t status = 0; // and what has changed about it, in the upper half
    int result = usb_control(hub, FROM_HUB_PORT, GET_STATUS, 0, port, &status, 4);
    if (result < 0) {
        report_failure("asking a hub about a port", result);
        return false;
    }
    accept_changes(hub, port, status);
    if (!(status & (1u << PORT_CONNECTION)))
        return true;

    thread_sleep_ms(100); // let the contacts settle
    result = usb_control(hub, TO_HUB_PORT, SET_FEATURE, PORT_RESET, port, NULL, 0);
    if (result < 0) {
        report_failure("resetting a hub's port", result);
        return false;
    }
    for (int i = 0; i < 20; i++) {
        thread_sleep_ms(20);
        result = usb_control(hub, FROM_HUB_PORT, GET_STATUS, 0, port, &status, 4);
        if (result >= 0 && (status >> 16 & (1u << PORT_RESET)))
            break;
    }
    accept_changes(hub, port, status);
    thread_sleep_ms(30);

    return explore_device(status & PORT_IS_LOW_SPEED    ? USB_LOW_SPEED
                          : status & PORT_IS_HIGH_SPEED ? USB_HIGH_SPEED
                                                        : USB_FULL_SPEED,
                          path << 4 | port);
}

static bool explore_hub(struct connection *hub)
{
    const struct usb_device *device = &hub->device;
    if (hub->path >> 4 * MAX_HUB_DEPTH)
        return true;

    uint8_t descriptor[16] = { 0 };
    int result = usb_control(device, FROM_HUB, GET_DESCRIPTOR, DESCRIPTOR_HUB << 8, 0,
                             descriptor, sizeof descriptor);
    if (result < 7) {
        report_failure("asking a hub about itself", result);
        return false;
    }
    hub->ports = descriptor[2];
    unsigned power_delay = descriptor[5] * 2; // in ms
    unsigned ports = hub->ports < MAX_HUB_PORTS ? hub->ports : MAX_HUB_PORTS;

    for (unsigned port = 1; port <= ports; port++)
        usb_control(device, TO_HUB_PORT, SET_FEATURE, PORT_POWER, port, NULL, 0);
    thread_sleep_ms(power_delay + 100);

    bool works = true;
    for (unsigned port = 1; port <= ports; port++)
        works &= explore_port(device, port, hub->path);
    return works;
}

// Looks for the first endpoint of an interface that is meant for asking for news.
static const struct endpoint_descriptor *find_endpoint(const uint8_t *descriptors, size_t size,
                                                       size_t at)
{
    for (at += descriptors[at]; at + 2 <= size && descriptors[at] >= 2; at += descriptors[at]) {
        const struct endpoint_descriptor *endpoint = (const void *)(descriptors + at);
        if (endpoint->type == DESCRIPTOR_INTERFACE)
            return NULL;
        if (endpoint->type == DESCRIPTOR_ENDPOINT && size - at >= sizeof *endpoint
            && (endpoint->address & ENDPOINT_TO_HOST)
            && (endpoint->attributes & ENDPOINT_KIND) == ENDPOINT_POLLED)
            return endpoint;
    }
    return NULL;
}

// Goes through the interfaces in a configuration, and starts the ones that we know.
static bool start_interfaces(uint32_t path, const struct usb_device *device,
                             const struct device_descriptor *descriptor,
                             const uint8_t *descriptors, size_t size)
{
    bool found = false, works = true;
    for (size_t at = 0; at + 2 <= size && descriptors[at] >= 2; at += descriptors[at]) {
        const struct interface_descriptor *interface = (const void *)(descriptors + at);
        if (interface->type != DESCRIPTOR_INTERFACE || size - at < sizeof *interface)
            continue;
        const struct endpoint_descriptor *endpoint = find_endpoint(descriptors, size, at);
        if (!endpoint)
            continue;

        if (interface->class == CLASS_HUB && !found) {
            struct connection *hub = add_connection(HUB, path, device, descriptor);
            struct endpoint_descriptor copy = *endpoint; // exploring uses the same buffer
            found = true;
            works = explore_hub(hub);
            start_polling(hub, &copy);
            break;
        }
        if (interface->class != CLASS_KEYBOARDS_AND_SUCH || interface->subclass != SUBCLASS_BOOT
            || (interface->protocol != PROTOCOL_KEYBOARD && interface->protocol != PROTOCOL_MOUSE))
            continue;

        struct connection *connection =
            add_connection(interface->protocol == PROTOCOL_MOUSE ? MOUSE : KEYBOARD, path, device,
                           descriptor);
        connection->interface = interface->number;
        found = true;
        // Use the simple kind of reports, and only report changes. Some devices refuse one
        // or the other, but work anyway.
        usb_control(device, TO_INTERFACE, SET_PROTOCOL, 0, interface->number, NULL, 0);
        usb_control(device, TO_INTERFACE, SET_IDLE, 0, interface->number, NULL, 0);
        start_polling(connection, endpoint);
    }
    if (!found)
        add_connection(OTHER, path, device, descriptor);
    return works;
}

// Gets a device that has just been reset ready for use.
static bool explore_device(enum usb_speed speed, uint32_t path)
{
    struct usb_device device = {
        .speed = speed,
        .packet_size = 8, // always works, for the first 8 bytes
    };
    struct device_descriptor descriptor = { 0 };
    int result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR, DESCRIPTOR_DEVICE << 8, 0,
                             &descriptor, 8);
    if (result < 8) {
        report_failure("asking a device about itself", result);
        return false;
    }
    if (descriptor.packet_size >= 8)
        device.packet_size = descriptor.packet_size;

    // After a reset, every device answers to address 0. Move this one out of the way of
    // the next.
    uint8_t address = ++last_address;
    result = usb_control(&device, TO_DEVICE, SET_ADDRESS, address, 0, NULL, 0);
    if (result < 0) {
        report_failure("giving a device an address", result);
        return false;
    }
    thread_sleep_ms(20);
    device.address = address;

    result = usb_control(&device, FROM_DEVICE, GET_DESCRIPTOR, DESCRIPTOR_DEVICE << 8, 0,
                         &descriptor, sizeof descriptor);
    if (result < (int)sizeof descriptor) {
        report_failure("asking a device for its details", result);
        return false;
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
        return false;
    }
    size_t size = result;

    result = usb_control(&device, TO_DEVICE, SET_CONFIGURATION, header->number, 0, NULL, 0);
    if (result < 0) {
        report_failure("turning on a device", result);
        return false;
    }
    return start_interfaces(path, &device, &descriptor, configuration, size);
}

// What has changed

static bool is_in(const struct connection *connection, const struct connection *list,
                  unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        if (list[i].kind == connection->kind && list[i].path == connection->path
            && list[i].vendor == connection->vendor && list[i].product == connection->product)
            return true;
    }
    return false;
}

static void report_connection(const struct connection *c, bool is_connected)
{
    static const char *const kinds[] = { "hub", "keyboard", "mouse" };
    static const char *const speeds[] = {
        [USB_LOW_SPEED] = "low speed", [USB_FULL_SPEED] = "full speed",
        [USB_HIGH_SPEED] = "high speed",
    };
    if (c->kind == OTHER && is_connected)
        REPORT("%04x:%04x is not a keyboard or mouse", c->vendor, c->product);
    else if (c->kind == HUB && is_connected)
        REPORT("hub with %u ports, %s", c->ports, speeds[c->device.speed]);
    else if (is_connected)
        REPORT("%s connected (%04x:%04x, %s)", kinds[c->kind], c->vendor, c->product,
               speeds[c->device.speed]);
    else if (c->kind != OTHER)
        REPORT("%s disconnected", kinds[c->kind]);
}

static void stop_listening(void)
{
    is_listening = false; // from here on, usb_tick() does nothing
    for (unsigned i = 0; i < connection_count; i++) {
        if (connections[i].is_polled)
            usb_poll_stop(connections[i].poll);
        if (connections[i].kind == KEYBOARD)
            keyboard_release_all(&connections[i].keyboard);
    }
    connection_count = polls_used = 0;
    hub_has_news = false;
}

// Starts from the beginning, even if only one thing has changed. That is much simpler, and
// takes less than a second for each device. Returns false if something doesn't work.
static bool explore(void)
{
    static struct connection before[MAX_CONNECTIONS];
    unsigned count_before = connection_count;
    memcpy(before, connections, sizeof before);

    // Some devices don't get it right the first time.
    bool works = false;
    for (int attempt = 0; attempt < 3 && !works; attempt++) {
        enum usb_speed speed;
        stop_listening();
        last_address = 0;
        works = true;
        if (!usb_port_is_connected())
            break;
        works = usb_port_reset(&speed) && explore_device(speed, 0);
    }
    is_listening = true;

    for (unsigned i = 0; i < count_before; i++) {
        if (!is_in(&before[i], connections, connection_count))
            report_connection(&before[i], false);
    }
    for (unsigned i = 0; i < connection_count; i++) {
        if (!is_in(&connections[i], before, count_before))
            report_connection(&connections[i], true);
    }
    return works;
}

// Listening

static void handle_report(struct connection *connection, const uint8_t *report, int size)
{
    switch (connection->kind) {
    case HUB: // one bit for each port that something has happened to
        for (int i = 0; i < size; i++)
            hub_has_news = hub_has_news || report[i];
        break;
    case KEYBOARD:
        if (size >= KEYBOARD_REPORT_SIZE)
            keyboard_report(&connection->keyboard, report);
        break;
    case MOUSE:
        // The buttons, and how far it has moved: right, down, and often the wheel. That is
        // how mice have to answer when they are asked to keep it simple.
        if (size >= 3)
            input_mouse(report[0] & 7, (int8_t)report[1], (int8_t)report[2],
                        size >= 4 ? -(int8_t)report[3] : 0);
        break;
    case OTHER:
        break;
    }
}

void usb_tick(void)
{
    if (!is_listening)
        return;
    for (unsigned i = 0; i < connection_count; i++) {
        struct connection *connection = &connections[i];
        if (!connection->is_polled)
            continue;

        uint8_t report[USB_MAX_REPORT] = { 0 };
        int size = usb_poll(connection->poll, report);
        if (size >= 0) {
            connection->errors = 0;
            handle_report(connection, report, size);
        } else if (size != -EAGAIN) { // which only means that there is no answer yet
            connection->errors += size == -ETIMEDOUT ? TIMEOUT_COUNT : 1;
            keyboard_release_all(&connection->keyboard);
        }
        keyboard_tick(&connection->keyboard);
    }
}

static bool all_answer(void)
{
    for (unsigned i = 0; i < connection_count; i++) {
        if (connections[i].errors >= MAX_ERRORS)
            return false;
    }
    return true;
}

static bool available;
static bool everything_works = true;

void usb_init(void)
{
    available = usb_controller_init();
    if (!available) {
        REPORT("the controller doesn't respond");
        return;
    }

    for (int i = 0; i < 50 && !usb_port_is_connected(); i++)
        thread_sleep_ms(10);
    if (usb_port_is_connected())
        everything_works = explore();
    else
        REPORT("nothing is plugged in");
}

#define CHECK_MS     100
#define TRY_AGAIN_MS 2000 // if something didn't work

// Runs as a process of its own, because it has to wait a lot.
static void watch(void)
{
    starting = false;
    bool was_plugged_in = usb_port_is_connected();
    int try_again_in = TRY_AGAIN_MS;

    for (;;) {
        thread_sleep_ms(CHECK_MS);
        for (unsigned i = 0; i < connection_count; i++) {
            if (connections[i].kind == KEYBOARD)
                keyboard_update_lights(&connections[i].keyboard, &connections[i].device,
                                       connections[i].interface);
        }

        bool plugged_in = usb_port_is_connected();
        bool has_changed = plugged_in != was_plugged_in || hub_has_news;
        was_plugged_in = plugged_in;
        if (try_again_in > 0)
            try_again_in -= CHECK_MS;
        if (!has_changed && ((everything_works && all_answer()) || try_again_in > 0))
            continue;

        quiet = !has_changed; // the second time, there is nothing new to say
        everything_works = explore();
        try_again_in = TRY_AGAIN_MS;
    }
}

void usb_start_watching(void)
{
    if (available)
        process_start_kernel("usb", watch);
}
