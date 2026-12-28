#include "board/mailbox.h"

#include "board/mmio.h"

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

bool mailbox_call(volatile uint32_t *message)
{
    // The low 4 bits of the address are always 0, so they carry the channel.
    uint32_t request = GPU_VIEW_OF_RAM | (uint32_t)message | PROPERTY_CHANNEL;

    cache_flush(message, message[0]); // so the GPU sees what we wrote
    if (!mmio_wait(MAILBOX_WRITE_STA, STATUS_FULL, 0, TIMEOUT_US))
        return false;
    mmio_write(MAILBOX_WRITE, request);

    do { // skip any replies that aren't to this request
        if (!mmio_wait(MAILBOX_READ_STA, STATUS_EMPTY, 0, TIMEOUT_US))
            return false;
    } while (mmio_read(MAILBOX_READ) != request);

    cache_flush(message, message[0]); // so we see what the GPU wrote
    return message[1] == RESULT_OK;
}
