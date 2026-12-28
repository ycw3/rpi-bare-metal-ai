#include "board/mmio.h"

#include "hal.h"

bool mmio_wait(uint32_t addr, uint32_t mask, uint32_t expected, uint32_t timeout_us)
{
    uint64_t start = timer_us();
    while ((mmio_read(addr) & mask) != expected) {
        if (timer_us() - start > timeout_us)
            return false;
    }
    return true;
}
