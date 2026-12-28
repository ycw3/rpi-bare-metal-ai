// Controls: the things in a window that the user can click on or type into.
//
// A program adds them to its window and says where they are. They draw themselves, react to
// the mouse and the keyboard, and call a function of the program when something happens.
#pragma once

#include "menu.h"
#include "window.h"

struct widget {
    const struct widget_type *type;
    struct window *window;
    struct rect place; // the program can change this, and should redraw the window then
    struct widget *next;
    void *data; // for the program
};

// What a kind of control can do. Positions are relative to the window.
struct widget_type {
    bool takes_focus; // can be selected with Tab, and gets the keyboard then
    enum cursor cursor;
    void (*draw)(struct widget *widget, struct bitmap *to);
    void (*mouse)(struct widget *widget, const struct mouse_event *event);
    bool (*key)(struct widget *widget, const struct key_event *event); // false: not for me
    void (*focus_changed)(struct widget *widget, bool has_focus);
    void (*free)(struct widget *widget);
};

// For making new kinds. The structure has to start with a struct widget, and must come from
// malloc().
void widget_add(struct window *window, struct widget *widget, const struct widget_type *type);
void widget_redraw(struct widget *widget);
void widget_focus(struct widget *widget); // it gets the keyboard from now on
bool widget_has_focus(const struct widget *widget);

// Buttons

struct button {
    struct widget widget;
    char label[32];
    bool is_pressed;
    void (*action)(struct button *button);
};

struct button *button_add(struct window *window, struct rect place, const char *label,
                          void (*action)(struct button *button));
// The buttons that Enter and Escape press.
void button_make_default(struct button *button);
void button_make_cancel(struct button *button);
// Presses the button that has this letter underlined. Returns false if there is none.
bool button_press_letter(struct window *window, char letter);

// Menus

#define MENU_BAR_HEIGHT 20

// Gives the window a menu bar. When the user chooses an item, or presses the keys that it has
// as its shortcut, window->command() is called.
void window_set_menus(struct window *window, const struct menu *menus, int count);
struct rect window_inside(const struct window *window); // what is left below the menu bar

// Scroll bars. These aren't controls of their own, but parts of others.

#define SCROLL_BAR_WIDTH 17

struct scroll_bar {
    struct rect place;
    bool is_horizontal;
    int total;    // how much there is
    int visible;  // how much of that can be seen at once
    int position; // where the visible part starts
    int step;     // how far the arrows move it

    void (*changed)(void *owner); // the user has moved it
    void *owner;

    int held_part, grabbed_at; // for scroll_bar.c
};

void scroll_bar_draw(const struct scroll_bar *bar, struct bitmap *to);
void scroll_bar_mouse(struct scroll_bar *bar, const struct mouse_event *event);
void scroll_bar_release(struct scroll_bar *bar); // before it disappears
// Moves it to this position, or as close as possible. Returns whether that changed anything.
bool scroll_bar_move(struct scroll_bar *bar, int position);

// Lists

struct list {
    struct widget widget;
    int count;
    int selected; // or -1
    int row_height;
    struct scroll_bar bar;

    // Draws one row. The background is already there.
    void (*draw_row)(struct list *list, int row, struct bitmap *to, struct rect place,
                     uint32_t color);
    void (*selection_changed)(struct list *list); // or NULL
    void (*opened)(struct list *list);            // a double click, or Enter
    // The text to compare when the user types a letter to go to a row, or NULL.
    const char *(*get_text)(struct list *list, int row);
};

struct list *list_add(struct window *window, struct rect place);
void list_set_count(struct list *list, int count); // when there are other rows now
void list_select(struct list *list, int row);      // and make sure that it is visible

// Text that can be edited

struct editor {
    struct widget widget;
    const struct font *font;
    bool is_single_line;
    bool is_modified;                         // since the program last set it to false
    void (*changed)(struct editor *editor);   // or NULL

    // For editor.c.
    char *text;
    int length, capacity;
    int cursor, anchor; // what is between them is selected
    int wanted_x;       // where the cursor goes when it moves up or down
    bool is_cursor_visible;
    struct scroll_bar vertical, horizontal;
    char *undo_text;
    int undo_length, undo_cursor;
    bool is_typing;
};

struct editor *editor_add(struct window *window, struct rect place, bool is_single_line);
void editor_set_text(struct editor *editor, const char *text, int length);
// The text ends with a \0, and is valid until it changes.
const char *editor_get_text(struct editor *editor);
void editor_insert(struct editor *editor, const char *text, int length); // or replace the selection
bool editor_has_selection(const struct editor *editor);
void editor_select(struct editor *editor, int start, int end);
void editor_copy(struct editor *editor);
void editor_paste(struct editor *editor);
void editor_undo(struct editor *editor);

// Dialogs. These wait until the user has answered.

// Shows a message with up to three buttons. The last one also is for Escape. Returns which
// one it was. The text can have several lines.
int dialog_message(const char *title, const char *icon, const char *text,
                   const char *const *buttons, int count);
void dialog_error(const char *title, const char *text); // with only "OK"

// Asks for a line of text. It starts with what is in the buffer. Returns false for "Cancel".
bool dialog_text(const char *title, const char *question, char *buffer, size_t size);

// Asks for the path of a file, starting with the directory of the one in the buffer.
bool dialog_file(const char *title, char *path, size_t size);

// For window.c

void widgets_draw(struct window *window);
void widgets_mouse(struct window *window, const struct mouse_event *event);
void widgets_key(struct window *window, const struct key_event *event);
void widgets_focus_changed(struct window *window);
void widgets_free(struct window *window);
