// Waiting for several files at once. A program lists the files that it is interested in, and
// waits until it can do something with at least one of them.
#pragma once

#include "linux.h"

// Call this whenever a file may have become ready for something. May be called from an
// interrupt.
void poll_changed(void);
