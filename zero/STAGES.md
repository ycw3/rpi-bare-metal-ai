# From print to POSIX, in stages

Each stage is one commit whose subject starts with "Stage N", and each one builds and
runs. If a "Stage N fix" follows, use that one. To see what a stage changed, find it with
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

The commit after it ("Stage 2 fix") matters only on the real chip, whose sleep
instruction needs special care.

`set_next_alarm()` in `board/timer.c` got its present form later, in "Fix the timer
stopping for good after a delay". The commit message explains a mistake that is easy to
make and hard to find.

## Stage 3: memory

**What it adds.** The MMU and the data cache are on, each area of memory has its own
permissions, and there is a way to get memory while the kernel runs.

**Read it in this order**

1. `arch/mmu.h`: the memory map, in a comment.
2. `arch/mmu.c`: how that map becomes a table the CPU understands.
3. `arch/cpu.S`, `mmu_enable`: turning it on.
4. `kernel/pages.c`: handing out memory, 4 KB at a time.
5. `arch/cache.h`, then how `board/mailbox.c` uses it.

**The idea to take away.** Every address the CPU uses now goes through a table. For
the kernel, that table changes nothing about where things are, only what is allowed.
In the next stage, each program gets a table of its own.

**Try it.** `!2` reads through a null pointer and `!3` overwrites the kernel's code.
Before this stage, neither was caught.

**On the real Pi.** This is the stage where QEMU is the least help. It has no caches,
so it can't show a missing flush, and it is less strict about how the MMU is turned
on. If the kernel freezes after printing the `memory` line, the problem is in
`mmu_init()`.

## Stage 4: processes and system calls

**What it adds.** Programs that are compiled separately from the kernel, run in user
mode with memory of their own, and ask the kernel for everything else.

**Read it in this order**

1. `user/count.c`, then `write()` in `user/lib/syscalls.c`: a system call from the
   program's side.
2. `kernel/trap.c`, from `trap_handler()` down, then `kernel/syscall.c`: the same
   call from the kernel's side.
3. `arch/mmu.c`, from `set_entry()` down: a program's memory.
4. `kernel/elf.c`: from a file to a program in memory.
5. `kernel/process.c`, starting with `process_create()`, then `switch_to_next()`.
6. `cpu_switch_stack` in `arch/cpu.S`: four instructions that change which process
   is running.
7. `kernel/tty.c`: waiting for a line of input while other processes run.

**The idea to take away.** Every process has two stacks: one for the program, and one
for when the kernel works on its behalf. Switching processes means switching kernel
stacks. `process_create()` makes a new process by filling in a stack that looks as if
it had been switched away from just before its first instruction.

**Try it.** Change the address in `user/crash.c`: 0 is a null pointer, and writing to
the address of `main` tries to change the program's own code.

## Stage 5: files

**What it adds.** Everything a program reads and writes is now a file: the terminal,
a filesystem in memory, and the programs themselves, which are in `/bin`.

**Read it in this order**

1. `user/files.c`: what programs can do now.
2. `include/file.h`: the interface that all kinds of files follow.
3. `kernel/devices.c`: the simplest example of it.
4. `kernel/file.c`: finding the right filesystem, and what is the same for all files.
5. `kernel/ramfs.c`: a real filesystem.
6. `kernel/syscall.c`: from a number to a `struct file`.
7. `kernel/tar.c`: where the first files come from.

**The idea to take away.** `read()` doesn't know what it's reading from. It follows a
pointer to a function that the filesystem provided. That is how the next stage can
add the SD card, and the one after it pipes, without changing a single program.

**Try it.** Add a file to `user/files/`, and print it from `user/files.c`.

## Stage 6: the SD card

**What it adds.** The files on the SD card are at `/sd`, and can be read and changed.

**Read it in this order**

1. `user/card.c`: nothing in it is new, except that the paths start with `/sd`.
2. `kernel/fatfs.c`: our file interface on one side, the FatFs library on the other.
3. `board/sdcard.c`, from the bottom up: reading a block, sending a command, then
   everything it takes to get the card started.
