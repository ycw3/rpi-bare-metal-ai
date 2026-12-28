// The memory management unit: decides, for every address the CPU uses, which
// physical memory it means and what is allowed there.
#pragma once

#include <stdbool.h>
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
//   0x40000000  1 GB          the running program (see below)
//   the rest                  nothing
void mmu_init(uintptr_t ram_end);

// Programs. Each one has a translation table of its own. The kernel's part is the
// same in all of them, and off limits while the program is running. The part from
// USER_START to USER_END is the program's, so two programs can use the same address
// for different memory.
#define USER_START 0x40000000u
#define USER_END   0x80000000u

// A table has 4096 entries and has to start at a multiple of its size.
#define TABLE_ENTRIES 4096
#define TABLE_ALIGNED __attribute__((aligned(TABLE_ENTRIES * sizeof(uint32_t))))

// What the program may do with a page. These have the same values as in mprotect(). On
// this CPU, whatever can be written or executed can also be read.
#define MAP_READ    1u
#define MAP_WRITE   2u
#define MAP_EXECUTE 4u

// Another process that is made with fork() gets this page too, instead of a copy.
#define MAP_IS_SHARED 8u

// Go around the cache, because a device uses this memory too.
#define MAP_UNCACHED 16u

// Fills in the kernel's part and leaves the program's part empty.
void mmu_table_init(uint32_t *table);

// Makes a page from page_alloc() appear at this address in the program. Returns
// false if there is no memory left.
bool mmu_map(uint32_t *table, uintptr_t address, void *page, unsigned flags);

// Removes and frees all pages from start to end. There may be gaps.
void mmu_unmap(uint32_t *table, uintptr_t start, uintptr_t end);

// Changes what the program may do with a page. Whether it is shared stays the same. Returns
// false if there is none.
bool mmu_protect(uint32_t *table, uintptr_t address, unsigned flags);

// Returns where the kernel can find the page that the program sees at this address, or
// NULL if there is none. The program may not be allowed to use it.
void *mmu_page(const uint32_t *table, uintptr_t address);

// The same, but NULL if the program can't read it, or can't write it if for_writing is
// set. The address can be anything.
void *mmu_find(const uint32_t *table, uintptr_t address, bool for_writing);

// Copies all of the program's memory, with its permissions, into an empty table. Pages
// that are shared appear in both.
// Returns false if there is no memory left, in which case part of it may have been
// copied.
bool mmu_table_copy(uint32_t *to, const uint32_t *from);

// Frees all of the program's memory.
void mmu_table_clear(uint32_t *table);

// Switches to this table. NULL means only the kernel's part.
void mmu_use(uint32_t *table);
