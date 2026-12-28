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
