#include "pages.h"

#include "arch/mmu.h"
#include "kstring.h"

// Pages that were used and given back. The first bytes of each one point to the
// next, so the list needs no memory of its own.
struct free_page {
    struct free_page *next;
};
static struct free_page *returned;
static size_t returned_count;

// Memory that has never been used. Taking pages from here one at a time saves
// putting all 100,000 or so on the list when the kernel starts.
static uintptr_t unused, unused_end;

void pages_init(uintptr_t start, uintptr_t end)
{
    unused = PAGE_ROUND_UP(start);
    unused_end = PAGE_ROUND_DOWN(end);
}

void *page_alloc(void)
{
    void *page;
    if (returned) {
        page = returned;
        returned = returned->next;
        returned_count--;
    } else if (unused < unused_end) {
        page = (void *)unused;
        unused += PAGE_SIZE;
    } else {
        return NULL;
    }
    return memset(page, 0, PAGE_SIZE);
}

void page_free(void *page)
{
    struct free_page *free = page;
    free->next = returned;
    returned = free;
    returned_count++;
}

size_t pages_available(void)
{
    return returned_count + (unused_end - unused) / PAGE_SIZE;
}
