// Error numbers, with the same values as in newlib, the C library that programs
// will use. System calls return them as negative numbers.
#pragma once

#define ENOENT       2  // no such file or directory
#define EIO          5  // the device reported a problem
#define ENOEXEC      8  // not a program
#define EBADF        9  // not an open file, or not open for this
#define EAGAIN       11 // too many processes
#define ENOMEM       12 // out of memory
#define EACCES       13 // not allowed
#define EFAULT       14 // bad address
#define EBUSY        16 // in use
#define EEXIST       17 // already exists
#define EXDEV        18 // on different filesystems
#define ENODEV       19 // no such device
#define ENOTDIR      20 // not a directory
#define EISDIR       21 // is a directory
#define EINVAL       22 // makes no sense
#define ENFILE       23 // too many open files in the whole system
#define EMFILE       24 // too many open files in this process
#define ENOTTY       25 // not a terminal
#define EFBIG        27 // file too big
#define ENOSPC       28 // disk full
#define ESPIPE       29 // can't move around in this
#define EROFS        30 // read-only
#define ENOSYS       88 // no such system call
#define ENOTEMPTY    90 // directory not empty
#define ENAMETOOLONG 91 // name too long
