// The SD card, through the chip's EMMC controller. It follows the SD Host Controller
// specification, with a few quirks of its own.
//
// This is a simple driver: it transfers one block at a time over one data wire, and
// waits for each step to finish. That reaches roughly 1 to 2 MB per second.

#include "arch/cpu.h"
#include "board/gpio.h"
#include "board/mailbox.h"
#include "board/mmio.h"
#include "hal.h"
#include "kstring.h"

#define EMMC_BASE      (PERIPHERAL_BASE + 0x300000)
#define EMMC_BLOCKS    (EMMC_BASE + 0x04) // block size, and how many
#define EMMC_ARGUMENT  (EMMC_BASE + 0x08)
#define EMMC_COMMAND   (EMMC_BASE + 0x0C) // writing this sends the command
#define EMMC_RESPONSE  (EMMC_BASE + 0x10)
#define EMMC_DATA      (EMMC_BASE + 0x20)
#define EMMC_STATUS    (EMMC_BASE + 0x24)
#define EMMC_CONTROL_1 (EMMC_BASE + 0x2C)
#define EMMC_EVENTS    (EMMC_BASE + 0x30) // what has happened; writing 1 clears a bit
#define EMMC_EVENT_ON  (EMMC_BASE + 0x34) // which events to report there
#define EMMC_INTERRUPT (EMMC_BASE + 0x38) // which events interrupt the CPU
#define EMMC_CONTROL_2 (EMMC_BASE + 0x3C)

#define STATUS_COMMAND_BUSY (1u << 0)
#define STATUS_DATA_BUSY    (1u << 1)

#define CONTROL_CLOCK_ON      (1u << 0)  // the controller's own clock
#define CONTROL_CLOCK_STABLE  (1u << 1)
#define CONTROL_CARD_CLOCK_ON (1u << 2)  // the clock wire to the card
#define CONTROL_DIVIDER_MASK  0xFFE0u
#define CONTROL_DATA_TIMEOUT  (11u << 16)
#define CONTROL_RESET_ALL     (1u << 24)
#define CONTROL_RESET_COMMAND (1u << 25)
#define CONTROL_RESET_DATA    (1u << 26)

#define EVENT_COMMAND_DONE  (1u << 0)
#define EVENT_TRANSFER_DONE (1u << 1)
#define EVENT_WRITE_READY   (1u << 4)
#define EVENT_READ_READY    (1u << 5)
#define EVENT_CARD          (1u << 8)
#define EVENT_ERROR         0xFFFF8000u

// Commands: the number, what kind of response to expect, and what to check in it.
#define COMMAND(number)  ((number) << 24)
#define RESPONSE_136     (1u << 16)
#define RESPONSE_48      (2u << 16)
#define RESPONSE_48_BUSY (3u << 16) // the card holds a data wire low while it's busy
#define CHECK_CRC        (1u << 19)
#define CHECK_NUMBER     (1u << 20)
#define RESPONSE_NORMAL  (RESPONSE_48 | CHECK_CRC | CHECK_NUMBER)
#define WITH_DATA        (1u << 21)
#define DATA_FROM_CARD   (1u << 4)

#define GO_IDLE         COMMAND(0u)
#define SEND_CARD_ID    (COMMAND(2u) | RESPONSE_136 | CHECK_CRC)
#define SEND_ADDRESS    (COMMAND(3u) | RESPONSE_NORMAL)
#define SELECT_CARD     (COMMAND(7u) | RESPONSE_48_BUSY | CHECK_CRC | CHECK_NUMBER)
#define CHECK_VOLTAGE   (COMMAND(8u) | RESPONSE_NORMAL)
#define SET_BLOCK_SIZE  (COMMAND(16u) | RESPONSE_NORMAL)
#define READ_BLOCK      (COMMAND(17u) | RESPONSE_NORMAL | WITH_DATA | DATA_FROM_CARD)
#define WRITE_BLOCK     (COMMAND(24u) | RESPONSE_NORMAL | WITH_DATA)
#define APP_COMMAND     (COMMAND(55u) | RESPONSE_NORMAL) // the next one is an "app" command
#define APP_START       (COMMAND(41u) | RESPONSE_48)

#define SLOW_CLOCK_HZ 400000   // the fastest that is allowed while setting up
#define FAST_CLOCK_HZ 25000000 // every card can do this

#define TIMEOUT_US 1000000

#define TAG_GET_CLOCK_RATE  0x00030002
#define TAG_SET_POWER_STATE 0x00028001
#define CLOCK_EMMC   1
#define DEVICE_SD    0
#define POWER_ON     1u
#define POWER_WAIT   2u
#define FALLBACK_CLOCK_HZ 250000000

