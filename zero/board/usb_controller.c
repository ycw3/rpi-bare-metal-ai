// The USB controller, a DesignWare OTG core. On the Zero W, its port is the micro-USB
// socket marked "USB".
//
// The controller does the work in "channels". Each one is given a place in memory, how
// much to transfer, and which device to talk to, and does the rest by itself.
//
// Everything here runs at "full speed" (12 Mbit/s) or "low speed" (1.5 Mbit/s), never at
// "high speed" (480 Mbit/s). That is plenty for a keyboard or mouse, and it avoids the
// hardest part of USB: at high speed, talking to a slow device behind a hub takes a special
// protocol with tight timing.

#include "arch/cache.h"
#include "board/mailbox.h"
#include "board/mmio.h"
#include "hal.h"
#include "kerrno.h"
#include "kstring.h"
#include "process.h"
#include "usb.h"

#define USB_BASE         (PERIPHERAL_BASE + 0x980000)
#define USB_BUS_CONFIG   (USB_BASE + 0x008)
#define USB_CORE_CONFIG  (USB_BASE + 0x00C)
#define USB_RESET        (USB_BASE + 0x010)
#define USB_CORE_STATUS  (USB_BASE + 0x014)
#define USB_RX_FIFO      (USB_BASE + 0x024) // size
#define USB_TX_FIFO      (USB_BASE + 0x028) // start and size
#define USB_ID           (USB_BASE + 0x040)
#define USB_POLL_FIFO    (USB_BASE + 0x100) // start and size
#define USB_HOST_CONFIG  (USB_BASE + 0x400)
#define USB_FRAME_LENGTH (USB_BASE + 0x404)
#define USB_FRAME_NUMBER (USB_BASE + 0x408)
#define USB_PORT         (USB_BASE + 0x440)
#define USB_POWER        (USB_BASE + 0xE00)

#define CHANNEL(n)         (USB_BASE + 0x500 + (n) * 0x20)
#define CHANNEL_TARGET(n)    (CHANNEL(n) + 0x00) // who to talk to; also starts it
#define CHANNEL_SPLIT(n)     (CHANNEL(n) + 0x04)
#define CHANNEL_EVENTS(n)    (CHANNEL(n) + 0x08) // what happened; writing 1 clears a bit
#define CHANNEL_INTERRUPT(n) (CHANNEL(n) + 0x0C)
#define CHANNEL_SIZE(n)      (CHANNEL(n) + 0x10)
#define CHANNEL_ADDRESS(n)   (CHANNEL(n) + 0x14)

#define BUS_WAIT_FOR_WRITES (1u << 4)
#define BUS_USE_DMA         (1u << 5) // let it access memory by itself

#define CORE_PHY_16_BIT     (1u << 3)
#define CORE_PHY_ULPI       (1u << 4)
#define CORE_OTG_FEATURES   (3u << 8) // for switching between host and device
#define CORE_ULPI_SETTINGS  (1u << 17 | 1u << 19 | 1u << 20)
#define CORE_LINE_PULSING   (1u << 22)
#define CORE_FORCE_HOST     (1u << 29)
#define CORE_FORCE_DEVICE   (1u << 30)

#define RESET_CORE         (1u << 0)
#define RESET_RX_FIFO      (1u << 4)
#define RESET_ALL_TX_FIFOS (1u << 5 | 0x10u << 6)
#define RESET_BUS_IDLE     (1u << 31)

#define STATUS_IS_HOST (1u << 0)

#define HOST_FULL_SPEED_ONLY (1u << 2)

#define PORT_CONNECTED (1u << 0)
#define PORT_ENABLED   (1u << 2)
#define PORT_RESET     (1u << 8)
#define PORT_POWER     (1u << 12)
#define PORT_SPEED(value) ((value) >> 17 & 3)
// Writing 1 to these changes them, so they have to be 0 when changing something else.
#define PORT_WRITE_1_BITS (1u << 1 | PORT_ENABLED | 1u << 3 | 1u << 5)

#define TARGET_IN         (1u << 15)
#define TARGET_LOW_SPEED  (1u << 17)
#define TARGET_POLLED     (3u << 18) // an "interrupt" endpoint, in USB's words
#define TARGET_ONE_PACKET (1u << 20) // per frame
#define TARGET_ODD_FRAME  (1u << 29)
#define TARGET_STOP       (1u << 30)
#define TARGET_START      (1u << 31)

