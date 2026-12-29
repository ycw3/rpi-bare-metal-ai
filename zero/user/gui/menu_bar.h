// The menu bar at the top of a window. Only for widget.c. See window_set_menus() in widget.h.
#pragma once

#include "window.h"

void menu_bar_draw(struct window *window);
void menu_bar_close(struct window *window); // the menu that is open, if there is one

// These return true if the event was for the menu bar.
bool menu_bar_mouse(struct window *window, const struct mouse_event *event);
bool menu_bar_key(struct window *window, const struct key_event *event);
