// win: starts the window system. "win PROGRAM" starts only that program instead of the
// Program Manager. When it ends, so does everything else.

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "win.h"

#define MAX_PROGRAMS 24

static int programs[MAX_PROGRAMS]; // their connections
static int program_count;

bool send_message(const struct window *window, const struct message *message)
{
    struct message copy = *message;
    copy.window = window->number;
    return send(window->fd, &copy, sizeof copy, MSG_DONTWAIT | MSG_NOSIGNAL) == sizeof copy;
}

static void handle_message(int fd, const struct message *message)
{
    if (message->type == MESSAGE_OPEN) {
        window_open(fd, message);
        return;
    }
    struct window *w = window_find(fd, message->window);
    if (!w)
        return;

    struct rect contents = window_contents(w);
    struct rect changed = rect_make(contents.x + message->x, contents.y + message->y,
                                    message->width, message->height);
    char text[sizeof message->text + 1] = "";
    memcpy(text, message->text, sizeof message->text);
    switch (message->type) {
    case MESSAGE_BUFFER:
        window_set_buffer(w, message);
        break;
    case MESSAGE_CHANGED:
        if (w->contents.pixels && !w->is_minimized)
            damage(rect_intersect(changed, contents));
        break;
    case MESSAGE_TITLE:
        memcpy(w->title, text, sizeof w->title - 1);
        damage(w->is_minimized ? window_icon_place(w) : w->outside);
        break;
    case MESSAGE_ICON:
        w->icon = icon_find(text);
        break;
    case MESSAGE_CURSOR:
        w->cursor = message->value >= 0 && message->value < CURSOR_COUNT ? message->value
                                                                        : CURSOR_ARROW;
        break;
    case MESSAGE_ALIVE:
        w->was_asked_to_close = false;
        break;
    case MESSAGE_CLOSE:
        window_close(w);
        break;
    }
}

// Returns false if the program has ended.
static bool read_messages(int fd)
{
    struct message messages[16];
    ssize_t size = read(fd, messages, sizeof messages);
    for (size_t i = 0; size > 0 && i < size / sizeof messages[0]; i++)
        handle_message(fd, &messages[i]);
    return size > 0 || (size < 0 && (errno == EAGAIN || errno == EINTR));
}

static void accept_program(int listener)
{
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    if (program_count == MAX_PROGRAMS)
        close(fd);
    else
        programs[program_count++] = fd;
}

static int start_listening(void)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX, .sun_path = SERVER_NAME };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&address, sizeof address) < 0 || listen(fd, 8) < 0) {
        perror("win: could not start");
        return -1;
    }
    return fd;
}

static void run(int input, int listener, pid_t first_program)
{
    while (waitpid(first_program, NULL, WNOHANG) == 0) {
        paint();

        struct pollfd list[2 + MAX_PROGRAMS] = {
            { .fd = input, .events = POLLIN },
            { .fd = listener, .events = POLLIN },
        };
        int count = program_count;
        for (int i = 0; i < count; i++)
            list[2 + i] = (struct pollfd){ .fd = programs[i], .events = POLLIN };
        // When the first program ends, a signal interrupts this. If that happens just before
        // the call, the next check is a second later.
        if (poll(list, 2 + count, 1000) <= 0)
            continue;

        if (list[0].revents) {
            struct input_event events[32];
            ssize_t size = read(input, events, sizeof events);
            for (size_t i = 0; size > 0 && i < size / sizeof events[0]; i++)
                input_handle(&events[i]);
        }
        for (int i = count - 1; i >= 0; i--) {
            if (list[2 + i].revents && !read_messages(programs[i])) {
                windows_close_all(programs[i]);
                close(programs[i]);
                programs[i] = programs[--program_count];
            }
        }
        if (list[1].revents)
            accept_program(listener);
    }
}

static void notice(int signal)
{
    (void)signal; // only to interrupt poll()
}

int main(int argc, char **argv)
{
    static char *default_program[] = { "progman", NULL };
    char **program = argc > 1 ? argv + 1 : default_program;

    int listener = start_listening();
    if (listener < 0)
        return 1;
    int input = open("/dev/input", O_RDONLY | O_CLOEXEC);
    if (input < 0) {
        perror("/dev/input");
        return 1;
    }
    if (!screen_open())
        return 1;

    struct sigaction action = { .sa_handler = notice };
    sigaction(SIGCHLD, &action, NULL);
    pid_t pid = fork();
    if (pid == 0) {
        execvp(program[0], program);
        perror(program[0]);
        _exit(127);
    }
    run(input, listener, pid);
    return 0;
}
