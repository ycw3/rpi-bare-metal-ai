// Error numbers, with the same values as in Linux. System calls return them as negative
// numbers.
#pragma once

#define ENOENT       2  // no such file or directory
#define ESRCH        3  // no such process
#define EINTR        4  // stopped by a signal
#define EIO          5  // the device reported a problem
#define E2BIG        7  // too many arguments
#define ENOEXEC      8  // not a program
#define EBADF        9  // not an open file, or not open for this
#define ECHILD       10 // no such child process
#define EAGAIN       11 // not now: too many processes, or no answer yet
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
#define EPIPE        32 // nobody reads this pipe any more
#define ERANGE       34 // doesn't fit
#define ENAMETOOLONG 36 // name too long
#define ENOSYS       38 // no such system call
#define ENOTEMPTY    39 // directory not empty
#define ENOTSOCK     88 // not a socket
#define EPROTONOSUPPORT 93 // no such kind of socket
#define EAFNOSUPPORT 97 // no such kind of network
#define EADDRINUSE   98 // somebody else has this name
#define EISCONN      106 // already connected
#define ENOTCONN     107 // not connected
#define ETIMEDOUT    110 // took too long
#define ECONNREFUSED 111 // nobody listens there

// A system call that was stopped by a signal returns this if it can simply be made again
// afterwards. Programs never see it: the call either is made again, or returns EINTR.
#define ERESTART     512
