// The vector table, and the code that saves and restores registers around every
// trap.
//
// When something goes wrong, or an interrupt arrives, the CPU does only this:
//   - switches to a mode for that kind of trap, which has its own sp and lr
//   - puts the old pc (plus an offset) in that lr, and the old cpsr in spsr
//   - jumps to one of the eight entries below
// Saving everything else is up to us.

#include "arch/trap.h"

.syntax unified
.arm

.text

.macro trap_entry kind, offset
    // lr is past the instruction to resume at, by an amount that depends on the
    // kind of trap.
    .if \offset
    sub     lr, lr, #\offset
    .endif

    // Continue in supervisor mode, so that all traps share one stack. srsdb
    // ("store return state") pushes lr and spsr onto that mode's stack.
    srsdb   sp!, #0x13
    cpsid   if, #0x13

    push    {r0-r12, lr}
    sub     sp, sp, #8
    stmia   sp, {sp, lr}^           // ^ means user mode's sp and lr
    nop                             // required after using ^

    mov     r1, #\kind
    b       trap_common
.endm

trap_common:
    mov     r0, sp                  // the struct trap_frame

    // C expects sp to be a multiple of 8, but a trap can happen at any time. r4
    // is safe to use because C functions preserve it.
    and     r4, sp, #4
    sub     sp, sp, r4
    bl      trap_handler
    add     sp, sp, r4

.global trap_return
trap_return:
    // If the interrupted code was in the middle of changing a variable with ldrex and
    // strex, something else has run since. This makes its strex fail, so it tries again.
    clrex

    // The same steps in reverse.
    cpsid   if
    ldmia   sp, {sp, lr}^
    nop
    add     sp, sp, #8
    pop     {r0-r12, lr}
    rfeia   sp!                     // "return from exception": pops pc and cpsr

undefined:      trap_entry TRAP_UNDEFINED, 4
system_call:    trap_entry TRAP_SYSTEM_CALL, 0
prefetch_abort: trap_entry TRAP_PREFETCH_ABORT, 4
data_abort:     trap_entry TRAP_DATA_ABORT, 8
interrupt:      trap_entry TRAP_INTERRUPT, 4
unexpected:     b unexpected

.balign 32
vector_table:
    b       unexpected              // reset
    b       undefined
    b       system_call
    b       prefetch_abort
    b       data_abort
    b       unexpected              // not used by the CPU
    b       interrupt
    b       unexpected              // fast interrupt, which we never turn on

.global trap_init
trap_init:
    ldr     r0, =vector_table
    mcr     p15, 0, r0, c12, c0, 0  // vector base address register
    bx      lr
