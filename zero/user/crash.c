// Does something that isn't allowed. The kernel stops it, and everything else keeps
// running.
//
//   crash            reads the kernel's memory
//   crash null       reads through a null pointer
//   crash code       overwrites its own code
//   crash stack      runs instructions on its stack
//   crash kernel N   makes the kernel itself crash, for testing. N is 1, 2 or 3.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user.h"

int main(int argc, char **argv)
{
    const char *how = argc > 1 ? argv[1] : "";
    volatile uintptr_t address = 0x8000;

    if (strcmp(how, "kernel") == 0) {
        crash_kernel(argc > 2 ? atoi(argv[2]) : 1);
    } else if (strcmp(how, "null") == 0) {
        address = 0;
        (void)*(volatile int *)address;
    } else if (strcmp(how, "code") == 0) {
        address = (uintptr_t)main;
        *(volatile int *)address = 0;
    } else if (strcmp(how, "stack") == 0) {
        volatile uint32_t instruction = 0xE12FFF1E; // bx lr: return
        address = (uintptr_t)&instruction;
        ((void (*)(void))address)();
    } else {
        (void)*(volatile int *)address;
    }
    printf("That worked, which it shouldn't have.\n");
    return 0;
}
