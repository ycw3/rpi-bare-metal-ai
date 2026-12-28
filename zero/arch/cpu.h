// ARM1176-specific helpers.
#pragma once

#include <stdint.h>

// Data memory barrier: memory accesses before it complete before any after it.
// ARMv6 has no "dmb" instruction, so this is a coprocessor write.
static inline void cpu_dmb(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 5" : : "r"(0) : "memory");
}

// Data synchronization barrier: stronger than cpu_dmb(). Nothing at all runs until
// every earlier memory access, including cache operations, has finished.
static inline void cpu_dsb(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
}

// Main ID register: identifies the CPU model. An ARM1176 reads 0x41_fb76_.
static inline uint32_t cpu_id(void)
{
    uint32_t id;
    __asm__("mrc p15, 0, %0, c0, c0, 0" : "=r"(id));
    return id;
}

// Why the last abort happened, and the address it was about. The first pair is
// for reads and writes, the second for fetching instructions.
static inline uint32_t cpu_data_fault_status(void)
{
    uint32_t status;
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(status));
    return status;
}

static inline uint32_t cpu_data_fault_address(void)
{
    uint32_t address;
    __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(address));
    return address;
}

static inline uint32_t cpu_fetch_fault_status(void)
{
    uint32_t status;
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(status));
    return status;
}

// The thread pointer: a register that programs can read, but only the kernel can change.
// The CPU doesn't use it. See sys_set_tls() in kernel/syscall.c.
static inline void cpu_set_thread_pointer(uint32_t value)
{
    __asm__ volatile("mcr p15, 0, %0, c13, c0, 3" : : "r"(value));
}

// Interrupts are blocked while the kernel starts. cpu_interrupts_block() also
// returns whether they were on, so that code which needs them off for a moment can
// put things back as they were:
//
//     uint32_t before = cpu_interrupts_block();
//     ...
//     cpu_interrupts_restore(before);
#define CPSR_INTERRUPTS_BLOCKED (1u << 7)

static inline uint32_t cpu_interrupts_block(void)
{
    uint32_t cpsr;
    __asm__ volatile("mrs %0, cpsr\n\tcpsid i" : "=r"(cpsr) : : "memory");
    return cpsr & CPSR_INTERRUPTS_BLOCKED;
}

static inline void cpu_interrupts_restore(uint32_t before)
{
    if (!(before & CPSR_INTERRUPTS_BLOCKED))
        __asm__ volatile("cpsie i" : : : "memory");
}

static inline void cpu_interrupts_allow(void)
{
    __asm__ volatile("cpsie i" : : : "memory");
}

// Sleeps until a device asks for attention. This works even while interrupts are
// blocked, which avoids a trap: if you check for work, find none, and an interrupt
// arrives before you fall asleep, you wake up straight away.
void cpu_wait_for_interrupt(void);

// Turns on the MMU, using this translation table, and the data cache.
void mmu_enable(uint32_t *table);

// Switches to another translation table.
void mmu_set_table(uint32_t *table);

// The MMU remembers recent translations. This makes it look at the table again,
// which is needed after removing or changing an entry, but not after adding one.
void cpu_forget_translations(void);

// Switches from one process's kernel stack to another's. It saves the registers on
// the current stack, stores the stack pointer in *save_sp, and continues from
// load_sp. The call "returns" when some later cpu_switch_stack() loads what this
// one saved.
void cpu_switch_stack(uint32_t **save_sp, uint32_t *load_sp);

// What cpu_switch_stack() pushes: r3 to r11, and lr at the end.
#define SWITCH_REGISTERS 10
