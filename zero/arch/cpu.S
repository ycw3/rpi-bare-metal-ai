// ARM1176 operations that have to be written in assembly.

.syntax unified
.arm

.text

// void cpu_wait_for_interrupt(void)
//
// On this chip, the sleep instruction can misbehave if the CPU still has to fetch
// the instructions around it from main memory. Raspberry Pi's Linux kernel works
// around it by going through the code twice: the first pass only loads it into the
// instruction cache, and the second one sleeps. Aligning it to 32 bytes, the size
// of a cache line, keeps it together.
.global cpu_wait_for_interrupt
.balign 32
cpu_wait_for_interrupt:
    mov     r1, #2
1:  subs    r1, r1, #1
    nop
    mcreq   p15, 0, r1, c7, c10, 4  // finish all memory writes
    mcreq   p15, 0, r1, c7, c0, 4   // sleep
    nop
    nop
    nop
    bne     1b
    bx      lr

// void cpu_forget_instructions(void)
//
// Empties the instruction cache. According to ARM's erratum 411920, doing this
// once can fail on this CPU. Four times in a row, with interrupts blocked and at
// least 11 idle instructions after it, always works.
.global cpu_forget_instructions
cpu_forget_instructions:
    mov     r0, #0
    mrs     r1, cpsr
    cpsid   if
    mcr     p15, 0, r0, c7, c5, 0
    mcr     p15, 0, r0, c7, c5, 0
    mcr     p15, 0, r0, c7, c5, 0
    mcr     p15, 0, r0, c7, c5, 0
    msr     cpsr_c, r1
    .rept 11
    nop
    .endr
    mcr     p15, 0, r0, c7, c5, 6   // also empty the branch predictor
    mcr     p15, 0, r0, c7, c10, 4  // wait for all of that to finish
    mcr     p15, 0, r0, c7, c5, 4   // drop instructions that were already fetched
    bx      lr

// void mmu_enable(uint32_t *table)
.global mmu_enable
mmu_enable:
    push    {r4, lr}
    mov     r4, r0

    // The caches may hold anything after power-on. The data cache has not been in
    // use, so there is nothing in it to save.
    bl      cpu_forget_instructions
    mov     r0, #0
    mcr     p15, 0, r0, c7, c6, 0   // empty the data cache
    mcr     p15, 0, r0, c8, c7, 0   // forget all address translations
    mcr     p15, 0, r0, c7, c10, 4

    mov     r1, #1
    mcr     p15, 0, r1, c3, c0, 0   // domain 0: obey the permissions in the table
    mcr     p15, 0, r0, c2, c0, 2   // use one table for all addresses...
    mcr     p15, 0, r4, c2, c0, 0   // ...this one

    mrc     p15, 0, r1, c1, c0, 0
    orr     r1, r1, #(1 << 0)       // M: the MMU
    orr     r1, r1, #(1 << 2)       // C: the data cache
    orr     r1, r1, #(1 << 22)      // U: allow unaligned access to normal memory
    orr     r1, r1, #(1 << 23)      // XP: the table is in ARMv6 format
    bic     r1, r1, #(1 << 1)       // A: don't check that all accesses are aligned
    mcr     p15, 0, r1, c1, c0, 0
    mcr     p15, 0, r0, c7, c5, 4   // start using the new settings

    pop     {r4, pc}

// void mmu_set_table(uint32_t *table)
.global mmu_set_table
mmu_set_table:
    mov     r1, #0
    mcr     p15, 0, r1, c7, c10, 4  // finish writing to memory first
    mcr     p15, 0, r0, c2, c0, 0
    // fall through: everything it remembers is about the old table

// void cpu_forget_translations(void)
.global cpu_forget_translations
cpu_forget_translations:
    mov     r1, #0
    mcr     p15, 0, r1, c8, c7, 0   // address translations
    mcr     p15, 0, r1, c7, c5, 6   // the branch predictor also works by address
    mcr     p15, 0, r1, c7, c10, 4
    mcr     p15, 0, r1, c7, c5, 4
    bx      lr

// void cpu_switch_stack(uint32_t **save_sp, uint32_t *load_sp)
//
// C functions only expect r4 to r11 and lr to survive a call, so those are all that
// has to be kept. r3 is there to make it an even number, which keeps sp a multiple
// of 8.
.global cpu_switch_stack
cpu_switch_stack:
    push    {r3-r11, lr}
    str     sp, [r0]
    mov     sp, r1
    pop     {r3-r11, pc}
