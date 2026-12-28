#pragma once

#include "file.h"

// Creates a pipe: what is written to one file can be read from the other. flags is
// O_NONBLOCK or 0.
int pipe_create(struct file **reader, struct file **writer, int flags);
