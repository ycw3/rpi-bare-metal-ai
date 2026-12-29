#include "card_cache.h"

#include <stddef.h>

#include "arch/mmu.h"
#include "hal.h"
#include "kstring.h"
#include "pages.h"

// The card's blocks in groups that fill one page of memory. Files are usually read from start
// to end, so if a program wants one block of a group, it will want the others soon.
#define GROUP_SIZE (PAGE_SIZE / SDCARD_BLOCK_SIZE)

// Each group has only one place where it can be. That makes it easy to find. When another group
// needs the same place, it replaces the one before. All places together are 16 MB, but none has
// any memory until it is used.
#define PLACES 4096

static struct place {
    uint8_t *page;  // or NULL
    uint32_t group; // which one it is. Only means something if...
    bool is_valid;  // ...the page really has all of its contents
} places[PLACES];

static struct place *find_place(uint32_t block)
{
    return &places[block / GROUP_SIZE % PLACES];
}

static bool has_block(const struct place *place, uint32_t block)
{
    return place->is_valid && place->group == block / GROUP_SIZE;
}

static uint8_t *find_contents(const struct place *place, uint32_t block)
{
    return place->page + block % GROUP_SIZE * SDCARD_BLOCK_SIZE;
}

static bool load(struct place *place, uint32_t block)
{
    if (!place->page)
        place->page = page_alloc();
    if (!place->page)
        return false;
    place->is_valid = false;
    place->group = block / GROUP_SIZE;
    for (uint32_t i = 0; i < GROUP_SIZE; i++) {
        if (!sdcard_read(place->group * GROUP_SIZE + i, place->page + i * SDCARD_BLOCK_SIZE))
            return false;
    }
    place->is_valid = true;
    return true;
}

bool card_cache_read(uint32_t block, void *buffer)
{
    struct place *place = find_place(block);
    // If there is no memory left, or if one of the other blocks can't be read, which may be
    // because the card ends there, this one may still be fine.
    if (!has_block(place, block) && !load(place, block))
        return sdcard_read(block, buffer);
    memcpy(buffer, find_contents(place, block), SDCARD_BLOCK_SIZE);
    return true;
}

// Writes go to the card right away. If they waited here, they would be lost when someone turns
// off the Pi.
bool card_cache_write(uint32_t block, const void *buffer)
{
    struct place *place = find_place(block);
    bool success = sdcard_write(block, buffer);
    if (has_block(place, block)) {
        if (success)
            memcpy(find_contents(place, block), buffer, SDCARD_BLOCK_SIZE);
        else
            place->is_valid = false; // nobody knows what is on the card now
    }
    return success;
}

void card_cache_empty(void)
{
    for (size_t i = 0; i < PLACES; i++)
        places[i].is_valid = false;
}
