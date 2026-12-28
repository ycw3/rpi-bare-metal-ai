// Serial port on the PL011 UART: GPIO 14 (TX, header pin 8) and GPIO 15 (RX, header
// pin 10), 115200 baud, 8 data bits, no parity, 1 stop bit.

#include "board/gpio.h"
#include "board/interrupts.h"
#include "board/mmio.h"
#include "hal.h"

#define UART_BASE  (PERIPHERAL_BASE + 0x201000)
#define UART_DR    (UART_BASE + 0x00) // data
#define UART_FR    (UART_BASE + 0x18) // flags
#define UART_IBRD  (UART_BASE + 0x24) // baud divisor, integer part
#define UART_FBRD  (UART_BASE + 0x28) // baud divisor, fraction in 1/64ths
#define UART_LCRH  (UART_BASE + 0x2C) // line format
#define UART_CR    (UART_BASE + 0x30) // control
#define UART_IFLS  (UART_BASE + 0x34) // how full a FIFO gets before interrupting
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
#define IFLS_RX_MIN 0u         // interrupt when the receive FIFO is 1/8 full
#define INT_RX     (1u << 4)   // the receive FIFO reached that level
#define INT_RT     (1u << 6)   // it's below that level, but nothing more is coming

// Set by init_uart_clock in sdcard/config.txt. If output is garbage on a real
// board, check that the two agree.
#define UART_CLOCK_HZ 48000000u
#define BAUD          115200u

// The divisor is clock / (16 * baud), stored in 1/64ths, rounded to nearest.
#define DIVISOR_64THS ((UART_CLOCK_HZ * 4 + BAUD / 2) / BAUD)

void serial_init(void)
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
    mmio_write(UART_IMSC, 0);        // no interrupts until serial_on_input()
    mmio_write(UART_ICR, 0x7FF);
    mmio_write(UART_IBRD, DIVISOR_64THS / 64);
    mmio_write(UART_FBRD, DIVISOR_64THS % 64);
    mmio_write(UART_LCRH, LCRH_8BIT | LCRH_FEN); // also latches the divisor
    mmio_write(UART_CR, CR_UARTEN | CR_TXE | CR_RXE);
}

static void send(char c)
{
    while (mmio_read(UART_FR) & FR_TXFF)
        ;
    mmio_write(UART_DR, (unsigned char)c);
}

void serial_putc(char c)
{
    if (c == '\n')
        send('\r'); // terminals need both to start a new line
    send(c);
}

static void (*input_handler)(char c);

static void handle_interrupt(void)
{
    mmio_write(UART_ICR, INT_RX | INT_RT);
    while (!(mmio_read(UART_FR) & FR_RXFE)) {
        uint32_t data = mmio_read(UART_DR);
        if (!(data & DR_ERRORS))
            input_handler((char)data);
    }
}

void serial_on_input(void (*handler)(char c))
{
    input_handler = handler;
    mmio_write(UART_IFLS, IFLS_RX_MIN);
    mmio_write(UART_IMSC, INT_RX | INT_RT);
    interrupt_enable(INTERRUPT_UART, handle_interrupt);
}
