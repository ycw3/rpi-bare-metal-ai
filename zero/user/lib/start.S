// Where every program starts. The kernel has already set up its stack, zeroed its
// .bss, and put argc in r0, argv in r1 and the environment in r2.

.syntax unified
.arm

.text
.global _start
_start:
    ldr     r3, =environ
    str     r2, [r3]
    bl      main
    bl      exit                    // with main's return value, still in r0
