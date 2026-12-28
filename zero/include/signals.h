// Signal numbers, with the same values as in newlib.
#pragma once

#ifndef SIGINT
#define SIGINT  2  // Ctrl-C
#define SIGILL  4  // an undefined instruction
#define SIGKILL 9  // can't be ignored
#define SIGSEGV 11 // used an address it shouldn't have
#define SIGPIPE 13 // wrote to a pipe that nobody reads any more
#endif

#define SIGNAL_COUNT 32
