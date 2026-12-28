// Error numbers, with the same values as in newlib, the C library that programs
// will use. System calls return them as negative numbers.
#pragma once

#define ENOENT 2
#define EIO    5
#define ENOEXEC 8
#define EBADF  9
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EINVAL 22
#define ENOSYS 88
