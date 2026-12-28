// The CPU's caches: small, fast copies of recently used memory. They are invisible
// to C code, with two exceptions. Other devices can't see them, so data shared with
// the GPU has to be flushed. And instructions have a separate cache from data, so
// newly loaded code has to be moved from one to the other.
#pragma once

#include <stddef.h>

// Memory moves between RAM and the caches in blocks of this many bytes.
#define CACHE_LINE 32

// Writes any changes in this range back to RAM and forgets the cached copy, so the
// next read comes from RAM.
//
// This works on whole cache lines. Anything shared with a device should start on a
// line of its own and fill it to the end; otherwise, flushing it could overwrite
// the device's changes with old data from a neighboring variable.
void cache_flush(const volatile void *start, size_t size);

// Call this after writing instructions to memory, and flushing them, but before
// running them.
void cpu_forget_instructions(void);