4. `tools/make_card.c`: the same FatFs library, running on your computer.

**The idea to take away.** There are three layers, and each one only knows the next.
A filesystem turns files into numbered blocks, a driver turns blocks into commands,
and the controller turns commands into signals on the wires.

**Try it.** Run `make run` twice. The count goes up, because it is kept in
`build/card.img`. The SD card driver uses one data wire and one block at a time. Using
four wires, or many blocks per command, makes it several times faster.

**On the real Pi.** `/sd` is the card you booted from, and programs can change it.
QEMU's SD card is much more forgiving than a real one, so use a card with nothing
important on it.

## Stage 7: fork, exec, wait, pipes and a shell

**What it adds.** Processes can start other processes and connect them, which is all
it takes to write a shell. The kernel starts only one program, `/bin/init`.

**Read it in this order**

1. `run_pipeline()` in `user/sh.c`: how a shell uses `fork`, `exec`, `dup2`, `pipe` and
   `wait`. Everything else in this stage exists to make this function work.
2. `process_fork()` and `process_execute()` in `kernel/process.c`.
3. `process_end()` and `process_wait_for_child()`: why a process that has ended stays
   around until its parent asks about it.
4. `kernel/pipe.c`: two processes waiting for each other.
5. `process_signal()`, and `add_key()` in `kernel/tty.c`: what Ctrl-C does.
6. `user/init.c`: the ancestor of every process.

**The idea to take away.** `fork` makes a copy of the process and `exec` replaces its
program. They are separate so that the shell can change things in between, such as
where the output goes. The program that is started never needs to know.

**Try it.** Type `help` for the list of commands. Then add one: any `.c` file in
`user/` becomes a program in `/bin`. `fork` copies all of the program's memory, though
usually `exec` throws the copy away right after. Real systems copy a page only when
one of the two writes to it. `mmu_table_copy()` is the place to start.

## Stage 8: newlib

**What it adds.** Programs are ordinary C now. They have `printf`, `malloc`, `fopen`,
`qsort` and the rest of the C library.

**Read it in this order**

1. `user/lib/syscalls.c`: the twenty or so functions that newlib is built on. Most of
   them are a single line.
2. `process_set_heap_end()` in `kernel/process.c`: where `malloc` gets its memory.
3. `user/sort.c`: a normal C program that happens to run on this system.
4. `user/posixtest.c`: what POSIX promises, as a list of checks.
5. `user/fuzz.c`, then `copy_to_program()` in `kernel/syscall.c`: a program that tries
   to crash the kernel, and a mistake that it found.

**The idea to take away.** The kernel doesn't know what `printf` is. The C library
turns it into `write`, just as `malloc` becomes "move the end of my heap". The small
interface between the two is what POSIX describes.

**Try it.** `ls /bin | sort | head 3`, `mandelbrot`, or `posixtest /tmp`. To run a
program from the card without rebuilding the kernel, copy its `.elf` file from
`build/user/` to a `bin` directory on the card, without the `.elf` at the end.

## Stage 9: a USB keyboard

**What it adds.** You can type on a keyboard that is plugged into the Pi, directly or
through a hub, and plug it in and out at any time.

**Read it in this order**

1. `kernel/keyboard.c`: from "these keys are down" to characters.
2. `find_keyboard()` in `kernel/usb.c`: how a computer finds out what was just plugged
   in. All it knows at first is that there is something at address 0.
3. `usb_control()` and `usb_poll()` in `board/usb_controller.c`: the two ways of talking
   to a device.
4. `watch()` in `kernel/usb.c`, and `process_start_kernel()`: a part of the kernel that
   runs as a process, because it spends its time waiting.

**The idea to take away.** USB devices never speak unless they are asked. When you press
a key, nothing happens until the kernel's next question, up to a hundredth of a second
later.

