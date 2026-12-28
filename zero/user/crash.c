// Tries to read the kernel's memory. The kernel stops it, and everything else keeps
// running.

#include <stdint.h>
#include <stdio.h>

int main(void)
{
    printf("Trying to read the kernel's memory...\n");
    int value = *(volatile int *)0x8000;
    printf("It worked, which it shouldn't have: %d\n", value);
    return 0;
}
