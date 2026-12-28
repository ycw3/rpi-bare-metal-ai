// Signal numbers, with the same values as in Linux.
#pragma once

#define SIGINT  2  // Ctrl-C
#define SIGILL  4  // an undefined instruction
#define SIGKILL 9  // can't be ignored
#define SIGSEGV 11 // used an address it shouldn't have
#define SIGPIPE 13 // wrote to a pipe that nobody reads any more

#define SIGNAL_COUNT 32

// What a program can ask for instead of calling a function.
#define SIG_DFL 0 // the usual effect
#define SIG_IGN 1 // none
