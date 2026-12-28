#include "arch/mmu.h"

#include "arch/cpu.h"
#include "panic.h"

// A translation table has an entry for each of the 4096 megabytes that a 32-bit
// address can reach. An entry is one of:
//   - 0: nothing there
//   - a section: where that megabyte is, and what is allowed
//   - a pointer to a second table, with an entry for each of its 256 pages of 4 KB
//
// The bits are in chapter 6 of the ARM1176JZF-S reference manual ("ARMv6 format").
#define MEGABYTE 0x100000u

#define SECTION            (2u << 0)
#define SECTION_CACHED     (1u << 12 | 1u << 3 | 1u << 2)
#define SECTION_UNCACHED   (1u << 12)
#define SECTION_DEVICE     (1u << 2)
#define SECTION_NO_EXECUTE (1u << 4)
#define SECTION_KERNEL     (1u << 10) // the kernel may read and write

#define TABLE (1u << 0)

#define PAGE            (1u << 1)
#define PAGE_CACHED     (1u << 6 | 1u << 3 | 1u << 2)
#define PAGE_NO_EXECUTE (1u << 0)
#define PAGE_KERNEL     (1u << 4) // the kernel may read and write
#define PAGE_READ_ONLY  (1u << 9)

#define GPU_MEMORY_END 0x20000000u
#define DEVICES_START  0x20000000u
#define DEVICES_END    0x21000000u

// The kernel itself is mapped page by page, so that its code and data can have
// different permissions.
#define KERNEL_MEGABYTES 8

static uint32_t kernel_table[4096] __attribute__((aligned(16384)));
static uint32_t kernel_pages[KERNEL_MEGABYTES][256] __attribute__((aligned(1024)));

// Defined by linker.ld.
extern char __text_start[], __text_end[], __rodata_end[], __kernel_end[];

static uint32_t kernel_page_flags(uintptr_t address)
{
    if (address >= (uintptr_t)__text_start && address < (uintptr_t)__text_end)
        return PAGE | PAGE_CACHED | PAGE_KERNEL | PAGE_READ_ONLY;
    if (address >= (uintptr_t)__text_end && address < (uintptr_t)__rodata_end)
        return PAGE | PAGE_CACHED | PAGE_KERNEL | PAGE_READ_ONLY | PAGE_NO_EXECUTE;
    return PAGE | PAGE_CACHED | PAGE_KERNEL | PAGE_NO_EXECUTE;
}

static void map_sections(uintptr_t start, uintptr_t end, uint32_t flags)
{
    for (uintptr_t address = start; address < end; address += MEGABYTE)
        kernel_table[address / MEGABYTE] = address | SECTION | SECTION_KERNEL | flags;
}

void mmu_init(uintptr_t ram_end)
{
    if ((uintptr_t)__kernel_end > KERNEL_MEGABYTES * MEGABYTE)
        panic("the kernel is too big for KERNEL_MEGABYTES");

    for (unsigned mb = 0; mb < KERNEL_MEGABYTES; mb++) {
        for (unsigned page = 0; page < 256; page++) {
            uintptr_t address = mb * MEGABYTE + page * PAGE_SIZE;
            if (address != 0)
                kernel_pages[mb][page] = address | kernel_page_flags(address);
        }
        kernel_table[mb] = (uintptr_t)kernel_pages[mb] | TABLE;
    }

    map_sections(KERNEL_MEGABYTES * MEGABYTE, ram_end,
                 SECTION_CACHED | SECTION_NO_EXECUTE);
    map_sections(ram_end, GPU_MEMORY_END, SECTION_UNCACHED | SECTION_NO_EXECUTE);
    map_sections(DEVICES_START, DEVICES_END, SECTION_DEVICE | SECTION_NO_EXECUTE);

    mmu_enable(kernel_table);
}
