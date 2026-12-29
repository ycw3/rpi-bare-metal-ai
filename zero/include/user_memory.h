// Safe access to a program's memory.
//
// Programs pass us addresses, and may pass wrong ones, by mistake or on purpose. If we
// used them unchecked, any program could crash the kernel, or have it read and write
// memory that the program itself can't. So everything goes through these functions.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Whether the current program could access every page of this range itself. If the range is
// in the stack, this adds the pages that are missing.
bool user_can_access(uintptr_t start, size_t size, bool for_writing);

// Copy a structure to or from the program. Return 0 or -EFAULT. The kernel must not work
// with structures directly in the program's memory: the address may be one that isn't
// aligned, and the CPU can't use those for everything.
int copy_to_program(uintptr_t address, const void *data, size_t size);
int copy_from_program(void *data, uintptr_t address, size_t size);

// Checks a string of up to max_size bytes, including the \0. Returns 0 if it's fine.
int check_string(uintptr_t address, size_t max_size);

// Turns a path from the program into its absolute form. result has room for PATH_SIZE
// bytes. Returns 0 or a negative error number.
int get_path(uintptr_t address, char *result);
