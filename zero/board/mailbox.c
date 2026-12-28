#include "board/mailbox.h"

#include "board/mmio.h"
#include "hal.h"

#define MAILBOX_BASE      (PERIPHERAL_BASE + 0xB880)
#define MAILBOX_READ      (MAILBOX_BASE + 0x00) // from the firmware
#define MAILBOX_READ_STA  (MAILBOX_BASE + 0x18)
#define MAILBOX_WRITE     (MAILBOX_BASE + 0x20) // to the firmware
#define MAILBOX_WRITE_STA (MAILBOX_BASE + 0x38)

#define STATUS_FULL  (1u << 31)
#define STATUS_EMPTY (1u << 30)

#define PROPERTY_CHANNEL 8
#define RESULT_OK        0x80000000u
#define TIMEOUT_US       1000000

// The GPU sees our memory at this offset (the view that shares its L2 cache with
// the CPU).
#define GPU_VIEW_OF_RAM 0x40000000u

static bool wait_until_clear(uint32_t status_register, uint32_t flag)
{
    uint64_t start = timer_us();
    while (mmio_read(status_register) & flag) {
        if (timer_us() - start > TIMEOUT_US)
            return false;
    }
    return true;
}

bool mailbox_call(volatile uint32_t *message)
{
    // The low 4 bits of the address are always 0, so they carry the channel.
    uint32_t request = GPU_VIEW_OF_RAM | (uint32_t)message | PROPERTY_CHANNEL;

    cache_flush(message, message[0]); // so the GPU sees what we wrote
    if (!wait_until_clear(MAILBOX_WRITE_STA, STATUS_FULL))
        return false;
    mmio_write(MAILBOX_WRITE, request);

    do { // skip any replies that aren't to this request
        if (!wait_until_clear(MAILBOX_READ_STA, STATUS_EMPTY))
            return false;
    } while (mmio_read(MAILBOX_READ) != request);

    cache_flush(message, message[0]); // so we see what the GPU wrote
    return message[1] == RESULT_OK;
}
