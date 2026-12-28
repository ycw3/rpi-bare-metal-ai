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

// Whether the clock has reached this time. The subtraction makes it work across the
// moment when the low half of the clock starts over at 0.
static bool has_passed(uint32_t time)
{
    return (int32_t)(mmio_read(TIMER_CLO) - time) >= 0;
}

// Sets the alarm to one interval after the last one, which keeps the ticks evenly
// spaced.
static void set_next_alarm(uint32_t last)
{
    // The alarm goes off when the clock equals C3, not when it is past it. If we are
    // late, that moment may be gone before C3 is set, and the next one is over an hour
    // away. So check afterwards, and if it's gone, try again.
    uint32_t next = last + tick_interval;
    for (;;) {
        mmio_write(TIMER_C3, next);
        if (!has_passed(next))
            return;
        next = mmio_read(TIMER_CLO) + tick_interval;
    }
}

static void handle_alarm(void)
{
    mmio_write(TIMER_CS, ALARM_3); // writing 1 clears it
    set_next_alarm(mmio_read(TIMER_C3));
    tick_handler();
}

void timer_every(uint32_t interval_us, void (*handler)(void))
{
    tick_interval = interval_us;
    tick_handler = handler;
    mmio_write(TIMER_CS, ALARM_3);
    set_next_alarm(mmio_read(TIMER_CLO));
    interrupt_enable(INTERRUPT_SYSTEM_TIMER_3, handle_alarm);
}
