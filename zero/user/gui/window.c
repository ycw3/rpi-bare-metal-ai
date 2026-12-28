#include "window.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "widget.h"

static int server = -1;
static struct window *windows;

#define MAX_WATCHED 8
static struct {
    int fd;
    void (*function)(void *data);
    void *data;
} watched[MAX_WATCHED];
static int watched_count;

#define MAX_TIMERS 8
static struct timer {
    void (*function)(void *data); // NULL if it isn't used
    void *data;
    int interval;
    long next;
} timers[MAX_TIMERS];

static long milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

// Talking to the server

static bool connect_to_server(void)
{
    if (server >= 0)
        return true;
    struct sockaddr_un address = { .sun_family = AF_UNIX, .sun_path = SERVER_NAME };
    server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (server >= 0 && connect(server, (struct sockaddr *)&address, sizeof address) == 0)
        return true;
    if (server >= 0)
        close(server);
    server = -1;
    return false;
}

// If the server has gone, there is nothing left to do for a program that lives in windows.
static void send_message(const struct window *window, struct message message)
{
    message.window = window->number;
    if (send(server, &message, sizeof message, MSG_NOSIGNAL) != sizeof message)
        exit(0);
}

static void send_text(const struct window *window, enum message_type type, const char *text)
{
    struct message message = { .type = type };
    strncpy(message.text, text, sizeof message.text - 1);
    send_message(window, message);
}

// Makes new memory for the contents, and tells the server about it.
static bool make_canvas(struct window *w, int width, int height)
{
    static int count;
    char name[32];
    snprintf(name, sizeof name, "/window-%d-%d", getpid(), count++);
    size_t size = (size_t)width * height * sizeof(uint32_t);
    int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    void *pixels = MAP_FAILED;
    if (fd >= 0 && ftruncate(fd, size) == 0)
        pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fd >= 0)
        close(fd);
    if (pixels == MAP_FAILED) {
        shm_unlink(name);
        return false;
    }

    if (w->canvas.pixels)
        munmap(w->canvas.pixels, w->size);
    w->canvas = bitmap_make(pixels, width, height, width);
    w->size = size;
    w->dirty = w->canvas.clip;
    // Draw first, so that the server never shows an empty window.
    if (w->resized)
        w->resized(w);
    widgets_draw(w);
    w->dirty = rect_make(0, 0, 0, 0);
    struct message message = { .type = MESSAGE_BUFFER, .width = width, .height = height };
    strcpy(message.text, name);
    send_message(w, message);
    return true;
}

// Windows

struct window *window_open(const char *title, int x, int y, int width, int height,
                           unsigned options)
{
    static unsigned last_number;
    struct window *w = calloc(1, sizeof *w);
    if (!w || !connect_to_server()) {
        fprintf(stderr, "%s: this program needs the window system. Start it with \"win\".\n",
                title);
        free(w);
        return NULL;
    }
    w->number = ++last_number;
    w->open_menu = -1;
    w->next = windows;
    windows = w;
    // The contents follow in gui_run(), when the program has set the functions.
    w->canvas.width = width;
    w->canvas.height = height;

    struct message message = {
        .type = MESSAGE_OPEN, .x = x, .y = y, .width = width, .height = height,
        .flags = options, .value = getpid(),
    };
    strncpy(message.text, title, sizeof message.text - 1);
    send_message(w, message);
    return w;
}

void window_close(struct window *w)
{
    if (!w->is_closed)
        send_message(w, (struct message){ .type = MESSAGE_CLOSE });
    w->is_closed = true; // freed later, because somebody may be using it right now
}

static void free_closed_windows(void)
{
    for (struct window **link = &windows; *link;) {
        struct window *w = *link;
        if (!w->is_closed) {
            link = &w->next;
            continue;
        }
        *link = w->next;
        widgets_free(w);
        if (w->canvas.pixels)
            munmap(w->canvas.pixels, w->size);
        free(w);
    }
}

void window_set_title(struct window *w, const char *title)
{
    send_text(w, MESSAGE_TITLE, title);
}

void window_set_icon(struct window *w, const char *icon)
{
    send_text(w, MESSAGE_ICON, icon);
}

void window_set_cursor(struct window *w, enum cursor cursor)
{
    send_message(w, (struct message){ .type = MESSAGE_CURSOR, .value = cursor });
}

void window_redraw_part(struct window *w, struct rect part)
{
    w->dirty = rect_unite(w->dirty, rect_intersect(part, rect_make(0, 0, w->canvas.width,
                                                                   w->canvas.height)));
}

void window_redraw(struct window *w)
{
    window_redraw_part(w, rect_make(0, 0, w->canvas.width, w->canvas.height));
}

static void draw_dirty_windows(void)
{
    for (struct window *w = windows; w; w = w->next) {
        if (w->is_closed)
            continue;
        if (!w->canvas.pixels && !make_canvas(w, w->canvas.width, w->canvas.height)) {
            fprintf(stderr, "there is not enough memory for a window\n");
            exit(1);
        }
        if (rect_is_empty(w->dirty))
            continue;
        struct rect dirty = w->dirty;
        w->dirty = rect_make(0, 0, 0, 0); // drawing may cause more
        w->canvas.clip = dirty;
        widgets_draw(w);
        w->canvas.clip = rect_make(0, 0, w->canvas.width, w->canvas.height);
        send_message(w, (struct message){
            .type = MESSAGE_CHANGED, .x = dirty.x, .y = dirty.y, .width = dirty.width,
            .height = dirty.height,
        });
    }
}

