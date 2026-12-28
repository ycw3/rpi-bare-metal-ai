// The green activity LED, on GPIO 47. It is wired "active low" on the Zero and
// Zero W: driving the pin low turns it on. (The B+ is the other way around.)

#include "board/gpio.h"
#include "hal.h"

#define LED_PIN 47

void led_init(void)
{
    led_set(false);
    gpio_set_function(LED_PIN, GPIO_OUTPUT);
}

void led_set(bool on)
{
    gpio_write(LED_PIN, !on);
}
