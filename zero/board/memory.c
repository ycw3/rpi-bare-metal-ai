#include "board/mailbox.h"
#include "hal.h"

#define TAG_GET_ARM_MEMORY 0x00010005

#define FALLBACK_SIZE (128u << 20) // less than any Pi has

uintptr_t memory_size(void)
{
    static volatile struct MAILBOX_MESSAGE {
        uint32_t size, result;
        struct tag2 memory; // out: start address (always 0), size in bytes
        uint32_t end;
    } message = {
        .size = sizeof message,
        .memory = TAG2(TAG_GET_ARM_MEMORY, 0, 0),
    };

    if (mailbox_call(&message.size) && message.memory.values[1])
        return message.memory.values[1];
    return FALLBACK_SIZE;
}
