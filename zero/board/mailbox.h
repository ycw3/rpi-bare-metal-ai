// The mailbox: how the CPU asks the GPU's firmware to do things.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Sends a "property" message and waits for the firmware to write its answer over
// it. Returns false if the firmware reports an error or doesn't answer.
//
// The message must be 16-byte aligned, and volatile because the firmware changes
// it behind the compiler's back:
//
//   message[0]  total size in bytes
//   message[1]  0 (the firmware sets this to its overall result)
//   message[2]  one or more tags, each made of: tag ID, size of its values in
//               bytes, 0, then the values
//   last word   0
bool mailbox_call(volatile uint32_t *message);
