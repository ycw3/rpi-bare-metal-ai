// Menus: a list of commands to choose from. These functions only draw one and find out what
// is where. The window server uses them for the menu in the corner of each window, and
// programs for the ones below their menu bar.
#pragma once

#include "draw.h"

struct menu_item {
    const char *text;     // NULL makes a line between two groups
    const char *shortcut; // shown on the right, or NULL
    int command;
    bool is_disabled, is_checked;
};

struct menu {
    const char *title;
    struct menu_item *items;
    int count;
};

// Labels can have a & before one letter. It isn't shown, but the letter is underlined.
int label_width(const char *label);
void draw_label(struct bitmap *to, int x, int y, uint32_t color, const char *label);
char label_key(const char *label); // the letter, in lower case, or 0

void menu_get_size(const struct menu *menu, int *width, int *height);
// selected is the number of an item, or -1.
void menu_draw(struct bitmap *to, struct rect r, const struct menu *menu, int selected);
// Returns the number of the item at this place, or -1 if there is none that can be chosen.
int menu_find(const struct menu *menu, struct rect r, int x, int y);
// Returns the next item that can be chosen, in a direction of 1 or -1.
int menu_next(const struct menu *menu, int selected, int direction);
// Returns the item whose label has this letter, or -1.
int menu_find_key(const struct menu *menu, char key);