**Try it.** Hold a key and look for `REPEAT_DELAY`. Or change the layout: the tables in
`kernel/keyboard.c` are for American keyboards.

**On the real Pi.** All of this runs at the two slower speeds of USB. A keyboard needs no
more, and it avoids a special protocol for slow devices behind fast hubs, which QEMU
can't test.

## Stage 10: Linux's interface

**What it adds.** Programs talk to the kernel exactly as they would to Linux: the same
numbers for the system calls, the same structures, the same errors, and the same things on
the stack when a program starts. Nothing new is possible yet. The next stage is what this is
for.

**Read it in this order**

1. `include/syscalls.h` and `include/linux.h`: the interface.
2. `system_call()` in `kernel/syscall.c`: which function handles which call.
3. `kernel/file_calls.c`, starting with `for_each_part()` and `sys_getdents64()`.
4. `kernel/user_memory.c`: using addresses that a program made up.
5. `arguments_finish()` in `kernel/process.c`: what a program finds when it starts.
6. `load_segment()` in `kernel/elf.c`: segments that start in the middle of a page.

**The idea to take away.** POSIX says what `open()` does in C. It doesn't say how the C
library asks the kernel, so every system has its own way. A C library is written for one or
more of those. Using the interface of a system that already has many programs means that we
can use its C library too, without changing it.

**Try it.** Compare `include/syscalls.h` with the version before this one. Then look at
`user/lib/syscalls.c`: newlib isn't written for Linux, so it needs some translation now.

## Stage 11: musl

**What it adds.** Programs use musl, a complete C library that many Linux systems are built
on. It is the original source code, without any changes. For that, programs can now ask for
memory anywhere, not only at the end of the heap, and there are a dozen more system calls.

**Read it in this order**

1. `user/posixtest.c`, `test_memory()`: what programs can do with memory now.
2. `kernel/memory_calls.c`: `sys_brk()` for small things, `sys_mmap2()` for large ones.
3. `program_page_flags()` and `mmu_protect()` in `arch/mmu.c`: memory that nobody may use is
   useful too, to catch mistakes.
4. `user/program.ld`: what a C library needs from a program besides code and data.
5. The rules for `MUSL_LIBRARY` and the programs in the `Makefile`.

**The idea to take away.** In stage 8, twenty functions of our own connected the C library
to the kernel. They are gone, and nothing took their place, because the kernel now does what
the library expects. That is what an interface that many systems share is good for.

**Try it.** Unpack `third_party/musl/musl-1.2.6.tar.gz` and follow `puts()` from
`src/stdio/puts.c` down to the `svc` instruction in `arch/arm/syscall_arch.h`.

## Stage 12: signal handlers

**What it adds.** A program can have one of its functions called when a signal arrives:
when the user presses Ctrl-C, when a child ends, when some time has passed, or when the
program itself used an address that it shouldn't have.

**Read it in this order**

1. `user/catch.c`: a program that Ctrl-C doesn't stop.
2. `signal_send()` in `kernel/signals.c`: usually, nothing happens yet.
3. `signals_handle()` and `call_handler()`: on the way back to the program, the kernel
   makes it look as if the program had called the function itself.
4. `sys_sigreturn()`: the way back from there to what the program was doing.
5. `trap_handler()` in `kernel/trap.c`: what happens to a system call that was waiting.
6. `user/signaltest.c`: the finer points.

**The idea to take away.** Nobody can make a program that is running call a function. But
the kernel holds all of its registers while it isn't running, and can change them. The
program can do the same: in `test_faults()`, a handler moves the program past an
instruction that would never work.

**Try it.** Run `catch`, and press Ctrl-C. Then change its `sleep(1)` to a loop that does
nothing until `count` changes. It still works, because the timer interrupts the loop a
hundred times a second, and each time is an opportunity to deliver the signal.

## Stage 13: threads

**What it adds.** A program can do several things at the same time, all in the same memory.
Everything that POSIX has for that works: mutexes, condition variables, semaphores,
barriers, thread-local variables and cancelling.

