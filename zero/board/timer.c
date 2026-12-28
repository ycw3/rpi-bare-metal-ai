// The BCM2835 system timer: a 64-bit counter that ticks once per microsecond.

#include "board/interrupts.h"
#include "board/mmio.h"
#include "hal.h"

#define TIMER_CS  (PERIPHERAL_BASE + 0x3000) // which alarms went off
#define TIMER_CLO (PERIPHERAL_BASE + 0x3004) // low 32 bits
#define TIMER_CHI (PERIPHERAL_BASE + 0x3008) // high 32 bits
#define TIMER_C3  (PERIPHERAL_BASE + 0x3018) // alarm 3 (the GPU uses 0 and 2)

#define ALARM_3 (1u << 3)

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

static uint32_t tick_interval;
static void (*tick_handler)(void);

static void handle_alarm(void)
{
    mmio_write(TIMER_CS, ALARM_3); // writing 1 clears it

    // An alarm goes off when the low half of the clock equals C3. Counting from
    // the last alarm keeps the ticks evenly spaced, but if we are already too late
    // for the next one (after sitting in a debugger, say), it would not go off
    // until the clock came round again, over an hour later.
    uint32_t next = mmio_read(TIMER_C3) + tick_interval;
    uint32_t now = mmio_read(TIMER_CLO);
    if (next - now > tick_interval)
        next = now + tick_interval;
    mmio_write(TIMER_C3, next);

    tick_handler();
}

void timer_every(uint32_t interval_us, void (*handler)(void))
{
    tick_interval = interval_us;
    tick_handler = handler;
    mmio_write(TIMER_CS, ALARM_3);
    mmio_write(TIMER_C3, mmio_read(TIMER_CLO) + interval_us);
    interrupt_enable(INTERRUPT_SYSTEM_TIMER_3, handle_alarm);
}
