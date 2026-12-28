// The memory management unit: decides, for every address the CPU uses, which
// physical memory it means and what is allowed there.
#pragma once

#include <stdint.h>

#define PAGE_SIZE 4096u

#define PAGE_ROUND_UP(address)   (((address) + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1))
#define PAGE_ROUND_DOWN(address) ((address) & ~(PAGE_SIZE - 1))

// Sets up the kernel's view of memory and turns on the MMU and data cache.
//
// In that view, every address means the same as before, so nothing moves. What
// changes is how each area may be used:
//
//   0x00000000  4 KB          nothing, so that null pointers are caught
//   0x00008000  kernel code   read and run only
//               constants     read only
//   up to ram_end             read and write, cached
//   up to 0x20000000          the GPU's memory: read and write, not cached
//   0x20000000  16 MB         devices
//   the rest                  nothing
void mmu_init(uintptr_t ram_end);