#define EVENT_DONE        (1u << 0)
#define EVENT_HALTED      (1u << 1) // the channel has stopped, for whatever reason
#define EVENT_REFUSED     (1u << 3) // "stall"
#define EVENT_NOTHING     (1u << 4) // "NAK": nothing to say at the moment
#define EVENT_WRONG_LABEL (1u << 10) // see below
#define EVENT_ERRORS      (1u << 2 | EVENT_REFUSED | 1u << 7 | 1u << 8 | EVENT_WRONG_LABEL)

// Every packet has a label. For data it alternates between two, so that the receiver
// can tell a new packet from a repeated one.
#define LABEL_DATA_0 0u
#define LABEL_DATA_1 2u
#define LABEL_SETUP  3u

#define CONTROL_CHANNEL 0
#define POLL_CHANNEL(poll) (1 + (poll)) // there are 8 channels in total

#define TIMEOUT_US 1000000

#define TAG_SET_POWER_STATE 0x00028001
#define DEVICE_USB 3
#define POWER_ON   1u
#define POWER_WAIT 2u

#define ID_MASK  0xFFFFF000u
#define ID_VALUE 0x4F542000u // "OT2", and then the version

// Changes only some bits of a register.
static void change(uint32_t address, uint32_t clear, uint32_t set)
{
    mmio_write(address, (mmio_read(address) & ~clear) | set);
}

static void change_port(uint32_t clear, uint32_t set)
{
    change(USB_PORT, PORT_WRITE_1_BITS | clear, set);
}

static bool turn_on_power(void)
{
    static volatile struct MAILBOX_MESSAGE {
        uint32_t size, result;
        struct tag2 power;
        uint32_t end;
    } message = {
        .size = sizeof message,
        .power = TAG2(TAG_SET_POWER_STATE, DEVICE_USB, POWER_ON | POWER_WAIT),
    };
    return mailbox_call(&message.size) && (message.power.values[1] & POWER_ON);
}

static bool reset(uint32_t what)
{
    mmio_write(USB_RESET, what);
    return mmio_wait(USB_RESET, what & (RESET_CORE | RESET_RX_FIFO | 1u << 5), 0, TIMEOUT_US);
}

bool usb_controller_init(void)
{
    if (!turn_on_power() || (mmio_read(USB_ID) & ID_MASK) != ID_VALUE)
        return false;

    // Reset it, and select the kind of transceiver that this chip has.
    mmio_write(USB_BUS_CONFIG, 0); // no interrupts: we look at the results ourselves
    change(USB_CORE_CONFIG, CORE_ULPI_SETTINGS | CORE_LINE_PULSING, 0);
    if (!mmio_wait(USB_RESET, RESET_BUS_IDLE, RESET_BUS_IDLE, TIMEOUT_US) || !reset(RESET_CORE))
        return false;
    thread_sleep_ms(100);

    // The same port can also make the Pi act as a device that is plugged into another
    // computer. The plug of the adapter normally decides, but we only want to be the
    // host.
    change(USB_CORE_CONFIG,
           CORE_PHY_16_BIT | CORE_PHY_ULPI | CORE_OTG_FEATURES | CORE_FORCE_DEVICE,
           CORE_FORCE_HOST);
    if (!mmio_wait(USB_CORE_STATUS, STATUS_IS_HOST, STATUS_IS_HOST, TIMEOUT_US))
        return false;
    thread_sleep_ms(50);

    mmio_write(USB_BUS_CONFIG, BUS_USE_DMA | BUS_WAIT_FOR_WRITES);
    mmio_write(USB_POWER, 0); // don't save power by stopping the clock
    mmio_write(USB_HOST_CONFIG, HOST_FULL_SPEED_ONLY);

    // Divide the controller's own memory between receiving and the two kinds of
    // sending. The unit is 4 bytes.
    mmio_write(USB_RX_FIFO, 1024);
    mmio_write(USB_TX_FIFO, 1024 << 16 | 1024);
    mmio_write(USB_POLL_FIFO, 1024 << 16 | 2048);
    if (!reset(RESET_ALL_TX_FIFOS) || !reset(RESET_RX_FIFO))
        return false;

    change_port(0, PORT_POWER);
    return true;
}

