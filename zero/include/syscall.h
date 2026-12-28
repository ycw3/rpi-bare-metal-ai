// The kernel's side of system calls.
#pragma once

#include "arch/trap.h"

// Does what the program asked for in its registers, and returns the result.
int system_call(struct trap_frame *frame);