**Read it in this order**

1. `struct thread` in `include/thread.h`, then `struct process` in `include/process.h`:
   what used to be one structure is now two. Everything else follows from that.
2. `kernel/thread.c`: switching and waiting, which are about threads.
3. `sys_clone()` in `kernel/syscall.c`: a new thread is a few numbers and a kernel stack.
4. `kernel/futex.c`: all that the kernel does for locks.
5. `end_other_threads()` in `kernel/process.c`: ending a process is harder now.
6. `read_and_wait()` in `kernel/file_calls.c`: what can go wrong when another thread runs
   in the middle of a system call.

**The idea to take away.** A process is a place, with memory and files. A thread is
something that happens there. Taking a lock usually doesn't involve the kernel at all: it
only gets involved when somebody has to wait.

**Try it.** `ps` shows how many threads each process has. Take away the mutex in
`add_carefully()` in `user/threadtest.c`, and see how many additions get lost.

## Stage 14: a mouse, and events

**What it adds.** The first of several stages towards windows. A USB mouse works, and a program
can read what happens to the mouse and the keyboard from a file, `/dev/input`.

**Read it in this order**

1. `user/events.c`: what a program sees.
2. `kernel/input.c`: the events that wait to be read. A mouse can move faster than a program
   reads, so movements are added up.
3. `usb_tick()` and `handle_report()` in `kernel/usb.c`: asking several devices for news.
4. `explore()` in the same file: starting all over is simpler than keeping track.

**The idea to take away.** The terminal turns keys into lines of text, which is all that most
programs want. A program with windows needs to know more: which key it was, when it was
released, and where the mouse went. So it goes around the terminal.

**Try it.** Run `events` in the QEMU window. Hold Shift and press a few keys.

**On the real Pi.** There is only one USB port, so a keyboard and a mouse need a hub, or a
wireless receiver that is both.

## Stage 15: programs that work together

**What it adds.** Several programs can use the same
memory, programs that weren't started together can connect to each other, and a program can
wait for several things at once.

**Read it in this order**

1. `test_shared_memory()`, `test_sockets()` and `test_poll()` in `user/ipctest.c`: what is
   possible now.
2. `share_pages()` in `kernel/memory_calls.c`, then `get_page()` in `kernel/ramfs.c`: a file
   in memory already consists of pages, so sharing it is easy.
3. `page_share()` in `kernel/pages.c`: when several users have the same page, somebody has
   to count them.
4. `kernel/socket.c`: a connection is two pipes, one for each direction.
5. `kernel/poll.c`: waiting for anything to happen, and then looking what it was.

**The idea to take away.** Keeping programs apart was a lot of work, and now we open small,
controlled gaps. Memory is the fast way to pass on a lot of data, such as a picture. Messages
are the way to say that it's ready.

**Try it.** Every window will need one connection and one piece of shared memory. How much
memory is that for a window of 640x480 pixels, with 4 bytes each? And how much would have to
be copied without sharing, for each change?

## Stage 16: drawing

**What it adds.** A program can have the whole screen to
itself, and there is a library for drawing rectangles, text and icons.

**Read it in this order**

1. `user/picture.c`: how a program gets the screen, and most of what the library can do.
2. `screen_open()` and what follows it in `kernel/screen.c`: the text is still there, just
   not visible.
3. `share_pages()` in `kernel/memory_calls.c`: sharing memory with a device is the same as
   sharing it with another program, except for the cache.
4. `user/gui/draw.c`, from `visible()` down.
5. `user/gui/icons.c`: pictures as text.

**The idea to take away.** The kernel doesn't draw for programs. It gives them the memory
that is the screen, and stays out of the way. Everything else is a loop that changes numbers.
Look for `clip` in the library: being able to say "nothing outside of this rectangle" is what
makes windows possible that overlap.

**Try it.** Change an icon, or draw your own. Then add it to the list in `user/picture.c`.

