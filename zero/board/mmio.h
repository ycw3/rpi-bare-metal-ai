// Access to the BCM2835's memory-mapped peripherals.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "arch/cpu.h"

// The datasheet lists peripherals at bus address 0x7Exxxxxx. The CPU sees them
// here instead.
#define PERIPHERAL_BASE 0x20000000u

// The BCM2835 can return reads from different peripherals out of order, so the
// datasheet (section 1.3) asks for a barrier when switching between them. Doing
// it on every access is slower but can't be forgotten.
static inline void mmio_write(uint32_t addr, uint32_t value)
{
    cpu_dmb();
    *(volatile uint32_t *)addr = value;
}

static inline uint32_t mmio_read(uint32_t addr)
{
    uint32_t value = *(volatile uint32_t *)addr;
    cpu_dmb();
    return value;
}

// Waits until the bits in mask have the expected value. Returns false if that takes too
// long.
bool mmio_wait(uint32_t addr, uint32_t mask, uint32_t expected, uint32_t timeout_us);
