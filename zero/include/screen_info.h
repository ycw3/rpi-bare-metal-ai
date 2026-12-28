// How programs use the screen. Shared by the kernel and the programs.
//
// A program that opens /dev/screen gets the whole screen until it closes the file. It asks
// for the size with ioctl(), and then uses mmap() to get at the pixels. Each one is a number
// of 32 bits, 0x00RRGGBB, and the rows follow each other from top to bottom.
//
// Writing to this memory is fast, but reading from it is very slow.
#pragma once

#include <stdint.h>

#define SCREEN_GET_INFO 0x5301 // for ioctl(), with a struct screen_info *

struct screen_info {
    uint32_t width, height; // in pixels
    uint32_t stride;        // pixels from the start of one row to the next
    uint32_t size;          // of all of it, in bytes, for mmap()
};
