// Terminals: they turn single key presses into lines of input, and show what programs print.
//
// One is made of the real keyboard, screen and serial port. The others are "pseudo
// terminals". There, another program takes the place of the user: it types, and gets
// everything that would be shown. That is how a terminal in a window works.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "file.h"

// Characters that have been typed but not handled yet. An interrupt may add them at one end
// while a program takes them from the other. The counters only ever go up; the remainder
// says where in the array to look.
#define KEYS_SIZE 1024
#define LINE_SIZE 256

struct terminal {
    char keys[KEYS_SIZE];
    volatile unsigned keys_added, keys_taken;

    // The line being typed or handed out.
    char line[LINE_SIZE];
    size_t line_length, line_used;
    bool line_is_complete;
    volatile bool line_was_dropped; // Ctrl-C has stopped the program that it was for

    int foreground; // the group of processes that Ctrl-C stops

    // For pseudo terminals. See pseudo_terminal.c.
    struct pipe *output; // what programs have printed, or NULL for the real terminal
    struct window_size size;
    bool is_used, has_user; // the program that takes the place of the user
    int programs;           // how many times the other side is open
};

extern struct terminal console;

void tty_init(void);

// Adds a character that the user typed. May be called from an interrupt.
void tty_key_typed(struct terminal *terminal, char c);

// Shows what has been typed, and lets the user correct it with Backspace. Returns whether a
// line is complete. This never waits. Someone has to call this, or one of the two below, for
// the user to see what they type.
bool tty_edit_line(struct terminal *terminal);

// These are for struct file_operations. The file's data is the terminal.
//
// Reading waits for a complete line, and returns it, or as much of it as fits. The rest is
// returned by the next call. It returns 0, meaning "end of file", for Ctrl-D on an empty
// line.
//
// Ctrl-C stops the processes in the foreground group. If they all ignore that, as a
// shell does, it starts a new line instead, and the reader gets an empty one.
int tty_read(struct file *file, void *buffer, size_t size);
int tty_write(struct file *file, const void *buffer, size_t size);
int tty_poll(struct file *file);
int tty_control(struct file *file, unsigned request, uintptr_t argument);

int console_open(struct file *file);

// The two sides of a pseudo terminal. Opening /dev/ptmx makes a new one, and is the side of
// the "user". The programs open /dev/pts/ and its number.
extern const struct file_operations pseudo_user_operations, pseudo_program_operations;
int pseudo_user_open(struct file *file);
int pseudo_program_open(struct file *file, const char *number);
