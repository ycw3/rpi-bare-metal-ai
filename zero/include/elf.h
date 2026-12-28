// Loads programs in ELF format, which is what the compiler produces.
#pragma once

#include <stdint.h>

#include "file.h"

#define ELF_HEADER_SIZE 32 // of each entry in the list of segments

struct elf_program {
    uintptr_t entry; // address of the first instruction
    uintptr_t end;   // the first address after the program and its variables

    // Where the list of segments from the file is in memory. The C library uses it to
    // find the variables that each thread has a copy of. The count is 0 if the list isn't
    // part of any segment.
    uintptr_t headers;
    unsigned header_count;
};

// Copies the program into memory pages and maps them in this translation table.
// Returns a negative error number if that fails. Some pages may have been mapped by
// then.
int elf_load(uint32_t *table, struct file *file, struct elf_program *program);
