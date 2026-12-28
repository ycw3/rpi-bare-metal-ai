#include "arch/cache.h"

#include <stdint.h>

#include "arch/cpu.h"

void cache_flush(const volatile void *start, size_t size)
{
    uintptr_t line = (uintptr_t)start & ~(CACHE_LINE - 1);
    for (; line < (uintptr_t)start + size; line += CACHE_LINE)
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" : : "r"(line) : "memory");
    cpu_dsb();
}
