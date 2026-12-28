// Traps: every way the CPU can be pulled out of what it was doing and into the
// kernel. A crash, a system call and an interrupt all arrive the same way.
#pragma once

// Which entry in the vector table was used.
#define TRAP_UNDEFINED      0 // tried to run something that isn't an instruction
#define TRAP_SYSTEM_CALL    1 // ran an "svc" instruction
#define TRAP_PREFETCH_ABORT 2 // tried to run code at an address it can't use
#define TRAP_DATA_ABORT     3 // tried to read or write an address it can't use
#define TRAP_INTERRUPT      4 // a device wants attention

#ifndef __ASSEMBLER__

#include <stdint.h>

// Everything needed to resume what was interrupted. vectors.S builds this on the
// stack, so the order here has to match the order there.
struct trap_frame {
    uint32_t user_sp, user_lr;
    uint32_t r[13];  // r0 to r12
    uint32_t svc_lr; // the kernel's lr
    uint32_t pc;     // where to resume
    uint32_t cpsr;   // CPU mode and flags to resume with
};

// The CPU mode is in the low bits of cpsr.
#define MODE_MASK 0x1Fu
#define MODE_USER 0x10u

#define CPSR_THUMB (1u << 5) // the program uses the short "Thumb" instructions

// What cpsr should be when a program starts: user mode, with interrupts allowed.
// Fast interrupts stay blocked, since we don't use them. So do "imprecise aborts",
// late error reports from the hardware: one may be left over from before the kernel
// started, and the first program would get the blame.
#define CPSR_PROGRAM_START (MODE_USER | 1u << 6 | 1u << 8)

// Tells the CPU where the vector table is.
void trap_init(void);

// Called by vectors.S for every trap. Defined in kernel/trap.c. Returning from it
// resumes whatever the frame describes.
void trap_handler(struct trap_frame *frame, unsigned kind);

// Resumes the trap frame at the top of the stack. This is never called from C, but
// a new process starts here, as if it were returning from a trap.
void trap_return(void);

#endif