## Stage 17: windows

**What it adds.** Here they are. `win` is a program
that has the screen, the keyboard and the mouse, and shows the windows of all others. They
can overlap, and be moved, resized, minimized and maximized. It looks and works a lot like
Windows 3.1 did in 1992.

**Read it in this order**

1. `user/doodle.c`: a program with a window.
2. `user/gui/protocol.h`: what programs and the window server say to each other.
3. `make_canvas()` and `run_once()` in `user/gui/window.c`: the program's side.
4. `run()` and `handle_message()` in `user/win/main.c`: the server's side.
5. `paint()` in `user/win/paint.c`: from many windows to one picture.
6. `press()`, `move()` and `release()` in `user/win/input.c`: what the user is doing.
7. `user/gui/frame.c`: borders and buttons are only rectangles.

**The idea to take away.** Each program draws into memory of its own, and never needs to know
whether its window can be seen. Only the server knows where the windows are. In the real
Windows 3.1, all programs shared the same memory and took turns, so one that crashed or got
stuck could stop everything. Here, each one is a process, and nothing that it does can hurt
the others.

**Try it.** Run `win sh -c 'doodle & doodle'`. Then type `crash window` in the terminal that
QEMU runs in, and see what still works. Alt+Tab switches between windows, and Alt+F4 closes
one. The second time, that works even if the program is stuck.

## Stage 18: controls, and Notepad

**What it adds.** Windows can have buttons, menus, lists, scroll bars and text to edit. With
those, there is a first real program: `notepad`.

**Read it in this order**

1. `user/notepad.c`: most of it only says what each item in the menus does.
2. `user/gui/widget.h`: what a control is, then what each kind can do.
3. `user/gui/button.c`: the simplest kind.
4. `widgets_mouse()` in `user/gui/widget.c`: who gets a click?
5. `user/gui/menu_bar.c`: a menu is a window of its own, because it has to be able to cover
   what is around it.
6. `user/gui/editor.c`: the longest one. Editing text is harder than it looks.
7. `user/gui/dialog.c`: how a program waits for an answer while its windows keep working.

**The idea to take away.** The window server knows nothing about buttons and menus. To it, a
window is only a picture. Everything in this stage happens inside the program, with nothing
but rectangles, text, and the events that say where the mouse is.

**Try it.** Run `win notepad /welcome.txt`. Alt and an underlined letter opens a menu. Copy
something, and paste it into a second Notepad: the clipboard is a file in shared memory.

## Stage 19: a terminal in a window

**What it adds.** `terminal` is a window with a shell in it. Every program that prints text
and reads lines works in there, without knowing that it's in a window.

**Read it in this order**

1. `struct terminal` in `include/tty.h`: there used to be one terminal, made of global
   variables. Now there can be several.
2. `kernel/pseudo_terminal.c`: a terminal where a program types instead of a person.
3. `test_terminal()` in `user/ipctest.c`: both sides of it.
4. `start_program()` and `read_output()` in `user/terminal.c`.

**The idea to take away.** A program doesn't care whether its input and output are a keyboard
and a screen, a file or a pipe. But a shell does need more than a pipe: someone has to show
what is typed, handle Backspace, and stop programs with Ctrl-C. A pseudo terminal does all of
that, and has a program at the other end.

**Try it.** Start `win terminal`, and run `ps` in the window. Then close the window while
`count 1000` is running. The program gets the signal `SIGHUP`, for "hang up": once, terminals
were connected by telephone.

## Stage 20: the Program Manager and the File Manager

**What it adds.** With these two, you can do everything with the mouse: start programs, look
through the files, open them, copy, rename and delete them. `win` now starts the Program
Manager.

**Read it in this order**

1. `user/files/progman.ini`: what the Program Manager shows.
2. `draw()` and `press()` in `user/progman.c`: windows inside of a window. The window server
   knows nothing about them. They use the same `gui/frame.c`.
