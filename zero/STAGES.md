# From print to POSIX, in stages

Each stage is one commit whose subject starts with "Stage N", and each one builds,
runs and passes its tests. To see what a stage changed, find it with
`git log --oneline` and run `git show` on it. To run it, `git checkout` it.

## Stage 1: exceptions

**What it adds.** When the CPU can't carry on, it jumps to one of eight fixed
entries, the vector table. Ours save the registers and print what happened.

**Read it in this order**

1. `arch/trap.h`: the kinds of trap, and what gets saved.
2. `arch/vectors.S`: the table at the bottom, then `trap_entry`, then
   `trap_common`.
3. `kernel/trap.c`: the crash report.

**The idea to take away.** `struct trap_frame` holds everything needed to resume
the interrupted code. Interrupts, system calls and switching between programs are
all built on it.

**Try it.** Type `!`, then run `make where ADDR=` with the address it prints.

## Stage 2: interrupts

**What it adds.** The main loop no longer keeps asking whether a key was pressed or
time has passed. The CPU sleeps, and the devices wake it.

**Read it in this order**

1. `board/interrupts.c`: which device wants attention?
2. `board/timer.c`, from `handle_alarm()` down: a tick, 100 times a second.
3. `board/uart.c`, from `handle_interrupt()` down: characters arriving.
4. `kernel/console.c`: the buffer between the interrupt and the reader.

**The idea to take away.** An interrupt can arrive between any two instructions.
Look at `console_getc()`: it blocks interrupts while it checks the buffer, because
otherwise a key could arrive just after the check and just before the sleep.

**Try it.** In `make run`, look at how much CPU QEMU uses, compared with the version
before this one.
