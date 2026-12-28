// The kernel's side of system calls.
#pragma once

#include <stdbool.h>

#include "arch/trap.h"

// Does what the program asked for in its registers, and puts the result there. Returns
// false if a signal stopped it before it had done anything, so that it can be made again.
bool system_call(struct trap_frame *frame);
