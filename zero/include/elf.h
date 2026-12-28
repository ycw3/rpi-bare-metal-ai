// Loads programs in ELF format, which is what the compiler produces.
#pragma once

#include <stdint.h>

#include "file.h"

// Copies the program into memory pages and maps them in this translation table.
// Returns 0 and the address of its first instruction, or a negative error number.
// After an error, some pages may have been mapped already.
int elf_load(uint32_t *table, struct file *file, uintptr_t *entry);
