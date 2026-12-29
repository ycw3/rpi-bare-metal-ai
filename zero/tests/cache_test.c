// Tests kernel/card_cache.c on this computer, with a pretend card. The cache must never make a
// difference, except that the card is used less.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card_cache.h"
#include "hal.h"
#include "pages.h"

// Larger than the cache, and it doesn't end where a group of blocks does.
#define CARD_BLOCKS (48 * 1024 * 1024 / SDCARD_BLOCK_SIZE + 3)

static uint8_t (*card)[SDCARD_BLOCK_SIZE];
static int reads, pages_left, failures;
static bool writes_fail;
static uint32_t broken_block = UINT32_MAX; // can't be read

bool sdcard_read(uint32_t block, void *buffer)
{
    reads++;
    // A read that fails may have changed part of the buffer.
    memset(buffer, 0xEE, SDCARD_BLOCK_SIZE / 2);
    if (block >= CARD_BLOCKS || block == broken_block)
        return false;
    memcpy(buffer, card[block], SDCARD_BLOCK_SIZE);
    return true;
}

bool sdcard_write(uint32_t block, const void *buffer)
{
    if (block >= CARD_BLOCKS)
        return false;
    // So may a write.
    memcpy(card[block], buffer, writes_fail ? SDCARD_BLOCK_SIZE / 2 : SDCARD_BLOCK_SIZE);
    return !writes_fail;
}

void *page_alloc(void)
{
    return pages_left-- > 0 ? calloc(1, 4096) : NULL;
}

static void check(bool condition, const char *what)
{
    if (!condition) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static bool read_is_right(uint32_t block)
{
    uint8_t buffer[SDCARD_BLOCK_SIZE];
    return card_cache_read(block, buffer) && memcmp(buffer, card[block], sizeof buffer) == 0;
}

static void write_random(uint32_t block)
{
    uint8_t buffer[SDCARD_BLOCK_SIZE];
    for (size_t i = 0; i < sizeof buffer; i++)
        buffer[i] = rand();
    bool result = card_cache_write(block, buffer);
    check(result == !writes_fail, "the result of a write");
}

// Mostly a few blocks again and again, some of which need the same place in the cache.
static uint32_t random_block(void)
{
    uint32_t block = rand() % 200 + rand() % 3 * (16 * 1024 * 1024 / SDCARD_BLOCK_SIZE);
    return rand() % 10 ? block : (uint32_t)rand() % CARD_BLOCKS;
}

static void use_at_random(int count, const char *what)
{
    for (int i = 0; i < count && failures < 10; i++) {
        uint32_t block = random_block();
        writes_fail = rand() % 20 == 0;
        if (rand() % 3 == 0)
            write_random(block);
        else
            check(read_is_right(block), what);
    }
    writes_fail = false;
}

int main(void)
{
    card = malloc((size_t)CARD_BLOCKS * SDCARD_BLOCK_SIZE);
    for (size_t i = 0; i < (size_t)CARD_BLOCKS * SDCARD_BLOCK_SIZE; i += sizeof(int))
        *(int *)((uint8_t *)card + i) = rand();

    use_at_random(20000, "a read without any memory for the cache");
    pages_left = 100;
    use_at_random(20000, "a read with little memory");
    pages_left = 1000000;
    use_at_random(200000, "a read");

    check(read_is_right(5), "a block");
    reads = 0;
    for (int i = 0; i < 8; i++)
        check(read_is_right(i), "a block that should be in the cache");
    check(reads == 0, "the cache should not use the card for these");

    // The end of the card, and what is after it.
    uint8_t buffer[SDCARD_BLOCK_SIZE];
    check(read_is_right(CARD_BLOCKS - 1), "the last block");
    check(!card_cache_read(CARD_BLOCKS, buffer), "there is no block after the last one");

    // One bad block doesn't take away its neighbors.
    card_cache_empty();
    broken_block = 90003;
    check(read_is_right(90002) && read_is_right(90004), "the neighbors of a bad block");
    check(!card_cache_read(broken_block, buffer), "a bad block");
    broken_block = UINT32_MAX;
    check(read_is_right(90003), "a block that works again");

    // Another card.
    check(read_is_right(7), "a block of the first card");
    memset(card[7], 0x55, SDCARD_BLOCK_SIZE);
    card_cache_empty();
    check(read_is_right(7), "a block of the second card");

    printf("%s: cache test\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
