#include "board/gpio.h"

#include "board/mmio.h"
#include "hal.h"

#define GPIO_BASE  (PERIPHERAL_BASE + 0x200000)
#define GPFSEL0    (GPIO_BASE + 0x00) // function select, 10 pins per register
#define GPSET0     (GPIO_BASE + 0x1C) // drive high, 32 pins per register
#define GPCLR0     (GPIO_BASE + 0x28) // drive low, 32 pins per register
#define GPPUD      (GPIO_BASE + 0x94) // pull-up/down value
#define GPPUDCLK0  (GPIO_BASE + 0x98) // which pins latch it, 32 per register

void gpio_set_function(unsigned pin, enum gpio_function function)
{
    uint32_t reg = GPFSEL0 + (pin / 10) * 4;
    unsigned shift = (pin % 10) * 3;

    uint32_t value = mmio_read(reg);
    value &= ~(7u << shift);
    value |= (uint32_t)function << shift;
    mmio_write(reg, value);
}

void gpio_set_pull(unsigned pin, enum gpio_pull pull)
{
    uint32_t clock_reg = GPPUDCLK0 + (pin / 32) * 4;

    // The datasheet asks for 150 cycles between steps; 5 us is plenty.
    mmio_write(GPPUD, pull);
    delay_us(5);
    mmio_write(clock_reg, 1u << (pin % 32));
    delay_us(5);
    mmio_write(GPPUD, 0);
    mmio_write(clock_reg, 0);
}

void gpio_write(unsigned pin, bool high)
{
    uint32_t base = high ? GPSET0 : GPCLR0;
    mmio_write(base + (pin / 32) * 4, 1u << (pin % 32));
}
