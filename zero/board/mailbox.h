// The mailbox: how the CPU asks the GPU's firmware to do things.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "arch/cache.h"

// The GPU, and devices that use memory by themselves, see it at this offset. (It's the
// view that shares the GPU's L2 cache with the CPU.)
#define GPU_VIEW_OF_RAM 0x40000000u

// Sends a "property" message and waits for the firmware to write its answer over
// it. Returns false if the firmware reports an error or doesn't answer.
//
// The message is volatile because the firmware changes it behind the compiler's
// back. It consists of:
//
//   message[0]  total size in bytes
//   message[1]  0 (the firmware sets this to its overall result)
//   message[2]  one or more tags (see below)
//   last word   0
//
// Define it as a struct marked MAILBOX_MESSAGE, which gives it cache lines of its
// own (see arch/cache.h).
bool mailbox_call(volatile uint32_t *message);

#define MAILBOX_MESSAGE __attribute__((aligned(CACHE_LINE)))

// Tags with one or two values.
struct tag1 {
    uint32_t id, size, status, value;
};
struct tag2 {
    uint32_t id, size, status, values[2];
};
#define TAG1(id, value)          { id, 4, 0, value }
#define TAG2(id, value0, value1) { id, 8, 0, { value0, value1 } }
