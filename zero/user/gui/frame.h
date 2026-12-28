// The frame around a window: borders, the title and the buttons in it.
#pragma once

#include "draw.h"

#define FRAME_TITLE_HEIGHT 18

#define FRAME_RESIZABLE 0x01
#define FRAME_MINIMIZE  0x02 // has this button
#define FRAME_MAXIMIZE  0x04
#define FRAME_ACTIVE    0x08
#define FRAME_MAXIMIZED 0x10 // so the button is for going back

enum frame_part {
    PART_NONE,
    PART_CONTENTS,
    PART_TITLE,
    PART_MENU, // the box in the top left
    PART_MINIMIZE,
    PART_MAXIMIZE,
    PART_BORDER,
};

// Which sides of a window the mouse is about to move.
#define EDGE_LEFT   1
#define EDGE_RIGHT  2
#define EDGE_TOP    4
#define EDGE_BOTTOM 8

// From the outside of a window to its contents, and back.
struct rect frame_contents(struct rect outside, unsigned flags);
struct rect frame_around(struct rect contents, unsigned flags);

// pressed is the button that is being held down, or PART_NONE. This doesn't draw anything
// inside.
void frame_draw(struct bitmap *to, struct rect outside, unsigned flags, const char *title,
                enum frame_part pressed);

// What is at this place. *edges is only used for PART_BORDER.
enum frame_part frame_find(struct rect outside, unsigned flags, int x, int y, int *edges);
