// Where every program starts. The kernel has already set up its stack and zeroed its
// .bss. On the stack it left argc, then the addresses of the arguments and a 0, then those
// of the environment and a 0, and then more that we don't use.

.syntax unified
.arm

.text
.global _start
_start:
    ldr     r0, [sp]                // argc
    add     r1, sp, #4              // argv
    add     r2, r1, r0, lsl #2      // the environment: after argc addresses...
    add     r2, r2, #4              // ...and the 0
    ldr     r3, =environ
    str     r2, [r3]
    bl      main
    bl      exit                    // with main's return value, still in r0
