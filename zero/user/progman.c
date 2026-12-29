// progman: the Program Manager. Its window contains smaller ones, the groups, which contain
// icons for programs. When it ends, so does the whole window system.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gui/frame.h"
#include "gui/launch.h"
#include "gui/widget.h"

#define NAME "Program Manager"

#define MAX_GROUPS 9
#define MAX_ITEMS  24
#define CELL_WIDTH  78
#define CELL_HEIGHT 62
#define GROUP_FLAGS (FRAME_RESIZABLE | FRAME_MINIMIZE | FRAME_MAXIMIZE)

enum { OPEN, RUN, EXIT, CASCADE, TILE, ABOUT, FIRST_GROUP = 100 };

struct item {
    char name[40], command[100];
    const struct icon *icon;
};

static struct group {
    char name[40];
    struct item items[MAX_ITEMS];
    int count, selected;
    struct rect place; // relative to the window
    bool is_minimized, is_maximized;
} groups[MAX_GROUPS];
static int group_count;
static struct group *order[MAX_GROUPS]; // from the back to the front, where the active one is

static struct menu_item file_items[] = {
    { "&Open", "Enter", OPEN, false, false },
    { "&Run...", NULL, RUN, false, false },
    { NULL, NULL, 0, false, false },
    { "E&xit...", NULL, EXIT, false, false },
};
static char group_labels[MAX_GROUPS][48];
static struct menu_item window_items[3 + MAX_GROUPS] = {
    { "&Cascade", NULL, CASCADE, false, false },
    { "&Tile", NULL, TILE, false, false },
    { NULL, NULL, 0, false, false },
};
static struct menu_item help_items[] = {
    { "&About Program Manager...", NULL, ABOUT, false, false },
};
static struct menu menus[] = {
    { "&File", file_items, 4 },
    { "&Window", window_items, 3 },
    { "&Help", help_items, 1 },
};

// The list of programs

static char *trim(char *text)
{
    while (isspace((unsigned char)*text))
        text++;
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return text;
}

static void add_item(struct group *group, char *line)
{
    char *equals = strchr(line, '='), *comma = equals ? strchr(equals, ',') : NULL;
    if (!comma || group->count == MAX_ITEMS)
        return;
    *equals = *comma = '\0';
    struct item *item = &group->items[group->count++];
    snprintf(item->name, sizeof item->name, "%s", trim(line));
    snprintf(item->command, sizeof item->command, "%s", trim(comma + 1));
    item->icon = icon_find(trim(equals + 1));
}

static bool read_groups(const char *path)
{
    FILE *file = fopen(path, "r");
    if (!file)
        return false;
    char buffer[200];
    while (fgets(buffer, sizeof buffer, file)) {
        char *line = trim(buffer), *end = strchr(line, ']');
        if (line[0] == '[' && end && group_count < MAX_GROUPS) {
            *end = '\0';
            struct group *group = &groups[group_count];
            snprintf(group->name, sizeof group->name, "%s", line + 1);
            order[group_count++] = group;
        } else if (line[0] != ';' && group_count > 0) {
            add_item(&groups[group_count - 1], line);
        }
    }
    fclose(file);
    return group_count > 0;
}

// Where the groups are

static struct group *active_group(void)
{
    return order[group_count - 1];
}

static void bring_to_front(struct group *group)
{
    int to = 0;
    for (int i = 0; i < group_count; i++) {
        if (order[i] != group)
            order[to++] = order[i];
    }
    order[to] = group;
}

static unsigned flags_of(const struct group *group)
{
    return GROUP_FLAGS | (group == active_group() ? FRAME_ACTIVE : 0)
         | (group->is_maximized ? FRAME_MAXIMIZED : 0);
}

static struct rect place_of(const struct window *window, const struct group *group)
{
    return group->is_maximized ? window_inside(window) : group->place;
}

static struct rect contents_of(const struct window *window, const struct group *group)
{
    return frame_contents(place_of(window, group), flags_of(group));
}

static struct rect icon_place(const struct window *window, const struct group *group)
{
    int number = 0;
    for (const struct group *other = groups; other < group; other++)
        number += other->is_minimized;
    struct rect inside = window_inside(window);
    return rect_make(inside.x + 4 + number * CELL_WIDTH, inside.y + inside.height - CELL_HEIGHT,
                     CELL_WIDTH, CELL_HEIGHT);
}

static struct rect item_place(const struct window *window, const struct group *group, int number)
{
    struct rect r = contents_of(window, group);
    int columns = r.width / CELL_WIDTH;
    columns = columns < 1 ? 1 : columns;
    return rect_make(r.x + number % columns * CELL_WIDTH, r.y + 4 + number / columns * CELL_HEIGHT,
                     CELL_WIDTH, CELL_HEIGHT);
}

