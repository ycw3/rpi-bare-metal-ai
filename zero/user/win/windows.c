#include "win.h"

#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static struct window windows[MAX_WINDOWS];
struct window *stack[MAX_WINDOWS];
int stack_size;
struct window *active;

struct window *window_find(int fd, unsigned number)
{
    for (struct window *w = windows; w < windows + MAX_WINDOWS; w++) {
        if (w->is_used && w->fd == fd && w->number == number)
            return w;
    }
    return NULL;
}

// Where things are

unsigned window_frame_flags(const struct window *w)
{
    return (w->options & WINDOW_RESIZABLE ? FRAME_RESIZABLE : 0)
         | (w->options & WINDOW_MINIMIZE ? FRAME_MINIMIZE : 0)
         | (w->options & WINDOW_MAXIMIZE ? FRAME_MAXIMIZE : 0)
         | (w->is_maximized ? FRAME_MAXIMIZED : 0) | (w == active ? FRAME_ACTIVE : 0);
}

struct rect window_contents(const struct window *w)
{
    return w->options & WINDOW_POPUP ? w->outside
                                     : frame_contents(w->outside, window_frame_flags(w));
}

#define ICON_SPACE 80

struct rect window_icon_place(const struct window *w)
{
    // They are in a row at the bottom, in an order that doesn't change.
    int place = 0;
    for (const struct window *other = windows; other < w; other++)
        place += other->is_used && other->is_minimized;
    int columns = desktop.width / ICON_SPACE;
    return rect_make(place % columns * ICON_SPACE,
                     desktop.height - 56 * (1 + place / columns), ICON_SPACE, 52);
}

bool window_covers(const struct window *w, struct rect r)
{
    struct rect common = rect_intersect(w->outside, r);
    return !w->is_minimized && common.width == r.width && common.height == r.height;
}

static void damage_window(const struct window *w)
{
    damage(w->outside);
}

// All icons after this one move when it comes or goes.
static void damage_icons(void)
{
    for (int i = 0; i < stack_size; i++) {
        if (stack[i]->is_minimized)
            damage(window_icon_place(stack[i]));
    }
}

// Which one is in front

static void remove_from_stack(const struct window *w)
{
    int to = 0;
    for (int i = 0; i < stack_size; i++) {
        if (stack[i] != w)
            stack[to++] = stack[i];
    }
    stack_size = to;
}

static void bring_to_front(struct window *w)
{
    remove_from_stack(w);
    stack[stack_size++] = w;
    damage_window(w);
}

static void set_active(struct window *w)
{
    if (w == active)
        return;
    struct window *before = active;
    active = w;
    struct message message = { .type = MESSAGE_FOCUS };
    if (before) {
        send_message(before, &message);
        damage(before->is_minimized ? window_icon_place(before) : before->outside);
    }
    if (w) {
        message.value = 1;
        send_message(w, &message);
        damage(w->is_minimized ? window_icon_place(w) : w->outside);
    }
}

// While a program shows a dialog, its other windows don't work. This returns the window to
// use instead.
static struct window *find_dialog(struct window *w)
{
    for (int i = stack_size - 1; i >= 0; i--) {
        if (stack[i]->fd == w->fd && (stack[i]->options & WINDOW_DIALOG))
            return stack[i];
    }
    return w;
}

void window_activate(struct window *w)
{
    struct window *dialog = find_dialog(w);
    if (!w->is_minimized)
        bring_to_front(w);
    if (dialog != w)
        bring_to_front(dialog);
    set_active(dialog);
}

static void activate_next(void)
{
    for (int i = stack_size - 1; i >= 0; i--) {
        if (!stack[i]->is_minimized && !(stack[i]->options & WINDOW_POPUP)) {
            window_activate(stack[i]);
            return;
        }
    }
    set_active(NULL);
}

// Opening and closing

