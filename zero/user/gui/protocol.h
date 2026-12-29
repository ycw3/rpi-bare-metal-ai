// What programs and the window server say to each other.
//
// A program connects to the server's socket, and then both send messages of a fixed size.
// The contents of a window are not part of any message. They are in memory that the program
// and the server share: the program draws there, and then says which part has changed.
#pragma once

#include <stdint.h>

#define SERVER_NAME "/tmp/.windows"

enum message_type {
    // From the program. It chooses the numbers of its windows.
    MESSAGE_OPEN,   // x, y, width and height of the contents, flags, value: pid, text: title
    MESSAGE_BUFFER, // width, height, text: name of the memory, for shm_open()
    MESSAGE_CHANGED, // x, y, width, height: this part has new contents
    MESSAGE_TITLE,  // text
    MESSAGE_ICON,   // text: the name of the icon, for when the window is minimized
    MESSAGE_CURSOR, // value: one of enum cursor
    MESSAGE_CLOSE,  // the window should disappear
    MESSAGE_ALIVE,  // the answer to MESSAGE_CLOSE_REQUEST, whatever happens then

    // From the server.
    MESSAGE_RESIZED, // width, height: the user wants the contents to have this size
    MESSAGE_PLACED,  // x, y: where a popup really is, relative to its parent
    MESSAGE_FOCUS,   // value: whether this window gets the keyboard from now on
    MESSAGE_MOUSE,   // x, y, flags: buttons that are down, value: one of enum mouse_action
    MESSAGE_KEY,     // key, modifiers and character: value: whether it's down
    MESSAGE_CLOSE_REQUEST, // the user wants to close the window
};

struct message {
    uint16_t type;
    uint16_t window;
    int32_t x, y, width, height;
    uint32_t flags;
    int32_t value;
    uint8_t key, modifiers, character, unused;
    char text[64];
};

// For MESSAGE_OPEN.
#define WINDOW_RESIZABLE 0x01
#define WINDOW_MINIMIZE  0x02 // has a button for that
#define WINDOW_MAXIMIZE  0x04
#define WINDOW_POPUP     0x08 // has no frame, and gets the mouse until it's closed: a menu
#define WINDOW_DIALOG    0x10 // the program's other windows don't work until it's closed
#define WINDOW_NORMAL    (WINDOW_RESIZABLE | WINDOW_MINIMIZE | WINDOW_MAXIMIZE)

// For x in MESSAGE_OPEN: let the server choose. For a popup, x and y are relative to the
// contents of the window that has the keyboard.
#define ANYWHERE (-0x8000)

enum mouse_action {
    MOUSE_MOVE,
    MOUSE_DOWN,
    MOUSE_DOUBLE, // pressed a second time, soon after the first
    MOUSE_UP,
    MOUSE_WHEEL, // width: how far, down is positive
};

enum cursor {
    CURSOR_ARROW,
    CURSOR_TEXT,
    CURSOR_HORIZONTAL, // these four are for changing the size of something
    CURSOR_VERTICAL,
    CURSOR_DIAGONAL_DOWN,
    CURSOR_DIAGONAL_UP,
    CURSOR_COUNT,
};
