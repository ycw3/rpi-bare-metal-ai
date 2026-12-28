#include "arch/mmu.h"

#include "arch/cache.h"
#include "arch/cpu.h"
#include "kstring.h"
#include "pages.h"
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
#define PAGE_UNCACHED   (1u << 6)
#define PAGE_NO_EXECUTE (1u << 0)
#define PAGE_KERNEL     (1u << 4) // the kernel may read and write
#define PAGE_READ_ONLY  (1u << 9)
#define PAGE_USER_READ  (2u << 4) // and the kernel may read and write
#define PAGE_USER_WRITE (3u << 4) // contains the bit of PAGE_USER_READ

// The CPU calls this bit "not global". It is for telling the memory of different processes
// apart in its own list of translations, which we empty whenever the process changes. So
// the bit makes no difference, and we can use it to remember something about the page.
#define PAGE_IS_SHARED (1u << 11)

#define GPU_MEMORY_END 0x20000000u
#define DEVICES_START  0x20000000u
#define DEVICES_END    0x21000000u

// The kernel itself is mapped page by page, so that its code and data can have
// different permissions.
#define KERNEL_MEGABYTES 8

static uint32_t kernel_table[TABLE_ENTRIES] TABLE_ALIGNED;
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

// The MMU reads tables straight from RAM, so every change has to be flushed from
// the data cache before it counts.
static void set_entry(uint32_t *entry, uint32_t value)
{
    *entry = value;
    cache_flush(entry, sizeof *entry);
}

// Returns the second-level entry for an address, or NULL if there is no second
// table. With create set, it adds one, and NULL means there is no memory left.
//
// A second table is 1 KB. Giving it a whole page wastes the rest, but keeps things
// simple, and most programs need only two.
static uint32_t *find_entry(uint32_t *table, uintptr_t address, bool create)
{
    uint32_t *first = &table[address / MEGABYTE];
    if (!*first) {
        void *page = create ? page_alloc() : NULL;
        if (!page)
            return NULL;
        cache_flush(page, PAGE_SIZE);
        set_entry(first, (uintptr_t)page | TABLE);
    }
    uint32_t *second = (uint32_t *)PAGE_ROUND_DOWN(*first);
    return &second[address % MEGABYTE / PAGE_SIZE];
}

void mmu_table_init(uint32_t *table)
{
    memcpy(table, kernel_table, sizeof kernel_table);
    cache_flush(table, sizeof kernel_table);
}

static uint32_t program_page_flags(unsigned flags)
{
    uint32_t access = flags & MAP_WRITE ? PAGE_USER_WRITE
                    : flags & (MAP_READ | MAP_EXECUTE) ? PAGE_USER_READ : PAGE_KERNEL;
    return PAGE | access | (flags & MAP_EXECUTE ? 0 : PAGE_NO_EXECUTE)
         | (flags & MAP_UNCACHED ? PAGE_UNCACHED : PAGE_CACHED)
         | (flags & MAP_IS_SHARED ? PAGE_IS_SHARED : 0);
}

bool mmu_map(uint32_t *table, uintptr_t address, void *page, unsigned flags)
{
    uint32_t *entry = find_entry(table, address, true);
    if (!entry)
        return false;
    set_entry(entry, (uintptr_t)page | program_page_flags(flags));
    return true;
}

void mmu_unmap(uint32_t *table, uintptr_t start, uintptr_t end)
{
    for (uintptr_t address = start; address < end; address += PAGE_SIZE) {
        uint32_t *entry = find_entry(table, address, false);
        if (!entry || !*entry)
            continue;
        void *page = (void *)PAGE_ROUND_DOWN(*entry);
        set_entry(entry, 0);
        page_free(page);
    }
    cpu_forget_translations(); // before any program runs again
}

bool mmu_protect(uint32_t *table, uintptr_t address, unsigned flags)
{
    uint32_t *entry = find_entry(table, address, false);
    if (!entry || !*entry)
        return false;
    uintptr_t page = PAGE_ROUND_DOWN(*entry);
    if (*entry & PAGE_IS_SHARED)
        flags |= MAP_IS_SHARED;
    if ((*entry & PAGE_CACHED) == PAGE_UNCACHED)
        flags |= MAP_UNCACHED;
    set_entry(entry, page | program_page_flags(flags));
    cpu_forget_translations();
    if (flags & MAP_EXECUTE) {
        // What the program wrote there may still be in the data cache, and what was there
        // before in the instruction cache.
        cache_flush((void *)page, PAGE_SIZE);
        cpu_forget_instructions();
    }
    return true;
}

void *mmu_page(const uint32_t *table, uintptr_t address)
{
    const uint32_t *entry = find_entry((uint32_t *)table, address, false);
    return entry ? (void *)PAGE_ROUND_DOWN(*entry) : NULL;
}

void *mmu_find(const uint32_t *table, uintptr_t address, bool for_writing)
{
    if (address < USER_START || address >= USER_END)
        return NULL;

    uint32_t *entry = find_entry((uint32_t *)table, address, false);
    uint32_t needed = for_writing ? PAGE_USER_WRITE : PAGE_USER_READ;
    if (!entry || (*entry & needed) != needed)
        return NULL;
    return (void *)PAGE_ROUND_DOWN(*entry);
}

bool mmu_table_copy(uint32_t *to, const uint32_t *from)
{
    for (uintptr_t mb = USER_START / MEGABYTE; mb < USER_END / MEGABYTE; mb++) {
        if (!from[mb])
            continue;
        const uint32_t *second = (const uint32_t *)PAGE_ROUND_DOWN(from[mb]);
        for (unsigned i = 0; i < MEGABYTE / PAGE_SIZE; i++) {
            if (!second[i])
                continue;
            uint32_t *entry = find_entry(to, mb * MEGABYTE + i * PAGE_SIZE, true);
            if (entry && (second[i] & PAGE_IS_SHARED)) {
                page_share((void *)PAGE_ROUND_DOWN(second[i]));
                set_entry(entry, second[i]);
                continue;
            }
            void *page = entry ? page_alloc() : NULL;
            if (!page)
                return false;
            memcpy(page, (const void *)PAGE_ROUND_DOWN(second[i]), PAGE_SIZE);
            cache_flush(page, PAGE_SIZE); // it may contain instructions
            set_entry(entry, (uintptr_t)page | second[i] % PAGE_SIZE);
        }
    }
    cpu_forget_instructions();
    return true;
}

void mmu_table_clear(uint32_t *table)
{
    for (uintptr_t mb = USER_START / MEGABYTE; mb < USER_END / MEGABYTE; mb++) {
        if (!table[mb])
            continue;
        uint32_t *second = (uint32_t *)PAGE_ROUND_DOWN(table[mb]);
        for (unsigned i = 0; i < MEGABYTE / PAGE_SIZE; i++) {
            if (second[i])
                page_free((void *)PAGE_ROUND_DOWN(second[i]));
        }
        page_free(second);
        set_entry(&table[mb], 0);
    }
    cpu_forget_translations();
}

void mmu_use(uint32_t *table)
{
    mmu_set_table(table ? table : kernel_table);
}
