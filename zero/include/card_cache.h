// Remembers what is on the SD card. The card is slow, and programs read many things again and
// again: directories, the table that says where the parts of each file are, and headers when
// compiling. FatFs uses these two functions instead of the driver's.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// One block at a time, like sdcard_read() and sdcard_write(). These return false if something
// goes wrong.
bool card_cache_read(uint32_t block, void *buffer);
bool card_cache_write(uint32_t block, const void *buffer);

// Forgets everything. For when there may be another card.
void card_cache_empty(void);
