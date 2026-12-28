#include "pages.h"

#include <stdbool.h>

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

// How many users each page has, apart from the first. A program can map the same page many
// thousand times, so a small type would not do. The Pi has 512 MB.
#define MAX_PAGES (512u * 1024 * 1024 / PAGE_SIZE)
static uint32_t other_users[MAX_PAGES];

static uintptr_t first_page;

void pages_init(uintptr_t start, uintptr_t end)
{
    first_page = unused = PAGE_ROUND_UP(start);
    unused_end = PAGE_ROUND_DOWN(end);
}

static bool is_ours(const void *page)
{
    return (uintptr_t)page >= first_page && (uintptr_t)page < unused_end;
}

void page_share(void *page)
{
    if (is_ours(page))
        other_users[(uintptr_t)page / PAGE_SIZE]++;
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
    if (!is_ours(page))
        return;
    uint32_t *others = &other_users[(uintptr_t)page / PAGE_SIZE];
    if (*others > 0) {
        --*others;
        return;
    }

    struct free_page *free = page;
    free->next = returned;
    returned = free;
    returned_count++;
}

size_t pages_available(void)
{
    return returned_count + (unused_end - unused) / PAGE_SIZE;
}
