#include "elf.h"

#include <stdbool.h>

#include "arch/cache.h"
#include "arch/mmu.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"

// At the start of the file.
struct elf_header {
    uint8_t magic[4];
    uint8_t is_64_bit; // 1 means 32-bit
    uint8_t byte_order; // 1 means little-endian
    uint8_t unused[10];
    uint16_t type;    // 2 is a program
    uint16_t machine; // 40 is ARM
    uint32_t version;
    uint32_t entry;           // address of the first instruction
    uint32_t segments_offset; // where in the file the list of segments is
    uint32_t sections_offset;
    uint32_t flags;
    uint16_t header_size;
    uint16_t segment_size; // size of each entry in the list
    uint16_t segment_count;
};

// A part of the program: "copy these bytes from the file to this address". A
// segment can be larger in memory than in the file. The rest is .bss, and is filled
// with zeros.
struct elf_segment {
    uint32_t type;
    uint32_t offset;
    uint32_t address;
    uint32_t physical_address; // not used
    uint32_t size_in_file;
    uint32_t size_in_memory;
    uint32_t flags;
    uint32_t alignment;
};

#define SEGMENT_LOAD    1
#define SEGMENT_EXECUTE (1u << 0)
#define SEGMENT_WRITE   (1u << 1)

static bool header_is_valid(const struct elf_header *header, size_t size)
{
    return size >= sizeof *header
        && memcmp(header->magic, "\177ELF", sizeof header->magic) == 0
        && header->is_64_bit == 1 && header->byte_order == 1
        && header->type == 2 && header->machine == 40
        && header->segment_size == sizeof(struct elf_segment)
        && header->segments_offset <= size
        && header->segment_count <= (size - header->segments_offset) / header->segment_size;
}

// Files can be damaged or made up, so check everything. The comparisons are written
// so that no sum can be too big for 32 bits and wrap around.
static bool segment_is_valid(const struct elf_segment *segment, size_t size)
{
    return segment->offset <= size
        && segment->size_in_file <= size - segment->offset
        && segment->size_in_file <= segment->size_in_memory
        && segment->address >= USER_START && segment->address < USER_END
        && segment->address % PAGE_SIZE == 0
        && segment->size_in_memory <= USER_END - segment->address;
}

static int load_segment(uint32_t *table, const uint8_t *file,
                        const struct elf_segment *segment)
{
    unsigned flags = (segment->flags & SEGMENT_WRITE ? MAP_WRITE : 0)
                   | (segment->flags & SEGMENT_EXECUTE ? MAP_EXECUTE : 0);

    for (uint32_t done = 0; done < segment->size_in_memory; done += PAGE_SIZE) {
        if (mmu_find(table, segment->address + done, false))
            return -ENOEXEC; // overlaps another segment

        void *page = page_alloc();
        if (!page)
            return -ENOMEM;
        if (!mmu_map(table, segment->address + done, page, flags)) {
            page_free(page);
            return -ENOMEM;
        }

        if (done < segment->size_in_file) {
            size_t left = segment->size_in_file - done;
            memcpy(page, file + segment->offset + done, left < PAGE_SIZE ? left : PAGE_SIZE);
        }
        cache_flush(page, PAGE_SIZE); // it may contain instructions
    }
    return 0;
}

int elf_load(uint32_t *table, const void *file, size_t size, uintptr_t *entry)
{
    const struct elf_header *header = file;
    if (!header_is_valid(header, size))
        return -ENOEXEC;

    const uint8_t *bytes = file;
    const struct elf_segment *segments =
        (const struct elf_segment *)(bytes + header->segments_offset);
    for (unsigned i = 0; i < header->segment_count; i++) {
        if (segments[i].type != SEGMENT_LOAD || segments[i].size_in_memory == 0)
            continue;
        if (!segment_is_valid(&segments[i], size))
            return -ENOEXEC;
        int error = load_segment(table, bytes, &segments[i]);
        if (error)
            return error;
    }

    cpu_forget_instructions();
    *entry = header->entry;
    return 0;
}