static bool slow_clock;
static bool counts_in_blocks; // newer cards take block numbers, older ones bytes
static uint32_t card_address;

// The controller loses a write if another one follows within two ticks of the card's
// clock. That only matters while that clock is slow.
static void emmc_write(uint32_t address, uint32_t value)
{
    mmio_write(address, value);
    if (slow_clock)
        delay_us(10);
}

static bool wait_for(uint32_t address, uint32_t mask, uint32_t expected)
{
    uint64_t start = timer_us();
    while ((mmio_read(address) & mask) != expected) {
        if (timer_us() - start > TIMEOUT_US)
            return false;
    }
    return true;
}

// Waits for an event and clears it. Returns false for an error or if it takes too
// long.
static bool wait_for_event(uint32_t event)
{
    uint64_t start = timer_us();
    uint32_t events;
    do {
        events = mmio_read(EMMC_EVENTS);
        if ((events & EVENT_ERROR) || timer_us() - start > TIMEOUT_US)
            return false;
    } while (!(events & event));
    emmc_write(EMMC_EVENTS, event);
    return true;
}

// After an error, the controller is stuck until these parts of it are reset.
static void recover(void)
{
    uint32_t reset = CONTROL_RESET_COMMAND | CONTROL_RESET_DATA;
    emmc_write(EMMC_CONTROL_1, mmio_read(EMMC_CONTROL_1) | reset);
    wait_for(EMMC_CONTROL_1, reset, 0);
    emmc_write(EMMC_EVENTS, 0xFFFFFFFF);
}

static bool send_command(uint32_t command, uint32_t argument)
{
    uint32_t busy = STATUS_COMMAND_BUSY;
    if ((command & WITH_DATA) || (command & RESPONSE_48_BUSY) == RESPONSE_48_BUSY)
        busy |= STATUS_DATA_BUSY;

    if (wait_for(EMMC_STATUS, busy, 0)) {
        emmc_write(EMMC_EVENTS, 0xFFFFFFFF);
        emmc_write(EMMC_ARGUMENT, argument);
        emmc_write(EMMC_COMMAND, command);
        if (wait_for_event(EVENT_COMMAND_DONE))
            return true;
    }
    recover();
    return false;
}

static bool send_app_command(uint32_t command, uint32_t argument)
{
    return send_command(APP_COMMAND, card_address) && send_command(command, argument);
}

static uint32_t base_clock_hz(void)
{
    static volatile struct MAILBOX_MESSAGE {
        uint32_t size, result;
        struct tag2 clock; // in: which clock; out: the same, and its rate
        uint32_t end;
    } message;
    message.size = sizeof message;
    message.result = 0;
    message.clock = (struct tag2)TAG2(TAG_GET_CLOCK_RATE, CLOCK_EMMC, 0);
    if (mailbox_call(&message.size) && message.clock.values[1])
        return message.clock.values[1];
    return FALLBACK_CLOCK_HZ;
}

static void turn_on_power(void)
{
    static volatile struct MAILBOX_MESSAGE {
        uint32_t size, result;
        struct tag2 power;
        uint32_t end;
    } message;
    message.size = sizeof message;
    message.result = 0;
    message.power = (struct tag2)TAG2(TAG_SET_POWER_STATE, DEVICE_SD, POWER_ON | POWER_WAIT);
    mailbox_call(&message.size); // if it fails, talking to the card will too
}

// Sets the card's clock to the highest speed that isn't above this one.
static bool set_clock(uint32_t target_hz)
{
    // The card's clock is the base clock divided by twice this number, or not divided
    // at all if it's 0. Only powers of two work.
    uint32_t base = base_clock_hz();
    uint32_t divider = 0;
    if (base > target_hz)
        divider = 1;
    while (divider && divider < 512 && base / (2 * divider) > target_hz)
        divider *= 2;

    // The clock has to be off while it changes.
    uint32_t control = mmio_read(EMMC_CONTROL_1);
    control &= ~(CONTROL_CARD_CLOCK_ON | CONTROL_DIVIDER_MASK);
    emmc_write(EMMC_CONTROL_1, control);
    delay_us(2000);

    control |= (divider & 0xFF) << 8 | (divider >> 8 & 3) << 6 | CONTROL_CLOCK_ON;
    emmc_write(EMMC_CONTROL_1, control);
    if (!wait_for(EMMC_CONTROL_1, CONTROL_CLOCK_STABLE, CONTROL_CLOCK_STABLE))
        return false;
    delay_us(2000);

    emmc_write(EMMC_CONTROL_1, control | CONTROL_CARD_CLOCK_ON);
    delay_us(2000);
    slow_clock = target_hz <= SLOW_CLOCK_HZ;
    return true;
}

