/* What vi.c and read_key.c need from the rest of BusyBox. This replaces BusyBox's own header with
 * this name, and its configuration system. The functions are in support.c.
 *
 * Licensed under GPLv2, like BusyBox. See the file LICENSE.
 */
#ifndef LIBBB_H
#define LIBBB_H

#define _GNU_SOURCE

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

/* Which parts of vi there are. The two that are missing need something that musl doesn't have, or
 * only matter for a terminal that can't tell how large it is. */
#define ENABLE_FEATURE_VI_COLON          1
#define ENABLE_FEATURE_VI_COLON_EXPAND   1
#define ENABLE_FEATURE_VI_YANKMARK       1
#define ENABLE_FEATURE_VI_SEARCH         1
#define ENABLE_FEATURE_VI_REGEX_SEARCH   0
#define ENABLE_FEATURE_VI_USE_SIGNALS    1
#define ENABLE_FEATURE_VI_DOT_CMD        1
#define ENABLE_FEATURE_VI_READONLY       1
#define ENABLE_FEATURE_VI_SETOPTS        1
#define ENABLE_FEATURE_VI_SET            1
#define ENABLE_FEATURE_VI_WIN_RESIZE     1
#define ENABLE_FEATURE_VI_ASK_TERMINAL   0
#define ENABLE_FEATURE_VI_UNDO           1
#define ENABLE_FEATURE_VI_UNDO_QUEUE     1
#define ENABLE_FEATURE_VI_VERBOSE_STATUS 1
#define ENABLE_FEATURE_VI_8BIT           0
#define ENABLE_FEATURE_ALLOW_EXEC        1
#define ENABLE_LOCALE_SUPPORT            0
#define ENABLE_FEATURE_EDITING_ASK_TERMINAL 0
#define ENABLE_FEATURE_LESS_ASK_TERMINAL    0
#define CONFIG_FEATURE_VI_MAX_LEN        4096
#define CONFIG_FEATURE_VI_UNDO_QUEUE_MAX 256

#define IF_FEATURE_VI_COLON(...)    __VA_ARGS__
#define IF_FEATURE_VI_READONLY(...) __VA_ARGS__
#define IF_FEATURE_VI_SEARCH(...)   __VA_ARGS__
#define IF_FEATURE_VI_SETOPTS(...)  __VA_ARGS__
#define IF_FEATURE_VI_ASK_TERMINAL(...)

#define BB_VER "BusyBox 1.36.1"
#define STRERROR_FMT "%s"
#define STRERROR_ERRNO , strerror(errno)

/* These say something to compilers that BusyBox supports, but don't matter here. */
#define FAST_FUNC
#define ALWAYS_INLINE inline
#define UNUSED_PARAM
#define ALIGN1
#define MAIN_EXTERNALLY_VISIBLE

typedef signed char smallint;
typedef unsigned char smalluint;
#define TRUE  1
#define FALSE 0
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))

/* All variables of vi are in one structure. */
struct globals;
extern struct globals *ptr_to_globals;
#define SET_PTR_TO_GLOBALS(x) (ptr_to_globals = (x))

/* What read_key() returns for keys that have no character. Shift, Ctrl and Alt each clear one
 * bit. */
enum {
	KEYCODE_UP        = -2,
	KEYCODE_DOWN      = -3,
	KEYCODE_RIGHT     = -4,
	KEYCODE_LEFT      = -5,
	KEYCODE_HOME      = -6,
	KEYCODE_END       = -7,
	KEYCODE_INSERT    = -8,
	KEYCODE_DELETE    = -9,
	KEYCODE_PAGEUP    = -10,
	KEYCODE_PAGEDOWN  = -11,
	KEYCODE_BACKSPACE = -12,
	KEYCODE_D         = -13,
	KEYCODE_CTRL_RIGHT    = KEYCODE_RIGHT & ~0x40,
	KEYCODE_CTRL_LEFT     = KEYCODE_LEFT & ~0x40,
	KEYCODE_ALT_RIGHT     = KEYCODE_RIGHT & ~0x20,
	KEYCODE_ALT_LEFT      = KEYCODE_LEFT & ~0x20,
	KEYCODE_ALT_BACKSPACE = KEYCODE_BACKSPACE & ~0x20,
	KEYCODE_ALT_D         = KEYCODE_D & ~0x20,
	KEYCODE_CURSOR_POS    = -0x100,
	KEYCODE_BUFFER_SIZE   = 16
};
int64_t read_key(int fd, char *buffer, int timeout);
int64_t safe_read_key(int fd, char *buffer, int timeout);

/* Memory. The ones with an x end the program if there is none left. */
void *xmalloc(size_t size);
void *xzalloc(size_t size);
void *xrealloc(void *old, size_t size);
char *xstrdup(const char *s);
char *xstrndup(const char *s, int n);
char *xasprintf(const char *format, ...);

/* Files. The safe ones start again after a signal, and the full ones go on until everything is
 * done. */
ssize_t safe_read(int fd, void *buffer, size_t count);
int safe_poll(struct pollfd *files, nfds_t count, int timeout);
ssize_t full_read(int fd, void *buffer, size_t count);
ssize_t full_write(int fd, const void *buffer, size_t count);
void *xmalloc_open_read_close(const char *path, size_t *max_size);
char *concat_path_file(const char *path, const char *name);

/* Text */
unsigned bb_strtou(const char *text, char **end, int base);
char *skip_whitespace(const char *s);
char *skip_non_whitespace(const char *s);
int index_in_strings(const char *strings, const char *key);
void fputs_stdout(const char *s);
#define bb_putchar(c) putchar(c)
#define fflush_all() fflush(NULL)

/* The terminal */
#define TERMIOS_RAW_CRNL 6
int set_termios_to_raw(int fd, struct termios *old, int flags);
int tcsetattr_stdin_TCSANOW(const struct termios *settings);
int get_terminal_width_height(int fd, unsigned *width, unsigned *height);

/* The program */
typedef struct llist_t {
	struct llist_t *link;
	char *data;
} llist_t;
void *llist_pop(llist_t **head);
unsigned getopt32(char **argv, const char *options, llist_t **commands);
void bb_show_usage(void);
void bb_simple_error_msg_and_die(const char *message);
int vi_main(int argc, char **argv);

#endif
