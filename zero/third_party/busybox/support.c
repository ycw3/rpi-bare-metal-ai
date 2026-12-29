/* The functions that vi needs from the rest of BusyBox, and main(). They do the same as
 * BusyBox's, as far as vi can tell.
 *
 * Licensed under GPLv2, like BusyBox. See the file LICENSE.
 */
#include "libbb.h"

struct globals *ptr_to_globals;

void bb_simple_error_msg_and_die(const char *message)
{
	fprintf(stderr, "vi: %s\n", message);
	exit(1);
}

void bb_show_usage(void)
{
	fprintf(stderr,
		"usage: vi [-c command] [-R] [-H] [file...]\n"
		"  -c   runs a command first, as if you had typed it after :\n"
		"  -R   doesn't change the file\n"
		"  -H   lists what this version of vi can do\n"
		"To leave vi, type :q and Enter, or :q! if you don't want to keep your changes.\n");
	exit(1);
}

void *xrealloc(void *old, size_t size)
{
	void *result = realloc(old, size);
	if (!result && size)
		bb_simple_error_msg_and_die("out of memory");
	return result;
}

void *xmalloc(size_t size)
{
	return xrealloc(NULL, size);
}

void *xzalloc(size_t size)
{
	return memset(xmalloc(size), 0, size);
}

char *xstrndup(const char *s, int n)
{
	size_t length = strnlen(s, n);
	char *result = xmalloc(length + 1);
	memcpy(result, s, length);
	result[length] = '\0';
	return result;
}

char *xstrdup(const char *s)
{
	return s ? xstrndup(s, strlen(s)) : NULL;
}

char *xasprintf(const char *format, ...)
{
	char *result;
	va_list arguments;
	va_start(arguments, format);
	int length = vasprintf(&result, format, arguments);
	va_end(arguments);
	if (length < 0)
		bb_simple_error_msg_and_die("out of memory");
	return result;
}

ssize_t safe_read(int fd, void *buffer, size_t count)
{
	ssize_t result;
	do
		result = read(fd, buffer, count);
	while (result < 0 && errno == EINTR);
	return result;
}

int safe_poll(struct pollfd *files, nfds_t count, int timeout)
{
	int result;
	do
		result = poll(files, count, timeout);
	while (result < 0 && errno == EINTR);
	return result;
}

ssize_t full_read(int fd, void *buffer, size_t count)
{
	size_t done = 0;
	while (done < count) {
		ssize_t result = safe_read(fd, (char *)buffer + done, count - done);
		if (result < 0)
			return done ? (ssize_t)done : result;
		if (result == 0)
			break;
		done += result;
	}
	return done;
}

ssize_t full_write(int fd, const void *buffer, size_t count)
{
	size_t done = 0;
	while (done < count) {
		ssize_t result = write(fd, (const char *)buffer + done, count - done);
		if (result < 0 && errno == EINTR)
			continue;
		if (result < 0)
			return done ? (ssize_t)done : result;
		done += result;
	}
	return done;
}

void *xmalloc_open_read_close(const char *path, size_t *max_size)
{
	(void)max_size; /* always NULL */
	struct stat info;
	int fd = open(path, O_RDONLY);
	if (fd < 0 || fstat(fd, &info) < 0)
		return NULL;
	char *text = xzalloc(info.st_size + 1);
	full_read(fd, text, info.st_size);
	close(fd);
	return text;
}

/* vi only uses this for ~/.exrc, the file with settings. Our home directory is /, which is only in
 * memory. So use the card. */
char *concat_path_file(const char *path, const char *name)
{
	return xasprintf("%s/%s", strcmp(path, "/") == 0 ? "/sd" : path, name);
}

unsigned bb_strtou(const char *text, char **end, int base)
{
	char *unused;
	if (!isalnum((unsigned char)text[0])) {
		errno = ERANGE;
		return -1;
	}
	errno = 0;
	return strtoul(text, end ? end : &unused, base);
}

char *skip_whitespace(const char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	return (char *)s;
}

char *skip_non_whitespace(const char *s)
{
	while (*s && !isspace((unsigned char)*s))
		s++;
	return (char *)s;
}

/* strings is a list like "one\0two\0three\0". */
int index_in_strings(const char *strings, const char *key)
{
	for (int i = 0; *strings; i++, strings += strlen(strings) + 1) {
		if (strcmp(strings, key) == 0)
			return i;
	}
	return -1;
}

void fputs_stdout(const char *s)
{
	fputs(s, stdout);
}

/* Single keys, that don't show up, and Enter stays \r. */
int set_termios_to_raw(int fd, struct termios *old, int flags)
{
	(void)flags; /* always the same */
	if (tcgetattr(fd, old) < 0)
		return -1;
	struct termios raw = *old;
	raw.c_lflag &= ~(ICANON | ECHO | ECHONL);
	raw.c_iflag &= ~(IXON | ICRNL);
	raw.c_oflag &= ~ONLCR;
	raw.c_cc[VMIN] = 1;
	raw.c_cc[VTIME] = 0;
	return tcsetattr(fd, TCSANOW, &raw);
}

int tcsetattr_stdin_TCSANOW(const struct termios *settings)
{
	return tcsetattr(STDIN_FILENO, TCSANOW, settings);
}

int get_terminal_width_height(int fd, unsigned *width, unsigned *height)
{
	struct winsize size = { 0 };
	int error = ioctl(fd, TIOCGWINSZ, &size) != 0 || size.ws_row < 2 || size.ws_col < 2;
	*height = error ? 24 : size.ws_row;
	*width = error ? 80 : size.ws_col;
	return error;
}

void *llist_pop(llist_t **head)
{
	llist_t *first = *head;
	if (!first)
		return NULL;
	void *data = first->data;
	*head = first->link;
	free(first);
	return data;
}

/* Returns one bit for each option that was used, in the order that vi.c expects. */
unsigned getopt32(char **argv, const char *options, llist_t **commands)
{
	(void)options; /* always "c:*HhR" */
	unsigned result = 0;
	int argc = 0, option;
	while (argv[argc])
		argc++;
	while ((option = getopt(argc, argv, "c:HhR")) != -1) {
		static const char order[] = "cHhR";
		const char *found = strchr(order, option);
		if (!found)
			bb_show_usage();
		result |= 1 << (found - order);
		if (option == 'c') {
			while (*commands)
				commands = &(*commands)->link;
			*commands = xzalloc(sizeof **commands);
			(*commands)->data = xstrdup(optarg);
		}
	}
	return result;
}

int main(int argc, char **argv)
{
	return vi_main(argc, argv);
}