bool usb_port_is_connected(void)
{
    return mmio_read(USB_PORT) & PORT_CONNECTED;
}

bool usb_port_reset(enum usb_speed *speed)
{
    thread_sleep_ms(100); // plugging in isn't instant: let the contacts settle
    change_port(0, PORT_RESET);
    thread_sleep_ms(60);
    change_port(PORT_RESET, 0);
    thread_sleep_ms(30); // it has this long to recover

    uint32_t port = mmio_read(USB_PORT);
    if (!(port & PORT_ENABLED))
        return false;
    *speed = PORT_SPEED(port);

    // USB time is divided into frames of 1 ms, or 1/8 ms at high speed, which we only
    // get to see in QEMU. This is their length in ticks of a 60 MHz clock.
    mmio_write(USB_FRAME_LENGTH, *speed == USB_HIGH_SPEED ? 7500 - 1 : 60000 - 1);
    return true;
}

// Sets a channel going. The buffer has to be in cache lines of its own.
static void start_channel(unsigned channel, const struct usb_device *device, uint32_t target,
                          size_t packet_size, uint32_t label, void *buffer, size_t size)
{
    size_t packets = size == 0 ? 1 : (size + packet_size - 1) / packet_size;

    cache_flush(buffer, size);
    mmio_write(CHANNEL_EVENTS(channel), 0xFFFFFFFF);
    mmio_write(CHANNEL_INTERRUPT(channel), 0);
    mmio_write(CHANNEL_SPLIT(channel), 0);
    mmio_write(CHANNEL_SIZE(channel), label << 29 | packets << 19 | size);
    mmio_write(CHANNEL_ADDRESS(channel), GPU_VIEW_OF_RAM | (uintptr_t)buffer);

    target |= packet_size | TARGET_ONE_PACKET | (uint32_t)device->address << 22;
    if (device->speed == USB_LOW_SPEED)
        target |= TARGET_LOW_SPEED;
    // Polled transfers have to say whether they are for an odd or an even frame. Pick
    // the next one.
    if ((target & TARGET_POLLED) && !(mmio_read(USB_FRAME_NUMBER) & 1))
        target |= TARGET_ODD_FRAME;
    mmio_write(CHANNEL_TARGET(channel), target | TARGET_START);
}

static void stop_channel(unsigned channel)
{
    uint32_t target = mmio_read(CHANNEL_TARGET(channel));
    if (target & TARGET_START) {
        mmio_write(CHANNEL_TARGET(channel), target | TARGET_STOP);
        mmio_wait(CHANNEL_EVENTS(channel), EVENT_HALTED, EVENT_HALTED, 2000);
    }
}

// Control transfers

static uint32_t last_events;

uint32_t usb_last_events(void)
{
    return last_events;
}

static uint8_t control_buffer[USB_MAX_DATA] __attribute__((aligned(CACHE_LINE)));

// Runs one stage of a control transfer and waits for it. Returns how many bytes were
// transferred, or a negative error number.
static int run_stage(const struct usb_device *device, bool in, uint32_t label, size_t size)
{
    // When receiving, there has to be room for whole packets.
    size_t room = size;
    if (in)
        room = (size + device->packet_size - 1) / device->packet_size * device->packet_size;
    start_channel(CONTROL_CHANNEL, device, in ? TARGET_IN : 0, device->packet_size, label,
                  control_buffer, room);

    // Most answers come within a millisecond or two. After that, let other processes run
    // in between. The controller itself repeats the question if the device isn't ready.
    uint64_t start = timer_us();
    uint32_t events;
    while (!((events = mmio_read(CHANNEL_EVENTS(CONTROL_CHANNEL))) & EVENT_HALTED)) {
        uint64_t waited = timer_us() - start;
        if (waited > TIMEOUT_US) {
            last_events = events;
            stop_channel(CONTROL_CHANNEL);
            return -ETIMEDOUT;
        }
        if (waited > 3000)
            thread_sleep_ms(1);
    }

    if (events & EVENT_DONE) {
        cache_flush(control_buffer, room);
        return room - (mmio_read(CHANNEL_SIZE(CONTROL_CHANNEL)) & 0x7FFFF);
    }
    last_events = events;
    return events & EVENT_REFUSED ? -EPIPE : -EIO;
}

