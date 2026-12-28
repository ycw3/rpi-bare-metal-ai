// ARM1176-specific helpers.
#pragma once

#include <stdint.h>

// Data memory barrier: memory accesses before it complete before any after it.
// ARMv6 has no "dmb" instruction, so this is a coprocessor write.
static inline void cpu_dmb(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 5" : : "r"(0) : "memory");
}

// Main ID register: identifies the CPU model. An ARM1176 reads 0x41_fb76_.
static inline uint32_t cpu_id(void)
{
    uint32_t id;
    __asm__("mrc p15, 0, %0, c0, c0, 0" : "=r"(id));
    return id;
}
