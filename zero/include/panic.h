#pragma once

// Reports a problem the kernel can't recover from, and stops. The LED blinks fast
// from then on, so you can tell even without a display.
_Noreturn void panic(const char *format, ...) __attribute__((format(printf, 1, 2)));

// The part after the message, for callers that print their own.
_Noreturn void halt(void);