static void cascade(const struct window *window)
{
    struct rect inside = window_inside(window);
    for (int i = 0; i < group_count; i++) {
        order[i]->is_minimized = order[i]->is_maximized = false;
        order[i]->place = rect_make(inside.x + 6 + i * 24, inside.y + 6 + i * 24,
                                    inside.width * 2 / 3, inside.height * 3 / 5);
    }
}

static void tile(const struct window *window)
{
    struct rect inside = window_inside(window);
    int columns = group_count > 1 ? 2 : 1, rows = (group_count + columns - 1) / columns;
    for (int i = 0; i < group_count; i++) {
        // If the last row isn't full, the last group gets all of it.
        bool is_wide = i == group_count - 1 && group_count % columns;
        int width = inside.width / columns, height = inside.height / rows;
        groups[i].is_minimized = groups[i].is_maximized = false;
        groups[i].place = rect_make(inside.x + i % columns * width, inside.y + i / columns * height,
                                    is_wide ? inside.width : width, height);
    }
}

// Drawing

static void draw_icon_with_label(struct bitmap *to, struct rect r, const struct icon *icon,
                                 const char *name, bool is_selected)
{
    draw_icon(to, r.x + (r.width - ICON_SIZE) / 2, r.y + 2, icon);
    int width = text_width(&font_plain, name);
    width = width < r.width - 8 ? width : r.width - 8;
    struct rect label = rect_make(r.x + (r.width - width) / 2, r.y + ICON_SIZE + 6, width,
                                  font_plain.height + 2);
    if (is_selected)
        draw_fill(to, rect_make(label.x - 2, label.y, label.width + 4, label.height), NAVY);
    draw_text_centered(to, label, &font_plain, is_selected ? WHITE : BLACK, name);
}

static bool has_outline; // of a group that is being moved or resized
static struct rect outline;

static void draw(struct window *window)
{
    struct bitmap *to = &window->canvas;
    struct rect clip = to->clip;
    draw_fill(to, window_inside(window), WHITE);
    for (int i = 0; i < group_count; i++) { // these are behind the others
        if (order[i]->is_minimized)
            draw_icon_with_label(to, icon_place(window, order[i]), icon_find("group"),
                                 order[i]->name, order[i] == active_group());
    }
    for (int i = 0; i < group_count; i++) {
        const struct group *group = order[i];
        if (group->is_minimized)
            continue;
        to->clip = rect_intersect(clip, window_inside(window));
        frame_draw(to, place_of(window, group), flags_of(group), group->name, PART_NONE);
        struct rect contents = contents_of(window, group);
        draw_fill(to, contents, WHITE);
        to->clip = rect_intersect(to->clip, contents);
        for (int j = 0; j < group->count; j++)
            draw_icon_with_label(to, item_place(window, group, j), group->items[j].icon,
                                 group->items[j].name,
                                 group == active_group() && j == group->selected);
    }
    to->clip = clip;
    if (has_outline)
        draw_inverted_outline(to, outline, 3);
}

// What the user does

static enum { NOTHING, MOVING, RESIZING } activity;
static int edges, start_x, start_y;

static void open_selected(void)
{
    struct group *group = active_group();
    if (group->is_minimized)
        group->is_minimized = false;
    else if (group->selected < group->count)
        launch_command(NAME, group->items[group->selected].command);
}

static struct group *group_at(const struct window *window, int x, int y)
{
    for (int i = group_count - 1; i >= 0; i--) {
        if (!order[i]->is_minimized && rect_contains(place_of(window, order[i]), x, y))
            return order[i];
    }
    for (int i = 0; i < group_count; i++) {
        if (order[i]->is_minimized && rect_contains(icon_place(window, order[i]), x, y))
            return order[i];
    }
    return NULL;
}

static void press_in_contents(const struct window *window, struct group *group,
                              const struct mouse_event *event)
{
    for (int i = 0; i < group->count; i++) {
        if (rect_contains(item_place(window, group, i), event->x, event->y)) {
            group->selected = i;
            if (event->action == MOUSE_DOUBLE)
                open_selected();
        }
    }
}

