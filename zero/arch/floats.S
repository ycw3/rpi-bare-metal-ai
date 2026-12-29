// The floating-point unit. See floats.h.

.syntax unified
.arm
.fpu vfpv2

#define UNIT_ON (1 << 30) // in fpexc, the register that controls the unit

.text

// void floats_init(void)
.global floats_init
floats_init:
    mrc     p15, 0, r0, c1, c0, 2
    orr     r0, r0, #(0xF << 20)    // let everyone use coprocessors 10 and 11: the unit
    mcr     p15, 0, r0, c1, c0, 2
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 4   // start using the new setting
    mov     r0, #UNIT_ON
    vmsr    fpexc, r0
    // fall through

// void floats_reset(void)
.global floats_reset
floats_reset:
    ldr     r0, =initial_floats
    // fall through

// void floats_load(const struct floats *from)
.global floats_load
floats_load:
    ldr     r1, [r0], #8
    vmsr    fpscr, r1
    vldmia  r0, {d0-d15}
    bx      lr

// void floats_save(struct floats *to)
.global floats_save
floats_save:
    // If a program has changed the settings below, the unit may be waiting for someone to
    // finish a calculation. Until this makes it forget that, it refuses to do anything else.
    mov     r1, #UNIT_ON
    vmsr    fpexc, r1

    vmrs    r1, fpscr
    str     r1, [r0], #8
    vstmia  r0, {d0-d15}
    bx      lr

.section .rodata

// This CPU can't do everything that the standard for fractions, IEEE 754, asks for. It
// stops at the rare cases and expects the kernel to calculate the result. With these two
// settings, which ARM calls "RunFast", it never does. Instead, numbers closer to zero than
// about 1e-308 (1e-38 for float) become zero, and all results that are "not a number" look
// the same. QEMU can do everything, so there it makes no difference whether this is right.
.balign 8
initial_floats:
    .word   1 << 24 | 1 << 25, 0
    .fill   16, 8, 0
