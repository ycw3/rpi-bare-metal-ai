// Loads programs in ELF format, which is what the compiler produces.
#pragma once

#include <stdint.h>

#include "file.h"

struct elf_program {
    uintptr_t entry; // address of the first instruction
    uintptr_t end;   // the first address after the program and its variables
};

// Copies the program into memory pages and maps them in this translation table.
// Returns a negative error number if that fails. Some pages may have been mapped by
// then.
int elf_load(uint32_t *table, struct file *file, struct elf_program *program);
