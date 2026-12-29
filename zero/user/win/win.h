// The window server: the only program that uses the screen, the keyboard and the mouse.
// Every other program asks it for windows. See gui/protocol.h.
//
//   main.c      starts everything, and exchanges messages with the programs
//   windows.c   which windows there are, where they are, and which one is active
//   input.c     what happens when the user moves the mouse or presses a key
//   paint.c     puts the picture on the screen together
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include "gui/draw.h"
#include "gui/frame.h"
#include "gui/menu.h"
#include "gui/protocol.h"
#include "input_event.h"

struct window {
    bool is_used;
    int fd;            // the connection to its program
    unsigned number;   // which of its windows this is
    pid_t pid;         // of the program
    unsigned options;  // WINDOW_ constants
    char title[64];
    const struct icon *icon;
    enum cursor cursor;

    struct rect outside; // with the frame
    struct rect normal;  // the same, for when it's not maximized any more
    bool is_minimized, is_maximized;
    bool was_asked_to_close; // and the program hasn't answered yet

    // The contents, in memory that the program draws into. Until there are any, the window
    // isn't shown.
    struct bitmap contents;
    size_t size; // of that memory, in bytes
};

extern struct rect desktop; // the whole screen

// windows.c

#define MAX_WINDOWS 48

// The windows that are shown, or minimized, from the back to the front.
extern struct window *stack[MAX_WINDOWS];
extern int stack_size;

extern struct window *active; // gets the keyboard, or NULL

struct window *window_find(int fd, unsigned number); // or NULL
void window_open(int fd, const struct message *message);
void window_set_buffer(struct window *window, const struct message *message);
void window_close(struct window *window);
void windows_close_all(int fd); // for a program that has ended

unsigned window_frame_flags(const struct window *window);
struct rect window_contents(const struct window *window); // where they are on the screen
struct rect window_icon_place(const struct window *window); // when it's minimized
bool window_covers(const struct window *window, struct rect r); // completely

void window_activate(struct window *window); // and bring it to the front
void window_move(struct window *window, struct rect outside);
void window_minimize(struct window *window);
void window_restore(struct window *window);
void window_toggle_maximized(struct window *window);

// If the program hasn't even noticed the last time, it is stuck, and gets ended.
void window_ask_to_close(struct window *window);

// input.c

// Something that is drawn on top of all windows while the user is busy with it.
struct overlay {
    // The outline of a window that is being moved or resized.
    bool has_outline;
    struct rect outline;

    // The menu in the corner of a window.
    struct window *menu_window; // or NULL
    struct rect menu_place;
    int menu_selected;

    // The window that Alt-Tab will switch to.
    struct window *next_window; // or NULL

    // A button in the frame of a window that is being held down.
    struct window *pressed_window;
    enum frame_part pressed;

    int mouse_x, mouse_y;
    enum cursor cursor;
};
extern struct overlay overlay;
extern const struct menu window_menu;

void input_handle(const struct input_event *event);
void input_forget(const struct window *window); // it's about to disappear
void input_popup_opened(struct window *popup);

// paint.c

struct pointer {
    int x, y; // of the pixel that points at something
    const char *rows[17];
};
extern const struct pointer pointers[CURSOR_COUNT];

bool screen_open(void);
void damage(struct rect r); // this part of the screen has to be painted again
void paint(void);           // does that

struct rect switcher_place(void); // the box that shows what Alt-Tab will switch to

// main.c

// Never waits. Returns false if the program doesn't read its messages.
bool send_message(const struct window *window, const struct message *message);