static void press(struct window *window, const struct mouse_event *event)
{
    struct group *group = group_at(window, event->x, event->y);
    bool is_double = event->action == MOUSE_DOUBLE;
    if (!group)
        return;
    bring_to_front(group);
    if (group->is_minimized) {
        if (is_double)
            group->is_minimized = false;
        return;
    }
    start_x = event->x;
    start_y = event->y;
    switch (frame_find(place_of(window, group), flags_of(group), event->x, event->y, &edges)) {
    case PART_CONTENTS: press_in_contents(window, group, event); break;
    case PART_MINIMIZE: group->is_minimized = true; break;
    case PART_MAXIMIZE: group->is_maximized = !group->is_maximized; break;
    case PART_MENU:     group->is_minimized = is_double; break;
    case PART_BORDER:   activity = RESIZING; break;
    case PART_TITLE:
        if (is_double)
            group->is_maximized = !group->is_maximized;
        else if (!group->is_maximized)
            activity = MOVING;
        break;
    case PART_NONE: break;
    }
}

static struct rect new_place(const struct mouse_event *event)
{
    struct rect r = active_group()->place;
    int x = event->x - start_x, y = event->y - start_y;
    if (activity == MOVING)
        return rect_make(r.x + x, r.y + y, r.width, r.height);
    if (edges & EDGE_LEFT)
        r = rect_make(r.x + x, r.y, r.width - x, r.height);
    if (edges & EDGE_RIGHT)
        r.width += x;
    if (edges & EDGE_TOP)
        r = rect_make(r.x, r.y + y, r.width, r.height - y);
    if (edges & EDGE_BOTTOM)
        r.height += y;
    return r;
}

static void mouse(struct window *window, const struct mouse_event *event)
{
    if (event->action == MOUSE_DOWN || event->action == MOUSE_DOUBLE) {
        press(window, event);
    } else if (event->action == MOUSE_MOVE && activity != NOTHING) {
        has_outline = true;
        outline = new_place(event);
    } else if (event->action == MOUSE_UP && activity != NOTHING) {
        struct rect place = new_place(event);
        if (has_outline && place.width >= 100 && place.height >= 60)
            active_group()->place = place;
        has_outline = false;
        activity = NOTHING;
    } else {
        return;
    }
    window_redraw(window);
}

static void key(struct window *window, const struct key_event *event)
{
    struct group *group = active_group();
    if (!event->is_down)
        return;
    int columns = contents_of(window, group).width / CELL_WIDTH;
    int selected = group->selected;
    switch (event->key) {
    case KEY_LEFT:  selected--; break;
    case KEY_RIGHT: selected++; break;
    case KEY_UP:    selected -= columns; break;
    case KEY_DOWN:  selected += columns; break;
    case KEY_ENTER: open_selected(); break;
    case KEY_TAB:   bring_to_front(order[0]); break;
    }
    if (group == active_group() && selected >= 0 && selected < group->count)
        group->selected = selected;
    window_redraw(window);
}

static void exit_windows(struct window *window)
{
    static const char *const buttons[] = { "OK", "Cancel" };
    if (dialog_message("Exit", "question", "This will end your session.", buttons, 2) == 0)
        window_close(window);
}

static void command(struct window *window, int command)
{
    static const char *const buttons[] = { "OK" };
    static char last_command[100];
    switch (command) {
    case OPEN:    open_selected(); break;
    case EXIT:    exit_windows(window); break;
    case CASCADE: cascade(window); break;
    case TILE:    tile(window); break;
    case RUN:
        if (dialog_text("Run", "Command Line:", last_command, sizeof last_command))
            launch_command(NAME, last_command);
        break;
    case ABOUT:
        dialog_message("About Program Manager", "programs",
                       "Program Manager\n\nA window system for the Raspberry Pi Zero W,\n"
                       "in the style of 1992.", buttons, 1);
        break;
    default:
        bring_to_front(&groups[command - FIRST_GROUP]);
        active_group()->is_minimized = false;
    }
    window_redraw(window);
}

int main(void)
{
    if (!read_groups("/sd/progman.ini") && !read_groups("/progman.ini")) {
        dialog_error(NAME, "Cannot read the list of programs, /progman.ini.");
        return 1;
    }
    struct window *window = window_open(NAME, 24, 40, 580, 350, WINDOW_NORMAL);
    if (!window)
        return 1;
    for (int i = 0; i < group_count; i++) {
        snprintf(group_labels[i], sizeof group_labels[i], "&%d %.39s", i + 1, groups[i].name);
        window_items[3 + i] = (struct menu_item){ group_labels[i], NULL, FIRST_GROUP + i, false, false };
    }
    menus[1].count = 3 + group_count;
    window_set_icon(window, "programs");
    window_set_menus(window, menus, 3);
    window->draw = draw;
    window->mouse = mouse;
    window->key = key;
    window->command = command;
    window->close = exit_windows;
    tile(window);
    bring_to_front(&groups[0]);
    return gui_run();
}
