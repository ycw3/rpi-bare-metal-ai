#include "arch/trap.h"

#include "arch/cpu.h"
#include "hal.h"
#include "kprintf.h"
#include "panic.h"
#include "process.h"
#include "screen.h"
#include "syscall.h"

// The fault status register says what went wrong.
#define FAULT_NOT_ALIGNED 0x01
#define FAULT_NO_SECTION  0x05
#define FAULT_NO_PAGE     0x07

static unsigned fault_kind(uint32_t status)
{
    return (status & 0xF) | (status >> 6 & 0x10); // bit 4 is kept in bit 10
}

static const char *fault_reason(uint32_t status)
{
    switch (fault_kind(status)) {
    case FAULT_NOT_ALIGNED: return "address not aligned";
    case FAULT_NO_SECTION:
    case FAULT_NO_PAGE: return "nothing is mapped there";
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
    screen_take_back();
    kprintf("\n*** Kernel crash: ");
    print_cause(frame, kind);
    print_registers(frame);
    kprintf("To see where: make where ADDR=0x%08lx\n", (unsigned long)frame->pc);
    halt();
}

// Lets the program deal with its mistake, if it wants to. Otherwise it is stopped, and
// everything else carries on.
static void handle_program_fault(struct trap_frame *frame, unsigned kind)
{
    int signal = SIGSEGV, reason = SEGV_ACCERR;
    uintptr_t address = kind == TRAP_DATA_ABORT ? cpu_data_fault_address() : frame->pc;
    uint32_t status = kind == TRAP_DATA_ABORT ? cpu_data_fault_status()
                                              : cpu_fetch_fault_status();
    if (kind == TRAP_UNDEFINED) {
        signal = SIGILL;
        reason = ILL_ILLOPC;
    } else if (fault_kind(status) == FAULT_NOT_ALIGNED) {
        signal = SIGBUS;
        reason = BUS_ADRALN;
    } else if (fault_kind(status) == FAULT_NO_SECTION || fault_kind(status) == FAULT_NO_PAGE) {
        reason = SEGV_MAPERR;
    }
    if (signal_fault(frame, signal, reason, address))
        return;

    kprintf("\n%s[%d] was stopped: ", current->name, current->pid);
    print_cause(frame, kind);
    kprintf(" (at 0x%08lx)\n", (unsigned long)frame->pc);
    process_end(signal);
}

void trap_handler(struct trap_frame *frame, unsigned kind)
{
    bool from_program = (frame->cpsr & MODE_MASK) == MODE_USER;
    bool was_interrupted = false;

    if (kind == TRAP_INTERRUPT) {
        interrupts_dispatch();
    } else if (!from_program) {
        report_kernel_crash(frame, kind);
    } else if (kind == TRAP_SYSTEM_CALL) {
        cpu_interrupts_allow();
        was_interrupted = !system_call(frame);
        cpu_interrupts_block();
        if (was_interrupted) // go back to the svc instruction, to make the call again
            frame->pc -= frame->cpsr & CPSR_THUMB ? 2 : 4;
    } else if (kind == TRAP_DATA_ABORT && process_grow_stack(cpu_data_fault_address())) {
        // Now there is something. The program goes back to the same instruction, and never
        // finds out.
    } else {
        handle_program_fault(frame, kind);
    }

    // The kernel itself is never interrupted by another thread. Switching happens
    // here, on the way back to a program, or when a thread has to wait.
    if (from_program)
        process_before_resuming(frame, was_interrupted);
}
