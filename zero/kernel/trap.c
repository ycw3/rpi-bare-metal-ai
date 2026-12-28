#include "arch/trap.h"

#include "arch/cpu.h"
#include "hal.h"
#include "kprintf.h"
#include "panic.h"
#include "process.h"
#include "signals.h"
#include "syscall.h"

// The fault status register's explanation, in words.
static const char *fault_reason(uint32_t status)
{
    switch ((status & 0xF) | (status >> 6 & 0x10)) { // bit 4 is kept in bit 10
    case 0x01: return "address not aligned";
    case 0x05:
    case 0x07: return "nothing is mapped there";
    case 0x0D:
    case 0x0F: return "not allowed";
    case 0x08: return "the hardware reported an error";
    default:   return "other reason";
    }
}

static void print_cause(const struct trap_frame *frame, unsigned kind)
{
    uint32_t status;

    switch (kind) {
    case TRAP_UNDEFINED:
        kprintf("undefined instruction 0x%08lx", (unsigned long)*(uint32_t *)frame->pc);
        break;
    case TRAP_SYSTEM_CALL:
        kprintf("unexpected system call");
        break;
    case TRAP_PREFETCH_ABORT:
        kprintf("tried to run code at 0x%08lx: %s", (unsigned long)frame->pc,
                fault_reason(cpu_fetch_fault_status()));
        break;
    case TRAP_DATA_ABORT:
        status = cpu_data_fault_status();
        kprintf("tried to %s address 0x%08lx: %s", status & (1 << 11) ? "write" : "read",
                (unsigned long)cpu_data_fault_address(), fault_reason(status));
        break;
    }
}

static void print_registers(const struct trap_frame *frame)
{
    for (int i = 0; i < 13; i++)
        kprintf("%sr%-2d 0x%08lx", i % 4 == 0 ? "\n  " : "  ", i,
                (unsigned long)frame->r[i]);
    kprintf("\n  sp  %p  lr  0x%08lx  pc  0x%08lx  cpsr 0x%08lx\n",
            (void *)(frame + 1), // the frame was pushed onto the stack in use
            (unsigned long)frame->svc_lr, (unsigned long)frame->pc,
            (unsigned long)frame->cpsr);
}

static void report_kernel_crash(const struct trap_frame *frame, unsigned kind)
{
    kprintf("\n*** Kernel crash: ");
    print_cause(frame, kind);
    print_registers(frame);
    kprintf("To see where: make where ADDR=0x%08lx\n", (unsigned long)frame->pc);
    halt();
}

void trap_handler(struct trap_frame *frame, unsigned kind)
{
    bool from_program = (frame->cpsr & MODE_MASK) == MODE_USER;

    if (kind == TRAP_INTERRUPT) {
        interrupts_dispatch();
    } else if (!from_program) {
        report_kernel_crash(frame, kind);
    } else if (kind == TRAP_SYSTEM_CALL) {
        cpu_interrupts_allow();
        frame->r[0] = system_call(frame);
        cpu_interrupts_block();
    } else {
        // Only this program is broken, so stop it and carry on.
        kprintf("\n%s[%d] was stopped: ", current->name, current->pid);
        print_cause(frame, kind);
        kprintf(" (at 0x%08lx)\n", (unsigned long)frame->pc);
        process_end(kind == TRAP_UNDEFINED ? SIGILL : SIGSEGV);
    }

    // The kernel itself is never interrupted by another process. Switching happens
    // here, on the way back to a program, or when a process has to wait.
    if (from_program)
        process_before_resuming();
}