// Running

static void handle_message(const struct message *m)
{
    struct window *w = windows;
    while (w && w->number != m->window)
        w = w->next;
    if (!w || w->is_closed)
        return;

    struct mouse_event mouse = { m->value, m->x, m->y, m->flags, m->width };
    struct key_event key = { m->value, m->key, m->modifiers, m->character };
    switch (m->type) {
    case MESSAGE_RESIZED:
        make_canvas(w, m->width, m->height);
        break;
    case MESSAGE_PLACED:
        w->x = m->x;
        w->y = m->y;
        break;
    case MESSAGE_FOCUS:
        w->has_focus = m->value;
        widgets_focus_changed(w);
        break;
    case MESSAGE_MOUSE:
        widgets_mouse(w, &mouse);
        break;
    case MESSAGE_KEY:
        widgets_key(w, &key);
        break;
    case MESSAGE_CLOSE_REQUEST:
        send_message(w, (struct message){ .type = MESSAGE_ALIVE });
        if (w->close)
            w->close(w);
        else
            window_close(w);
        break;
    }
}

static void read_messages(void)
{
    struct message messages[32]; // not static, because handling one may lead back here
    ssize_t size = read(server, messages, sizeof messages);
    if (size == 0 || (size < 0 && errno != EINTR))
        exit(0); // the server has gone
    int count = size > 0 ? size / sizeof messages[0] : 0;
    for (int i = 0; i < count; i++) {
        // Only the last of several movements or sizes in a row matters.
        const struct message *m = &messages[i], *next = m + 1;
        bool is_outdated = i + 1 < count && next->type == m->type && next->window == m->window
                        && (m->type == MESSAGE_RESIZED
                            || (m->type == MESSAGE_MOUSE && m->value == MOUSE_MOVE
                                && next->value == MOUSE_MOVE));
        if (!is_outdated)
            handle_message(m);
    }
}

// How long until the next timer, in milliseconds, or -1 if there is none.
static int time_left(void)
{
    long now = milliseconds(), left = -1;
    for (const struct timer *timer = timers; timer < timers + MAX_TIMERS; timer++) {
        if (timer->function && (left < 0 || timer->next - now < left))
            left = timer->next > now ? timer->next - now : 0;
    }
    return left;
}

static void run_timers(void)
{
    long now = milliseconds();
    for (struct timer *timer = timers; timer < timers + MAX_TIMERS; timer++) {
        if (timer->function && timer->next <= now) {
            timer->next = now + timer->interval;
            timer->function(timer->data);
        }
    }
}

// Draws what has changed, waits for something to happen, and handles it.
static void run_once(void)
{
    free_closed_windows();
    if (!windows)
        return;
    draw_dirty_windows();

    struct pollfd list[1 + MAX_WATCHED] = { { .fd = server, .events = POLLIN } };
    int count = watched_count;
    for (int i = 0; i < count; i++)
        list[1 + i] = (struct pollfd){ .fd = watched[i].fd, .events = POLLIN };
    int ready = poll(list, 1 + count, time_left());

    run_timers();
    if (ready <= 0)
        return;
    if (list[0].revents)
        read_messages();
    for (int i = 0; i < count; i++) {
        // An earlier function may have changed the list.
        for (int j = 0; j < watched_count; j++) {
            if (list[1 + i].revents && watched[j].fd == list[1 + i].fd) {
                watched[j].function(watched[j].data);
                break;
            }
        }
    }
}

int gui_run(void)
{
    while (windows)
        run_once();
    return 0;
}

void gui_run_until_closed(struct window *w)
{
    unsigned number = w->number;
    for (;;) {
        const struct window *found = windows;
        while (found && found->number != number)
            found = found->next;
        if (!found || found->is_closed)
            return;
        run_once();
    }
}

void gui_watch(int fd, void (*function)(void *data), void *data)
{
    if (watched_count < MAX_WATCHED) {
        watched[watched_count].fd = fd;
        watched[watched_count].function = function;
        watched[watched_count++].data = data;
    }
}

void gui_unwatch(int fd)
{
    for (int i = 0; i < watched_count; i++) {
        if (watched[i].fd == fd) {
            watched[i] = watched[--watched_count];
            return;
        }
    }
}

void gui_every(int interval, void (*function)(void *data), void *data)
{
    gui_stop(function, data);
    for (struct timer *timer = timers; timer < timers + MAX_TIMERS; timer++) {
        if (!timer->function) {
            *timer = (struct timer){ function, data, interval, milliseconds() + interval };
            return;
        }
    }
}

void gui_stop(void (*function)(void *data), void *data)
{
    for (struct timer *timer = timers; timer < timers + MAX_TIMERS; timer++) {
        if (timer->function == function && timer->data == data)
            timer->function = NULL;
    }
}