3. `launch_file()` in `user/gui/launch.c`: how to tell whether a program has windows.
4. `show_in_tree()` and `open_entry()` in `user/winfile.c`.

**The idea to take away.** Neither program can do anything that the others can't. The Program
Manager uses `posix_spawn()`, as `system()` does, and the File Manager uses `rename()`, as
`mv` does. There is one kernel, and the shell and the windows are two ways to ask it for the
same things.

**Try it.** Add your own program to `user/files/progman.ini`. Or put a changed copy on the SD
card, and the Program Manager uses that one, without building the kernel again. Then close the
Program Manager: the text screen is still there, with everything as it was.

## Stage 21: a C compiler

**What it adds.** `tcc` compiles C programs on the Pi itself. It can even compile itself. For
that, the kernel turns on the floating-point unit, the part of the CPU that calculates with
fractions.

**Read it in this order**

1. `user/card/primes.c`: something to compile.
2. "TinyCC" in the `Makefile`, and what follows it: a compiler is a program like any other, but
   it needs a lot of files.
3. `third_party/tcc/README.md`: the few changes that TinyCC needed, and why.
4. `arch/floats.h`, then `arch/floats.S`: turning on the unit, and the registers that it adds.
5. `switch_to_next()` in `kernel/thread.c`: every thread has its own numbers in them.
6. `call_handler()` and `sys_sigreturn()` in `kernel/signals.c`: so does a function that is
   called for a signal.
7. `sys_cacheflush()` in `kernel/memory_calls.c`: for programs that write instructions.
8. `user/floattest.c`: what goes wrong if any of that is missing.

**The idea to take away.** The kernel doesn't know what a compiler is. All that `tcc` does is
read some files and write another one, which happens to be a program. That was already possible
before this stage, except for fractions: TinyCC always uses the floating-point unit for them,
and as long as that was off, its instructions didn't exist.

**Try it.** Compile TinyCC with itself, as `test_compiler()` in `tests/boot_test.py` does. The
compiler that comes out is not the same as the one that GCC has made, but if you use it to
compile TinyCC once more, it makes an exact copy of itself. Why?

**On the real Pi.** This CPU leaves some rare calculations to the kernel, unless it is told to
use simpler rules, which is what `initial_floats` in `arch/floats.S` does. QEMU does them all
by itself, so it can't show whether that works.

## Stage 22: Lua, and stacks that grow

**What it adds.** `lua` runs programs in another language, Lua. It is written in C, and you can
compile it on the Pi with the compiler from the last stage. For that to work well, a program's
stack can now grow to 8 MB, and there are clocks for how long a program has kept the CPU busy.

**Read it in this order**

1. `user/card/queens.lua`: a program in Lua.
2. `process_grow_stack()` in `kernel/process.c`: all that it takes to make a stack larger.
3. `trap_handler()` in `kernel/trap.c`: who calls that, and when.
4. `user_can_access()` in `kernel/user_memory.c`: the kernel uses the program's stack too, and
   nobody would help it if something were missing there.
5. `thread_count_time()` in `kernel/thread.c`: how to measure time without measuring all the time.
6. `test_stack()` and `test_cpu_time()` in `user/posixtest.c`, and `tests/test.lua`.

**The idea to take away.** Until now, a program that used an address with nothing behind it had
made a mistake. Now it can also be a request. The kernel adds the page, and the CPU tries the
same instruction again, so the program never notices. Larger systems do nearly everything this
way: they only load the parts of a program that it really uses, for example.

Before, every program got 64 KB of stack right away, and most used only a little of it. Now it
starts with 4 KB, so programs can use much more and still need less memory.

**Try it.** In `lua`, type `function f() return f() + 1 end`, and then `f()`. Lua reports an error.
Do the same in C, with `tcc`. Which of the two notices, and how?

**On the real Pi.** This only works if the CPU can repeat an instruction that failed halfway, for
example one that stores ten registers. For that, the register with the address must still be
as it was before. On some older ARM CPUs it isn't, but on this one it is.

