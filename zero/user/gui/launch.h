// Starting other programs from a program with windows.
#pragma once

// For both: if it doesn't work, the user sees why.

// Runs a command line: a program and its arguments, separated by spaces. The program is
// looked up in PATH.
void launch_command(const char *title, const char *command);

// Does what makes sense for a file: programs are started, in a terminal if they need one,
// and everything else is opened in Notepad.
void launch_file(const char *title, const char *path);
