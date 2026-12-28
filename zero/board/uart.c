// Console on the PL011 UART: GPIO 14 (TX, header pin 8) and GPIO 15 (RX, header
// pin 10), 115200 baud, 8 data bits, no parity, 1 stop bit.

#include "board/gpio.h"
#include "board/mmio.h"
#include "hal.h"

#define UART_BASE  (PERIPHERAL_BASE + 0x201000)
#define UART_DR    (UART_BASE + 0x00) // data
#define UART_FR    (UART_BASE + 0x18) // flags
#define UART_IBRD  (UART_BASE + 0x24) // baud divisor, integer part
#define UART_FBRD  (UART_BASE + 0x28) // baud divisor, fraction in 1/64ths
#define UART_LCRH  (UART_BASE + 0x2C) // line format
#define UART_CR    (UART_BASE + 0x30) // control
#define UART_IMSC  (UART_BASE + 0x38) // interrupt mask
#define UART_ICR   (UART_BASE + 0x44) // interrupt clear

#define DR_ERRORS  (0xFu << 8) // overrun, break, parity, framing
#define FR_BUSY    (1u << 3)
#define FR_RXFE    (1u << 4)   // receive FIFO empty
#define FR_TXFF    (1u << 5)   // transmit FIFO full
#define LCRH_FEN   (1u << 4)   // enable FIFOs
#define LCRH_8BIT  (3u << 5)
#define CR_UARTEN  (1u << 0)
#define CR_TXE     (1u << 8)
#define CR_RXE     (1u << 9)

// Set by init_uart_clock in sdcard/config.txt. If output is garbage on a real
// board, check that the two agree.
#define UART_CLOCK_HZ 48000000u
#define BAUD          115200u

// The divisor is clock / (16 * baud), stored in 1/64ths, rounded to nearest.
#define DIVISOR_64THS ((UART_CLOCK_HZ * 4 + BAUD / 2) / BAUD)

void console_init(void)
{
    mmio_write(UART_CR, 0);
    while (mmio_read(UART_FR) & FR_BUSY)
        ;

    // On the Zero W this UART can also be routed to the Bluetooth chip, on GPIO
    // 30-33. Disconnect that, so the UART only listens to the header.
    for (unsigned pin = 30; pin <= 33; pin++)
        gpio_set_function(pin, GPIO_INPUT);

    gpio_set_function(14, GPIO_ALT0);
    gpio_set_function(15, GPIO_ALT0);
    gpio_set_pull(14, GPIO_PULL_NONE);
    gpio_set_pull(15, GPIO_PULL_UP); // idle level, so no cable means no noise

    mmio_write(UART_LCRH, 0);        // disabling the FIFOs also empties them
    mmio_write(UART_IMSC, 0);        // no interrupts: this driver polls
    mmio_write(UART_ICR, 0x7FF);
    mmio_write(UART_IBRD, DIVISOR_64THS / 64);
    mmio_write(UART_FBRD, DIVISOR_64THS % 64);
    mmio_write(UART_LCRH, LCRH_8BIT | LCRH_FEN); // also latches the divisor
    mmio_write(UART_CR, CR_UARTEN | CR_TXE | CR_RXE);
}

static void uart_send(char c)
{
    while (mmio_read(UART_FR) & FR_TXFF)
        ;
    mmio_write(UART_DR, (unsigned char)c);
}

void console_putc(char c)
{
    if (c == '\n')
        uart_send('\r'); // terminals need both to start a new line
    uart_send(c);
}

int console_try_getc(void)
{
    if (mmio_read(UART_FR) & FR_RXFE)
        return -1;

    uint32_t data = mmio_read(UART_DR);
    if (data & DR_ERRORS)
        return -1;
    return data & 0xFF;
}
