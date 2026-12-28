// The BCM2835 system timer: a 64-bit counter that ticks once per microsecond.

#include "board/mmio.h"
#include "hal.h"

#define TIMER_CLO (PERIPHERAL_BASE + 0x3004) // low 32 bits
#define TIMER_CHI (PERIPHERAL_BASE + 0x3008) // high 32 bits

uint64_t timer_us(void)
{
    // The halves are read separately. If the high one changed in between, the
    // low one wrapped around, so read again.
    uint32_t high, low;
    do {
        high = mmio_read(TIMER_CHI);
        low = mmio_read(TIMER_CLO);
    } while (mmio_read(TIMER_CHI) != high);

    return ((uint64_t)high << 32) | low;
}

void delay_us(uint32_t us)
{
    uint64_t start = timer_us();
    while (timer_us() - start < us)
        ;
}
