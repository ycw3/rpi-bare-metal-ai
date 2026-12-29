// Does something that isn't allowed. The kernel stops it, and everything else keeps
// running.
//
//   crash            reads the kernel's memory
//   crash null       reads through a null pointer
//   crash code       overwrites its own code
//   crash stack      runs instructions on its stack
//   crash window     opens a window and then gets stuck
//   crash terminal   changes everything about the terminal first, as an editor does
//   crash kernel N   makes the kernel itself crash, for testing. N is 1, 2 or 3.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>

#include "gui/window.h"
#include "user.h"

static void get_stuck(void *unused)
{
    (void)unused;
    for (;;)
        ;
}

static void open_stuck_window(void)
{
    struct window *window = window_open("Stuck", ANYWHERE, ANYWHERE, 200, 100, WINDOW_NORMAL);
    if (window) {
        gui_every(100, get_stuck, NULL); // when it has been shown
        gui_run();
    }
}

static void change_terminal(void)
{
    struct termios settings;
    tcgetattr(0, &settings);
    settings.c_lflag &= ~(ICANON | ECHO | ISIG);
    tcsetattr(0, TCSANOW, &settings);
    printf("\033[?1049h\033[?25l\033[31;44m\033[2JThis is another screen.");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *how = argc > 1 ? argv[1] : "";
    volatile uintptr_t address = 0x8000;

    if (strcmp(how, "kernel") == 0) {
        crash_kernel(argc > 2 ? atoi(argv[2]) : 1);
    } else if (strcmp(how, "window") == 0) {
        open_stuck_window();
    } else if (strcmp(how, "null") == 0) {
        address = 0;
        (void)*(volatile int *)address;
    } else if (strcmp(how, "code") == 0) {
        address = (uintptr_t)main;
        *(volatile int *)address = 0;
    } else if (strcmp(how, "stack") == 0) {
        volatile uint32_t instruction = 0xE12FFF1E; // bx lr: return
        address = (uintptr_t)&instruction;
        ((void (*)(void))address)();
    } else {
        if (strcmp(how, "terminal") == 0)
            change_terminal();
        (void)*(volatile int *)address;
    }
    printf("That worked, which it shouldn't have.\n");
    return 0;
}
