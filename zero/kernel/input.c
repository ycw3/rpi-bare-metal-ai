#include "input.h"

#include "arch/cpu.h"
#include "escape.h"
#include "kerrno.h"
#include "poll.h"
#include "thread.h"
#include "tty.h"

static volatile bool is_open;

// Events that haven't been read yet. The counters only ever go up; the remainder says
// where in the array to look.
#define EVENTS_SIZE 256
static struct input_event events[EVENTS_SIZE];
static volatile unsigned events_added, events_taken;

static void add(struct input_event event)
{
    if (events_added - events_taken == EVENTS_SIZE)
        return; // it's full, so the program probably doesn't work any more
    events[events_added++ % EVENTS_SIZE] = event;
    threads_wake(events);
    poll_changed();
}

void input_key(uint8_t key, uint8_t modifiers, char character, bool is_down)
{
    if (!is_open) {
        const char *escape = escape_for_key(key);
        if (is_down && escape) {
            while (*escape)
                tty_key_typed(&console, *escape++);
        } else if (is_down && character) {
            tty_key_typed(&console, character);
        }
        return;
    }
    add((struct input_event){
        .type = INPUT_KEY, .is_down = is_down, .key = key, .modifiers = modifiers,
        .character = character,
    });
}

void input_mouse(uint8_t buttons, int x, int y, int wheel)
{
    if (!is_open)
        return;

    // The mouse can move faster than the program reads. If only the position has changed,
    // add it to the last event instead of making another one.
    if (events_added != events_taken) {
        struct input_event *last = &events[(events_added - 1) % EVENTS_SIZE];
        if (last->type == INPUT_MOUSE && last->buttons == buttons) {
            last->x += x;
            last->y += y;
            last->wheel += wheel;
            return;
        }
    }
    add((struct input_event){
        .type = INPUT_MOUSE, .buttons = buttons, .x = x, .y = y, .wheel = wheel,
    });
}

int input_open(struct file *file)
{
    (void)file;
    if (is_open)
        return -EBUSY;
    events_taken = events_added; // forget what is left from the last time
    is_open = true;
    return 0;
}

int input_poll(struct file *file)
{
    (void)file;
    return events_added != events_taken ? POLLIN : 0;
}

void input_close(struct file *file)
{
    (void)file;
    is_open = false;
}

// Returns as many events as there are, but at least one, and only complete ones.
int input_read(struct file *file, void *buffer, size_t size)
{
    size_t room = size / sizeof(struct input_event);
    if (room == 0)
        return -EINVAL;

    int result = 0;
    uint32_t before = cpu_interrupts_block(); // events come from interrupts
    while (!result && events_added == events_taken) {
        if (file->flags & O_NONBLOCK)
            result = -EAGAIN;
        else if (!thread_wait(events))
            result = -ERESTART;
    }
    size_t count = 0;
    while (!result && count < room && events_added != events_taken)
        ((struct input_event *)buffer)[count++] = events[events_taken++ % EVENTS_SIZE];
    cpu_interrupts_restore(before);
    return result ? result : (int)(count * sizeof(struct input_event));
}
