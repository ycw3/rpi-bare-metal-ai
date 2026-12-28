// Windows, for the programs that have them.
//
// A program opens a window, fills in the functions that it wants to have called, and then
// calls gui_run(). From then on, everything happens in those functions.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "draw.h"
#include "input_event.h"
#include "protocol.h"

struct mouse_event {
    enum mouse_action action;
    int x, y;    // relative to the top left of the contents. They can be outside
    int buttons; // that are down now
    int wheel;   // for MOUSE_WHEEL
};

struct key_event {
    bool is_down;
    int key;       // KEY_ constants in input_event.h
    int modifiers; // MODIFIER_ constants
    char character;
};

struct window {
    struct bitmap canvas; // the contents
    void *data;           // for the program

    // Any of these can be NULL. draw() should draw everything. The clip rectangle makes sure
    // that only what is needed really changes.
    void (*draw)(struct window *window);
    void (*mouse)(struct window *window, const struct mouse_event *event);
    void (*key)(struct window *window, const struct key_event *event);
    void (*resized)(struct window *window); // before draw(), when the size has changed
    // Without this, the window simply closes.
    void (*close)(struct window *window);
    // The user has chosen something from a menu. See widget.h.
    void (*command)(struct window *window, int command);
    void (*prepare_menus)(struct window *window); // called before one opens

    // For the library.
    unsigned number;
    size_t size;
    struct rect dirty;
    bool has_focus, is_closed;
    struct window *next;
    int x, y; // of a popup

    // For widget.c.
    struct widget *widgets, *focused, *captured, *default_button, *cancel_button;
    const struct menu *menus;
    int menu_count, open_menu; // -1 if none is open
};

// Returns NULL if there is no window server. options is made of WINDOW_ constants. x and y
// can be ANYWHERE.
struct window *window_open(const char *title, int x, int y, int width, int height,
                           unsigned options);
// The window doesn't exist any more after this. If it was the last one, the program ends when
// it returns to gui_run().
void window_close(struct window *window);

void window_set_title(struct window *window, const char *title);
void window_set_icon(struct window *window, const char *icon);
void window_set_cursor(struct window *window, enum cursor cursor);

// Has draw() called soon, for this part or for everything.
void window_redraw_part(struct window *window, struct rect part);
void window_redraw(struct window *window);

// Calls the windows' functions, until the last window is closed. Returns what main() should
// return.
int gui_run(void);

// The same, but only until this window is closed: for dialogs.
void gui_run_until_closed(struct window *window);

// Calls a function when a file has something to read, and stops doing that.
void gui_watch(int fd, void (*function)(void *data), void *data);
void gui_unwatch(int fd);

// Calls a function again and again, and stops doing that. Up to eight can run at a time.
void gui_every(int milliseconds, void (*function)(void *data), void *data);
void gui_stop(void (*function)(void *data), void *data);