## Stage 23: Python, and a faster SD card

**What it adds.** `micropython` runs programs in Python. Like Lua, it is on the card twice, and
`tcc` can compile it on the Pi. The kernel now remembers what it has read from the SD card. There
are random numbers in `/dev/random`, and programs can use `select()`.

**Read it in this order**

1. `user/card/words.py`: a program in Python.
2. `kernel/card_cache.c`: the whole cache. Start with `card_cache_read()`.
3. `tests/cache_test.c`: how to test something that should never make a difference.
4. `board/random.c`, then `random_read()` in `kernel/devices.c`: numbers from electrical noise.
5. `select()` in `kernel/poll.c`: an old interface that only translates to a newer one.
6. `third_party/micropython/variant/mpconfigvariant.h`: what our system doesn't have, seen from
   a program that runs on many.

**The idea to take away.** Compiling MicroPython on the Pi took three minutes in QEMU, and more
than nine tenths of that was waiting for the card. With the cache, it takes eight seconds. The
compiler has not changed at all. When something is slow, first find out what it is waiting for.

A cache is easy as long as nothing changes. The difficult part is to never return something old.
Look at everything that `card_cache_write()` does when the card reports an error.

**Try it.** In `card_cache_read()`, always call `sdcard_read()`, and compile Lua again. Then
change `PLACES` to 16. How small can the cache be, and still help?

**On the real Pi.** Our driver only reads 1 to 2 MB per second there, so the cache should help at
least as much as in QEMU. The random number generator throws away its first numbers, so the
first program that wants some may have to wait for a moment.

## Stage 24: an editor

**What it adds.** `vi` edits files in the terminal, with colors for C, Lua and Python. For that,
programs can ask for single keys instead of lines, and the text screen understands the commands
that move the cursor, clear parts of the screen and change colors. The Terminal in a window does,
too.

**Read it in this order**

1. `include/escape.h`: how programs and terminals talk to each other.
2. `escape_parse()` in `kernel/escape.c`: finding the commands in the middle of the text.
3. `run_command()` in `kernel/screen.c`, and `run_command()` in `user/terminal.c`: two screens that
   do the same, one in the kernel and one in a program.
4. `read_keys()` in `kernel/tty.c`, and `edit()` in the same file: with and without the kernel's
   help.
5. `restore_terminal()` in `user/sh.c`: cleaning up after programs that crash.
6. `third_party/busybox/support.c`: what a program from somewhere else needs to feel at home.
7. `third_party/busybox/highlight.c`: colors for programs, without understanding them.

**The idea to take away.** Everything goes through the same line of characters: text, colors, and
where the cursor goes. In the other direction, so do all keys. That is why `vi` works on the HDMI
screen, in a window, and on another computer that is connected with a cable, and doesn't know which
of these it is. The first terminals that worked like this were machines, with a keyboard and a
screen of their own. They are rare today, but most computers still have programs that behave like
one.

It also has a price. When you press Escape, `vi` has to wait for a moment, because the arrow keys
start with the same character.

**Try it.** Type `micropython`, and then `print("\x1b[31mred\x1b[0m")`. Then change the colors in
`third_party/busybox/highlight.c`, or add another language.

## What is still missing

The windows have no sound, no way to change colors or fonts, and you can't drag files from one
to another, for example. All of that is left for you.

For the rest of the system, this is a useful part of POSIX, not all of it. The larger gaps:

| Missing | What it means |
|---|---|
| Stopping and continuing processes | Ctrl-Z, `fg` and `bg` |
| Users and permissions | Everyone may do everything |
| Sockets to other computers | Programs that use them build, but these calls fail |
| File times and inode numbers | `stat` reports 0 for them |
| A clock | Time starts at 0 when the Pi is turned on |
| Hard and symbolic links | FAT doesn't have them either |

And one thing that isn't about POSIX: copying memory only when it's written to after a
`fork`.
