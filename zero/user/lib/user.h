// What this system offers programs beyond the standard headers.
#pragma once

#include <stdint.h>

// Time since power-on, in microseconds.
uint64_t uptime_us(void);

// Crashes the kernel on purpose, to test its crash reports. how is 1, 2 or 3.
void crash_kernel(int how);
