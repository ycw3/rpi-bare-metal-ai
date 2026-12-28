// Hands out memory in pages of 4 KB. Everything that needs memory while the kernel
// is running gets it from here.
#pragma once

#include <stddef.h>
#include <stdint.h>

void pages_init(uintptr_t start, uintptr_t end);

// Returns a page filled with zeros, or NULL if there are none left.
void *page_alloc(void);

// For a page that has several users. Each of them has to call page_free(), and only the
// last call really frees it. Memory that didn't come from page_alloc() is fine too: then
// neither does anything.
void page_share(void *page);
void page_free(void *page);

// How many pages are left.
size_t pages_available(void);
