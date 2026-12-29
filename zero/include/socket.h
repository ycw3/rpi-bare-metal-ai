// Sockets: how programs that weren't started together can talk to each other. One of them
// listens under a name, and others connect to that name. Each connection works in both
// directions.
//
// Only the kind for programs on the same computer exists ("Unix domain"), and only for
// streams of bytes.
#pragma once

#include "file.h"

// For sys_sendto() and sys_recvfrom(). flags are MSG_ constants. The buffer is the kernel's.
int socket_send(struct file *file, const void *buffer, size_t size, int flags);
int socket_receive(struct file *file, void *buffer, size_t size, int flags);

bool socket_is_one(const struct file *file);
