#include "board/interrupts.h"

#include "board/mmio.h"
#include "hal.h"

#define INTERRUPT_BASE (PERIPHERAL_BASE + 0xB200)
#define PENDING_1      (INTERRUPT_BASE + 0x04) // 32 interrupts per register
#define ENABLE_1       (INTERRUPT_BASE + 0x10)

#define INTERRUPT_COUNT 64

static void (*handlers[INTERRUPT_COUNT])(void);

void interrupt_enable(unsigned number, void (*handler)(void))
{
    handlers[number] = handler;
    mmio_write(ENABLE_1 + (number / 32) * 4, 1u << (number % 32));
}

void interrupts_dispatch(void)
{
    for (unsigned group = 0; group < INTERRUPT_COUNT / 32; group++) {
        uint32_t pending = mmio_read(PENDING_1 + group * 4);
        for (unsigned bit = 0; bit < 32; bit++) {
            // Some of these belong to the GPU, so skip any we didn't enable.
            if ((pending & (1u << bit)) && handlers[group * 32 + bit])
                handlers[group * 32 + bit]();
        }
    }
}
