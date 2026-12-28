// The BCM2835 interrupt controller: collects requests from the devices and passes
// them to the CPU's single interrupt input.
#pragma once

#define INTERRUPT_SYSTEM_TIMER_3 3
#define INTERRUPT_UART           57

// Calls handler whenever this device asks for attention. The handler has to make
// the device stop asking, or it will be called again at once.
void interrupt_enable(unsigned number, void (*handler)(void));
