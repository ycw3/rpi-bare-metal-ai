// The floating-point unit, which calculates with fractions. ARM calls it VFP. It has
// registers of its own, and only programs use them: the kernel is compiled without. So a
// trap can leave them alone, and they only have to be saved when another thread gets its
// turn, or when a signal makes the program do something else.
#pragma once

#include <stdint.h>

struct floats {
    uint32_t status; // the results of comparisons, and settings such as how to round
    uint32_t unused;
    uint64_t registers[16]; // d0 to d15. Each can also be used as two floats, s0 to s31
};

// Turns on the unit, and does the same as floats_reset().
void floats_init(void);

// What programs start with: zeros, and the default settings.
void floats_reset(void);

void floats_save(struct floats *to);
void floats_load(const struct floats *from);