// The request itself, as it is sent to the device.
struct setup_packet {
    uint8_t type, request;
    uint16_t value, index, size;
};

static int try_control(const struct usb_device *device, const struct setup_packet *setup,
                       void *data)
{
    bool in = setup->type & 0x80;

    memcpy(control_buffer, setup, sizeof *setup);
    int result = run_stage(device, false, LABEL_SETUP, sizeof *setup);
    if (result < 0)
        return result;

    int count = 0;
    if (setup->size > 0) {
        if (!in)
            memcpy(control_buffer, data, setup->size);
        count = run_stage(device, in, LABEL_DATA_1, setup->size);
        if (count < 0)
            return count;
        if (count > setup->size)
            count = setup->size;
        if (in)
            memcpy(data, control_buffer, count);
    }

    // An empty packet in the other direction confirms that everything arrived.
    result = run_stage(device, setup->size == 0 || !in, LABEL_DATA_1, 0);
    return result < 0 ? result : count;
}

int usb_control(const struct usb_device *device, uint8_t type, uint8_t request,
                uint16_t value, uint16_t index, void *data, size_t size)
{
    if (size > USB_MAX_DATA)
        size = USB_MAX_DATA;
    struct setup_packet setup = { type, request, value, index, size };

    int result = -EIO;
    for (int attempt = 0; attempt < 3 && result == -EIO; attempt++) {
        if (attempt > 0)
            thread_sleep_ms(10);
        result = try_control(device, &setup, data);
    }
    return result;
}

// Polling

static struct poll {
    bool active;  // there is a device to ask
    bool started; // a question is on its way
    int waiting;  // for how many calls
    struct usb_device device;
    uint8_t endpoint;
    size_t packet_size;
    uint32_t label; // of the next packet
} polls[USB_POLLS];

static uint8_t poll_buffers[USB_POLLS][USB_MAX_REPORT] __attribute__((aligned(CACHE_LINE)));

#define POLL_TIMEOUT 20 // calls

static void ask(unsigned number)
{
    struct poll *poll = &polls[number];
    start_channel(POLL_CHANNEL(number), &poll->device,
                  TARGET_IN | TARGET_POLLED | (uint32_t)poll->endpoint << 11,
                  poll->packet_size, poll->label, poll_buffers[number], poll->packet_size);
    poll->started = true;
    poll->waiting = 0;
}

void usb_poll_start(unsigned number, const struct usb_device *device, uint8_t endpoint,
                    size_t packet_size)
{
    polls[number] = (struct poll){
        .device = *device,
        .endpoint = endpoint,
        .packet_size = packet_size < USB_MAX_REPORT ? packet_size : USB_MAX_REPORT,
        .label = LABEL_DATA_0,
        .active = true,
    };
}

void usb_poll_stop(unsigned number)
{
    if (polls[number].active)
        stop_channel(POLL_CHANNEL(number));
    polls[number].active = false;
}

int usb_poll(unsigned number, uint8_t report[USB_MAX_REPORT])
{
    struct poll *poll = &polls[number];
    unsigned channel = POLL_CHANNEL(number);
    if (!poll->active)
        return -EAGAIN;
    if (!poll->started) {
        ask(number);
        return -EAGAIN;
    }

    uint32_t events = mmio_read(CHANNEL_EVENTS(channel));
    if (!(events & EVENT_HALTED)) {
        if (++poll->waiting < POLL_TIMEOUT)
            return -EAGAIN;
        stop_channel(channel);
        ask(number);
        return -ETIMEDOUT;
    }

    // Without any of these, the controller gave up because it was too late for the frame
    // that the question was meant for. That's normal now and then.
    int result = events & EVENT_ERRORS ? -EIO : events & EVENT_NOTHING ? 0 : -EAGAIN;
    if (events & EVENT_WRONG_LABEL)
        poll->label = poll->label == LABEL_DATA_0 ? LABEL_DATA_1 : LABEL_DATA_0;
    if (events & EVENT_DONE) {
        uint32_t size = mmio_read(CHANNEL_SIZE(channel));
        poll->label = size >> 29 & 3; // the controller has already moved on to the next
        cache_flush(poll_buffers[number], USB_MAX_REPORT);
        result = poll->packet_size - (size & 0x7FFFF);
        memcpy(report, poll_buffers[number], result);
    }
    ask(number);
    return result;
}
