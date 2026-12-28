// Kernel entry point for the ARM1176 (ARMv6, 32-bit).
//
// The GPU firmware loads kernel.img at 0x8000 and jumps to its first byte with
// the MMU and data cache off. C needs a stack and a zeroed .bss before it runs.

.syntax unified
.arm

.section ".text.boot", "ax"
.global _start
_start:
    cpsid   if, #0x13               // supervisor mode, IRQ and FIQ masked

    ldr     sp, =__stack_top

    ldr     r0, =__bss_start        // both ends are 4-byte aligned (linker.ld)
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    bl      kernel_main

2:  mov     r0, #0                  // kernel_main should not return; if it
    mcr     p15, 0, r0, c7, c0, 4   // does, sleep (wait for interrupt) forever
    b       2b