static bool reset_controller(void)
{
    // The Zero W can connect this controller to its Wi-Fi chip, on GPIO 34 to 39, or
    // to the card, on GPIO 48 to 53.
    for (unsigned pin = 34; pin <= 39; pin++)
        gpio_set_function(pin, GPIO_INPUT);
    for (unsigned pin = 48; pin <= 53; pin++) {
        gpio_set_pull(pin, pin == 48 ? GPIO_PULL_NONE : GPIO_PULL_UP); // 48 is the clock
        gpio_set_function(pin, GPIO_ALT3);
    }

    turn_on_power();
    slow_clock = true;
    emmc_write(EMMC_CONTROL_1, CONTROL_RESET_ALL);
    if (!wait_for(EMMC_CONTROL_1, CONTROL_RESET_ALL, 0))
        return false;
    emmc_write(EMMC_CONTROL_2, 0);
    emmc_write(EMMC_CONTROL_1, CONTROL_DATA_TIMEOUT);

    if (!set_clock(SLOW_CLOCK_HZ))
        return false;
    emmc_write(EMMC_INTERRUPT, 0);
    emmc_write(EMMC_EVENTS, 0xFFFFFFFF);
    emmc_write(EMMC_EVENT_ON, 0xFFFFFFFF & ~EVENT_CARD);
    delay_us(2000);
    return true;
}

// Waits until the card has started up. This can take up to a second.
static bool start_card(bool version_2)
{
    // "I can handle cards that count in blocks", and "I supply 3.3 V".
    uint32_t request = (version_2 ? 1u << 30 : 0) | 0x00FF8000;
    uint64_t start = timer_us();
    for (;;) {
        if (!send_app_command(APP_START, request))
            return false;
        uint32_t response = mmio_read(EMMC_RESPONSE);
        if (response & (1u << 31)) { // ready
            counts_in_blocks = response & (1u << 30);
            return true;
        }
        if (timer_us() - start > 2 * TIMEOUT_US)
            return false;
        delay_us(10000);
    }
}

bool sdcard_init(void)
{
    card_address = 0;
    if (!reset_controller() || !send_command(GO_IDLE, 0))
        return false;

    // Only version 2 cards know this command. They answer with the same number.
    bool version_2 = send_command(CHECK_VOLTAGE, 0x1AA)
                  && (mmio_read(EMMC_RESPONSE) & 0xFFF) == 0x1AA;

    if (!start_card(version_2) || !send_command(SEND_CARD_ID, 0)
        || !send_command(SEND_ADDRESS, 0))
        return false;
    card_address = mmio_read(EMMC_RESPONSE) & 0xFFFF0000;

    return set_clock(FAST_CLOCK_HZ) && send_command(SELECT_CARD, card_address)
        && send_command(SET_BLOCK_SIZE, SDCARD_BLOCK_SIZE);
}

static bool start_transfer(uint32_t command, uint32_t block)
{
    emmc_write(EMMC_BLOCKS, 1u << 16 | SDCARD_BLOCK_SIZE);
    return send_command(command, counts_in_blocks ? block : block * SDCARD_BLOCK_SIZE);
}

// The buffer may start at any address, so the words go through a variable.

bool sdcard_read(uint32_t block, void *buffer)
{
    if (!start_transfer(READ_BLOCK, block))
        return false;
    if (!wait_for_event(EVENT_READ_READY)) {
        recover();
        return false;
    }
    for (size_t i = 0; i < SDCARD_BLOCK_SIZE; i += sizeof(uint32_t)) {
        uint32_t word = mmio_read(EMMC_DATA);
        memcpy((uint8_t *)buffer + i, &word, sizeof word);
    }
    if (!wait_for_event(EVENT_TRANSFER_DONE)) {
        recover();
        return false;
    }
    return true;
}

bool sdcard_write(uint32_t block, const void *buffer)
{
    if (!start_transfer(WRITE_BLOCK, block))
        return false;
    if (!wait_for_event(EVENT_WRITE_READY)) {
        recover();
        return false;
    }
    for (size_t i = 0; i < SDCARD_BLOCK_SIZE; i += sizeof(uint32_t)) {
        uint32_t word;
        memcpy(&word, (const uint8_t *)buffer + i, sizeof word);
        mmio_write(EMMC_DATA, word);
    }
    if (!wait_for_event(EVENT_TRANSFER_DONE)) {
        recover();
        return false;
    }
    return true;
}
