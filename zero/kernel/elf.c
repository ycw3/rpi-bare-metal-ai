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

static bool header_is_valid(const struct elf_header *header)
{
    return memcmp(header->magic, "\177ELF", sizeof header->magic) == 0
        && header->is_64_bit == 1 && header->byte_order == 1
        && header->type == 2 && header->machine == 40
        && header->segment_size == sizeof(struct elf_segment);
}

// Files can be damaged or made up, so check everything. The comparisons are written
// so that no sum can be too big for 32 bits and wrap around.
static bool segment_is_valid(const struct elf_segment *segment)
{
    return segment->size_in_file <= segment->size_in_memory
        && segment->address >= USER_START && segment->address < USER_END
        && segment->address % PAGE_SIZE == 0
        && segment->size_in_memory <= USER_END - segment->address;
}

// Reads exactly this many bytes from this place in the file.
static int read_at(struct file *file, uint32_t offset, void *buffer, size_t size)
{
    int result = file_seek(file, offset, SEEK_SET);
    if (result >= 0)
        result = file_read(file, buffer, size);
    if (result < 0)
        return result;
    return (size_t)result == size ? 0 : -ENOEXEC;
}

static int load_segment(uint32_t *table, struct file *file, const struct elf_segment *segment)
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
            int error = read_at(file, segment->offset + done, page,
                                left < PAGE_SIZE ? left : PAGE_SIZE);
            if (error)
                return error;
        }
        cache_flush(page, PAGE_SIZE); // it may contain instructions
    }
    return 0;
}

int elf_load(uint32_t *table, struct file *file, struct elf_program *program)
{
    struct elf_header header;
    int error = read_at(file, 0, &header, sizeof header);
    if (error)
        return error;
    if (!header_is_valid(&header))
        return -ENOEXEC;

    program->entry = header.entry;
    program->end = USER_START;
    for (unsigned i = 0; i < header.segment_count; i++) {
        struct elf_segment segment;
        error = read_at(file, header.segments_offset + i * sizeof segment, &segment,
                        sizeof segment);
        if (error)
            return error;
        if (segment.type != SEGMENT_LOAD || segment.size_in_memory == 0)
            continue;
        if (!segment_is_valid(&segment))
            return -ENOEXEC;
        error = load_segment(table, file, &segment);
        if (error)
            return error;
        if (program->end < segment.address + segment.size_in_memory)
            program->end = segment.address + segment.size_in_memory;
    }

    cpu_forget_instructions();
    return 0;
}