static void choose_place(struct window *w, const struct message *message)
{
    struct rect contents = rect_make(message->x, message->y, message->width, message->height);
    if (w->options & WINDOW_POPUP) {
        struct rect parent = active ? window_contents(active) : rect_make(0, 0, 0, 0);
        contents.x += parent.x;
        contents.y += parent.y;
        // A menu that doesn't fit below its title goes as far down as possible.
        if (contents.x + contents.width > desktop.width)
            contents.x = desktop.width - contents.width;
        if (contents.y + contents.height > desktop.height)
            contents.y = desktop.height - contents.height;
        w->outside = contents;
        send_message(w, &(struct message){
            .type = MESSAGE_PLACED, .x = contents.x - parent.x, .y = contents.y - parent.y,
        });
        return;
    }

    struct rect r = frame_around(contents, window_frame_flags(w));
    if (message->x == ANYWHERE) {
        if (w->options & WINDOW_DIALOG) {
            r.x = (desktop.width - r.width) / 2;
            r.y = (desktop.height - r.height) / 3;
        } else { // each one a bit further than the last
            static int count;
            int step = count++ % 6 * 28;
            r.x = 40 + step;
            r.y = 30 + step;
        }
    }
    if ((w->options & WINDOW_RESIZABLE)
        && (r.width > desktop.width || r.height > desktop.height)) {
        r.width = r.width > desktop.width ? desktop.width : r.width;
        r.height = r.height > desktop.height ? desktop.height : r.height;
        struct rect smaller = frame_contents(r, window_frame_flags(w));
        send_message(w, &(struct message){
            .type = MESSAGE_RESIZED, .width = smaller.width, .height = smaller.height,
        });
    }
    if (r.x + r.width > desktop.width)
        r.x = desktop.width - r.width;
    if (r.y + r.height > desktop.height)
        r.y = desktop.height - r.height;
    r.x = r.x < 0 ? 0 : r.x;
    r.y = r.y < 0 ? 0 : r.y;
    w->outside = w->normal = r;
}

void window_open(int fd, const struct message *message)
{
    if (window_find(fd, message->window) || message->width <= 0 || message->height <= 0)
        return;
    struct window *w = windows;
    while (w < windows + MAX_WINDOWS && w->is_used)
        w++;
    if (w == windows + MAX_WINDOWS)
        return;
    *w = (struct window){
        .is_used = true, .fd = fd, .number = message->window, .pid = message->value,
        .options = message->flags, .icon = icon_find("program"),
    };
    memcpy(w->title, message->text, sizeof w->title - 1);
    choose_place(w, message);
}

void window_set_buffer(struct window *w, const struct message *message)
{
    char name[sizeof message->text + 1] = "";
    memcpy(name, message->text, sizeof message->text);
    int width = message->width, height = message->height;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096)
        return;

    size_t size = (size_t)width * height * sizeof(uint32_t);
    int fd = shm_open(name, O_RDONLY, 0);
    void *pixels = fd < 0 ? MAP_FAILED : mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
    if (fd >= 0)
        close(fd);
    shm_unlink(name); // both sides have it now, so nobody needs the name any more
    if (pixels == MAP_FAILED)
        return;

    bool is_first = !w->contents.pixels;
    if (!is_first)
        munmap(w->contents.pixels, w->size);
    w->contents = bitmap_make(pixels, width, height, width);
    w->size = size;
    if (!is_first) {
        damage(window_contents(w));
    } else if (w->options & WINDOW_POPUP) {
        bring_to_front(w);
        input_popup_opened(w);
    } else {
        stack[stack_size++] = w;
        window_activate(w);
    }
}

void window_close(struct window *w)
{
    if (w->is_minimized)
        damage_icons();
    else
        damage_window(w);
    input_forget(w);
    remove_from_stack(w);
    if (w->contents.pixels)
        munmap(w->contents.pixels, w->size);
    w->is_used = false;
    if (w == active) {
        active = NULL;
        activate_next();
    }
}

void windows_close_all(int fd)
{
    for (struct window *w = windows; w < windows + MAX_WINDOWS; w++) {
        if (w->is_used && w->fd == fd)
            window_close(w);
    }
}

void window_ask_to_close(struct window *w)
{
    bool was_sent = send_message(w, &(struct message){ .type = MESSAGE_CLOSE_REQUEST });
    if ((w->was_asked_to_close || !was_sent) && w->pid > 1)
        kill(w->pid, SIGKILL);
    w->was_asked_to_close = true;
}

// Changing the size

void window_move(struct window *w, struct rect outside)
{
    struct rect before = window_contents(w);
    damage_window(w);
    w->outside = outside;
    if (!w->is_maximized)
        w->normal = outside;
    damage_window(w);

    struct rect now = window_contents(w);
    if (now.width != before.width || now.height != before.height)
        send_message(w, &(struct message){
            .type = MESSAGE_RESIZED, .width = now.width, .height = now.height,
        });
}

void window_minimize(struct window *w)
{
    if (!(w->options & WINDOW_MINIMIZE) || w->is_minimized)
        return;
    damage_window(w);
    w->is_minimized = true;
    damage_icons();
    activate_next();
}

void window_restore(struct window *w)
{
    if (w->is_minimized) {
        damage_icons();
        w->is_minimized = false;
        window_activate(w);
    } else if (w->is_maximized) {
        window_toggle_maximized(w);
    }
}

void window_toggle_maximized(struct window *w)
{
    if (!(w->options & WINDOW_MAXIMIZE))
        return;
    w->is_maximized = !w->is_maximized;
    // The borders are outside of the screen then.
    window_move(w, w->is_maximized ? rect_shrink(desktop, -4) : w->normal);
}
