// Signals: telling a process that something happened. The program can choose, for each
// signal, to have a function called, to ignore it, or to let it have its usual effect,
// which for most of them is that the process ends.
//
// The numbers have the same values as in Linux.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "arch/trap.h"

struct process;

#define SIGHUP   1  // the terminal is gone
#define SIGINT   2  // Ctrl-C
#define SIGILL   4  // ran something that isn't an instruction
#define SIGBUS   7  // used an address that isn't aligned
#define SIGKILL  9  // ends the process, no matter what
#define SIGSEGV  11 // used an address it shouldn't have
#define SIGPIPE  13 // wrote to a pipe that nobody reads any more
#define SIGALRM  14 // the time that it asked for with alarm() has passed
#define SIGCHLD  17 // a child has ended
#define SIGCONT  18 // these five are for stopping processes and continuing them later,
#define SIGSTOP  19 // which we don't support
#define SIGTSTP  20
#define SIGTTIN  21
#define SIGTTOU  22
#define SIGURG   23
#define SIGWINCH 28

#define SIGNAL_COUNT 65 // they go from 1 to 64

// Sends a signal to a process. One of its threads will deal with it. Returns false if the
// process ignores it. Interrupts must be blocked.
bool signal_send(struct process *process, int signal);

// Whether the current thread has to deal with a signal before it does anything else.
bool signal_is_waiting(void);

// For system calls that wait and let the program choose which signals can end that. The change
// lasts until the program's function for a signal is called, or until the second function. Call
// that one if no signal has arrived.
void signals_block_for_now(uint64_t blocked);
void signals_block_as_before(void);

// Called on the way back to a program, with interrupts blocked. Makes the program call its
// functions for the signals that have arrived, or ends the process.
//
// was_interrupted means that the program was in a system call that had to stop for a signal.
// The frame says to make the call again. If that isn't what the program wants, this
// changes the frame so that the call returns EINTR.
void signals_handle(struct trap_frame *frame, bool was_interrupted);

// For when the program did something that it can't continue after. address is what it was
// about. Returns false if the program has no function for this.
bool signal_fault(struct trap_frame *frame, int signal, int reason, uintptr_t address);

// For a process that starts another program. The functions of the old one are gone.
void signals_forget_handlers(void);
