// The hardware random number generator, which turns electrical noise into numbers. The
// datasheet doesn't mention it. This follows Linux's driver, bcm2835-rng.c.

#include "board/mmio.h"
#include "hal.h"

#define RANDOM_BASE    (PERIPHERAL_BASE + 0x104000)
#define RANDOM_CONTROL (RANDOM_BASE + 0x00)
#define RANDOM_STATUS  (RANDOM_BASE + 0x04) // the top 8 bits: how many numbers are ready
#define RANDOM_NUMBER  (RANDOM_BASE + 0x08)

#define CONTROL_ON 1

// The first numbers after it is turned on are less random, so it throws away this many.
#define WARM_UP_COUNT 0x40000

void random_init(void)
{
    mmio_write(RANDOM_STATUS, WARM_UP_COUNT);
    mmio_write(RANDOM_CONTROL, CONTROL_ON);
}

bool random_get(uint32_t *number)
{
    if (mmio_read(RANDOM_STATUS) >> 24 == 0)
        return false;
    *number = mmio_read(RANDOM_NUMBER);
    return true;
}
