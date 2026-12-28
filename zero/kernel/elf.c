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

_Static_assert(sizeof(struct elf_segment) == ELF_HEADER_SIZE, "as in the file");

#define SEGMENT_LOAD    1
#define SEGMENT_EXECUTE (1u << 0)
#define SEGMENT_WRITE   (1u << 1)
#define SEGMENT_READ    (1u << 2)

static bool header_is_valid(const struct elf_header *header)
{
    return memcmp(header->magic, "\177ELF", sizeof header->magic) == 0
        && header->is_64_bit == 1 && header->byte_order == 1
        && header->type == 2 && header->machine == 40
        && header->segment_size == ELF_HEADER_SIZE;
}

// Files can be damaged or made up, so check everything. The comparisons are written
// so that no sum can be too big for 32 bits and wrap around.
static bool segment_is_valid(const struct elf_segment *segment)
{
    return segment->size_in_file <= segment->size_in_memory
        && segment->address >= USER_START && segment->address < USER_END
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
    unsigned flags = (segment->flags & SEGMENT_READ ? MAP_READ : 0)
                   | (segment->flags & SEGMENT_WRITE ? MAP_WRITE : 0)
                   | (segment->flags & SEGMENT_EXECUTE ? MAP_EXECUTE : 0);

    uint32_t start = segment->address;
    uint32_t file_end = start + segment->size_in_file;
    uint32_t end = start + segment->size_in_memory;

    for (uint32_t at = PAGE_ROUND_DOWN(start); at < end; at += PAGE_SIZE) {
        if (mmu_page(table, at))
            return -ENOEXEC; // overlaps another segment

        uint8_t *page = page_alloc();
        if (!page)
            return -ENOMEM;
        if (!mmu_map(table, at, page, flags)) {
            page_free(page);
            return -ENOMEM;
        }

        // Which part of this page comes from the file. Segments can start and end in the
        // middle of a page.
        uint32_t from = at > start ? at : start;
        uint32_t to = at + PAGE_SIZE < file_end ? at + PAGE_SIZE : file_end;
        if (from < to) {
            int error = read_at(file, segment->offset + (from - start), page + (from - at),
                                to - from);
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
    program->headers = 0;
    program->header_count = 0;
    uint32_t headers_end = header.segments_offset
                         + header.segment_count * sizeof(struct elf_segment);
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
        if (segment.offset <= header.segments_offset
            && headers_end <= segment.offset + segment.size_in_file) {
            program->headers = segment.address + header.segments_offset - segment.offset;
            program->header_count = header.segment_count;
        }
    }

    cpu_forget_instructions();
    return 0;
}
