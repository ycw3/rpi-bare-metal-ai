// winfile: the File Manager. Directories are on the left, and what is in one of them on the
// right.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gui/launch.h"
#include "gui/widget.h"

#define NAME          "File Manager"
#define PATH_SIZE     256
#define BAR_HEIGHT    34 // for the buttons at the top
#define STATUS_HEIGHT 22

enum { OPEN, RUN, COPY, RENAME, DELETE, NEW_DIRECTORY, EXIT, REFRESH, ABOUT };

static struct menu_item file_items[] = {
    { "&Open", "Enter", OPEN, false, false },
    { "&Run...", NULL, RUN, false, false },
    { NULL, NULL, 0, false, false },
    { "&Copy...", NULL, COPY, false, false },
    { "Re&name...", NULL, RENAME, false, false },
    { "&Delete...", "Del", DELETE, false, false },
    { "Cr&eate Directory...", NULL, NEW_DIRECTORY, false, false },
    { NULL, NULL, 0, false, false },
    { "E&xit", NULL, EXIT, false, false },
};
static struct menu_item view_items[] = {
    { "&Refresh", "F5", REFRESH, false, false },
};
static struct menu_item help_items[] = {
    { "&About File Manager...", NULL, ABOUT, false, false },
};
static const struct menu menus[] = {
    { "&File", file_items, 9 },
    { "&View", view_items, 1 },
    { "&Help", help_items, 1 },
};

// The directories that are shown on the left. The ones inside a directory follow it, with a
// depth that is larger by one.
static struct directory {
    char path[PATH_SIZE];
    int depth;
    bool is_open;
} *directories;
static int directory_count, directory_room;

// What is on the right.
static struct entry {
    char name[256];
    bool is_directory;
    long long size;
} *entries;
static int entry_count, entry_room;
static char here[PATH_SIZE] = "/";

static struct window *main_window;
static struct list *tree, *files;

static void report(const char *what)
{
    char text[400];
    snprintf(text, sizeof text, "%.300s\n%s.", what, strerror(errno));
    dialog_error(NAME, text);
}

// Makes sure that there is room for one more in an array.
static void *make_room(void *array, int count, int *room, size_t size)
{
    if (count < *room)
        return array;
    *room = *room ? *room * 2 : 32;
    array = realloc(array, *room * size);
    if (!array)
        exit(1);
    return array;
}

static void join(char *result, const char *directory, const char *name)
{
    if (snprintf(result, PATH_SIZE, "%s/%s", strcmp(directory, "/") == 0 ? "" : directory, name)
        >= PATH_SIZE)
        result[0] = '\0'; // no such file, then
}

static const char *last_part(const char *path)
{
    return path[1] ? strrchr(path, '/') + 1 : path;
}

// The left side

static void insert_directory(int at, const char *path, int depth)
{
    directories = make_room(directories, directory_count, &directory_room, sizeof *directories);
    memmove(&directories[at + 1], &directories[at], (directory_count - at) * sizeof *directories);
    directory_count++;
    directories[at] = (struct directory){ .depth = depth };
    strcpy(directories[at].path, path);
}

static void open_directory(int number)
{
    if (directories[number].is_open)
        return;
    directories[number].is_open = true;
    int depth = directories[number].depth + 1, first = number + 1, last = first;
    char path[PATH_SIZE], parent[PATH_SIZE];
    strcpy(parent, directories[number].path); // the array may move
    DIR *directory = opendir(parent);
    struct dirent *entry;
    while (directory && (entry = readdir(directory))) {
        if (entry->d_type != DT_DIR)
            continue;
        join(path, parent, entry->d_name);
        int at = first;
        while (at < last && strcmp(directories[at].path, path) < 0)
            at++;
        insert_directory(at, path, depth);
        last++;
    }
    if (directory)
        closedir(directory);
}

static void close_directory(int number)
{
    int end = number + 1;
    while (end < directory_count && directories[end].depth > directories[number].depth)
        end++;
    memmove(&directories[number + 1], &directories[end],
            (directory_count - end) * sizeof *directories);
    directory_count -= end - number - 1;
    directories[number].is_open = false;
}

static void update_tree(int selected)
{
    void (*function)(struct list *) = tree->selection_changed;
    tree->selection_changed = NULL; // it's us, not the user
    int position = tree->bar.position;
    list_set_count(tree, directory_count);
    scroll_bar_move(&tree->bar, position);
    list_select(tree, selected);
    tree->selection_changed = function;
}

// Opens everything on the way to the current directory, and selects it.
static void show_in_tree(void)
{
    for (int i = 0; i < directory_count; i++) {
        const char *path = directories[i].path;
        size_t length = strlen(path);
        if (strcmp(path, here) == 0) {
            update_tree(i);
            return;
        }
        if (strcmp(path, "/") == 0 || (strncmp(path, here, length) == 0 && here[length] == '/'))
            open_directory(i);
    }
    update_tree(0);
}

// The right side

static int compare_entries(const void *a, const void *b)
{
    const struct entry *x = a, *y = b;
    if (x->is_directory != y->is_directory)
        return y->is_directory - x->is_directory;
    return strcmp(x->name, y->name);
}

static void add_entry(const char *name, bool is_directory)
{
    entries = make_room(entries, entry_count, &entry_room, sizeof *entries);
    struct entry *entry = &entries[entry_count++];
    *entry = (struct entry){ .is_directory = is_directory };
    snprintf(entry->name, sizeof entry->name, "%s", name);
    char path[PATH_SIZE];
    struct stat info;
    join(path, here, name);
    if (!is_directory && stat(path, &info) == 0)
        entry->size = info.st_size;
}

static void read_entries(void)
{
    entry_count = 0;
    if (strcmp(here, "/") != 0)
        add_entry("..", true);
    DIR *directory = opendir(here);
    struct dirent *entry;
    while (directory && (entry = readdir(directory)))
        add_entry(entry->d_name, entry->d_type == DT_DIR);
    if (!directory)
        report(here);
    else
        closedir(directory);
    qsort(entries, entry_count, sizeof *entries, compare_entries);
    list_set_count(files, entry_count);

    char title[100];
    snprintf(title, sizeof title, NAME " - %.70s", here);
    window_set_title(main_window, title);
    window_redraw(main_window);
}

static void go_to(const char *path)
{
    snprintf(here, sizeof here, "%s", path);
    read_entries();
    show_in_tree();
}

// Reads everything again, but leaves the same directories open.
static void refresh(void)
{
    struct directory *before = directories;
    int count_before = directory_count;
    directories = NULL;
    directory_count = directory_room = 0;
    insert_directory(0, "/", 0);
    open_directory(0);
    for (int i = 1; i < directory_count; i++) {
        for (int j = 0; j < count_before; j++) {
            if (before[j].is_open && strcmp(directories[i].path, before[j].path) == 0)
                open_directory(i);
        }
    }
    free(before);
    read_entries();
    show_in_tree();
}

static struct entry *selected_entry(void) // or NULL
{
    return files->selected >= 0 ? &entries[files->selected] : NULL;
}

// Drawing

static void draw_small_folder(struct bitmap *to, int x, int y)
{
    draw_fill(to, rect_make(x + 1, y + 1, 5, 2), YELLOW);
    draw_fill(to, rect_make(x, y + 3, 14, 8), YELLOW);
    draw_outline(to, rect_make(x, y + 2, 14, 9), BLACK);
    draw_outline(to, rect_make(x, y, 7, 3), BLACK);
}

static void draw_small_document(struct bitmap *to, int x, int y)
{
    draw_fill(to, rect_make(x + 2, y, 9, 11), WHITE);
    draw_outline(to, rect_make(x + 2, y, 9, 11), BLACK);
    for (int i = 2; i < 9; i += 2)
        draw_fill(to, rect_make(x + 4, y + i, 5, 1), GRAY);
}

static void draw_directory(struct list *list, int row, struct bitmap *to, struct rect r,
                           uint32_t color)
{
    (void)list;
    const struct directory *directory = &directories[row];
    int x = r.x + 5 + directory->depth * 16;
    draw_small_folder(to, x, r.y + 3);
    draw_text(to, x + 19, r.y + 2, &font_bold, color, last_part(directory->path));
}

static void draw_file(struct list *list, int row, struct bitmap *to, struct rect r, uint32_t color)
{
    (void)list;
    const struct entry *entry = &entries[row];
    if (entry->is_directory)
        draw_small_folder(to, r.x + 5, r.y + 3);
    else
        draw_small_document(to, r.x + 5, r.y + 3);
    char size[24] = "";
    if (!entry->is_directory)
        snprintf(size, sizeof size, "%lld", entry->size);
    int width = text_width(&font_bold, size);
    draw_text_left(to, rect_make(r.x + 24, r.y, r.width - 40 - width, r.height), &font_bold, color,
                   entry->name);
    draw_text(to, r.x + r.width - 8 - width, r.y + 2, &font_bold, color, size);
}

static void draw(struct window *window)
{
    struct bitmap *to = &window->canvas;
    struct rect inside = window_inside(window);
    draw_fill(to, inside, SILVER);

    long long total = 0;
    int count = 0;
    for (int i = 0; i < entry_count; i++) {
        total += entries[i].size;
        count += !entries[i].is_directory;
    }
    char status[80];
    snprintf(status, sizeof status, "%d file%s, %lld bytes", count, count == 1 ? "" : "s", total);
    struct rect bar = rect_make(inside.x + 4, inside.y + inside.height - STATUS_HEIGHT + 3,
                                inside.width - 8, STATUS_HEIGHT - 6);
    draw_sunken(to, bar, 1);
    draw_text(to, bar.x + 6, bar.y + 3, &font_plain, BLACK, status);
}

static void resized(struct window *window)
{
    struct rect inside = window_inside(window);
    int top = inside.y + BAR_HEIGHT, height = inside.height - BAR_HEIGHT - STATUS_HEIGHT;
    int left = inside.width * 2 / 5;
    tree->widget.place = rect_make(-1, top, left + 1, height);
    files->widget.place = rect_make(left + 3, top, inside.width - left - 2, height);
}

// Commands

static bool copy_file(const char *from, const char *to)
{
    char buffer[4096];
    int in = open(from, O_RDONLY), out = in < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_EXCL, 0644);
    int length = -1;
    while (out >= 0 && (length = read(in, buffer, sizeof buffer)) > 0) {
        if (write(out, buffer, length) != length) {
            length = -1;
            break;
        }
    }
    int error = errno;
    if (in >= 0)
        close(in);
    if (out >= 0 && close(out) < 0)
        length = -1;
    errno = error;
    return length == 0;
}

static void open_entry(void)
{
    const struct entry *entry = selected_entry();
    char path[PATH_SIZE];
    if (!entry)
        return;
    if (strcmp(entry->name, "..") == 0) {
        strcpy(path, here);
        char *last = strrchr(path, '/');
        last[last == path] = '\0'; // keep the first / if it is the only one
        go_to(path);
        return;
    }
    join(path, here, entry->name);
    if (entry->is_directory)
        go_to(path);
    else
        launch_file(NAME, path);
}

// For the commands that need a file or a directory that the user has selected.
static void change_entry(int command, const struct entry *entry)
{
    static const char *const buttons[] = { "&Yes", "&No" };
    char path[PATH_SIZE], other[PATH_SIZE], text[400];
    join(path, here, entry->name);
    bool works = true;
    if (command == DELETE) {
        snprintf(text, sizeof text, "Delete %.200s?", path);
        if (dialog_message("Confirm Delete", "question", text, buttons, 2) != 0)
            return;
        works = remove(path) == 0;
    } else {
        snprintf(text, sizeof text, "%s %.200s to:", command == COPY ? "Copy" : "Rename", entry->name);
        strcpy(other, path);
        if (!dialog_text(command == COPY ? "Copy" : "Rename", text, other, sizeof other))
            return;
        works = command == COPY ? copy_file(path, other) : rename(path, other) == 0;
    }
    if (!works)
        report(path);
    refresh();
}

static void command(struct window *window, int command)
{
    static const char *const buttons[] = { "OK" };
    static char last_command[100];
    const struct entry *entry = selected_entry();
    char name[PATH_SIZE] = "", path[PATH_SIZE];
    switch (command) {
    case OPEN:    open_entry(); break;
    case REFRESH: refresh(); break;
    case EXIT:    window_close(window); break;
    case RUN:
        if (dialog_text("Run", "Command Line:", last_command, sizeof last_command))
            launch_command(NAME, last_command);
        break;
    case COPY:
    case RENAME:
    case DELETE:
        change_entry(command, entry);
        break;
    case NEW_DIRECTORY:
        if (!dialog_text("Create Directory", "Name:", name, sizeof name) || !name[0])
            break;
        join(path, here, name);
        if (mkdir(name[0] == '/' ? name : path, 0755) < 0)
            report(name);
        refresh();
        break;
    case ABOUT:
        dialog_message("About File Manager", "files",
                       "File Manager\n\nFiles in memory are gone when the power is.\n"
                       "The ones in /sd are on the SD card.", buttons, 1);
        break;
    }
}

static void prepare_menus(struct window *window)
{
    (void)window;
    const struct entry *entry = selected_entry();
    bool is_real = entry && strcmp(entry->name, "..") != 0;
    file_items[0].is_disabled = !entry;
    file_items[3].is_disabled = !is_real || entry->is_directory;
    file_items[4].is_disabled = file_items[5].is_disabled = !is_real;
}

// What the lists do

static void tree_selected(struct list *list)
{
    snprintf(here, sizeof here, "%s", directories[list->selected].path);
    read_entries();
}

static void tree_opened(struct list *list)
{
    int number = list->selected;
    if (directories[number].is_open)
        close_directory(number);
    else
        open_directory(number);
    update_tree(number);
}

static void file_opened(struct list *list)
{
    (void)list;
    open_entry();
}

static const char *file_text(struct list *list, int row)
{
    (void)list;
    return entries[row].name;
}

static void go_to_memory(struct button *button)
{
    (void)button;
    go_to("/");
}

static void go_to_card(struct button *button)
{
    (void)button;
    go_to("/sd");
}

int main(void)
{
    main_window = window_open(NAME, ANYWHERE, ANYWHERE, 560, 360, WINDOW_NORMAL);
    if (!main_window)
        return 1;
    window_set_icon(main_window, "files");
    window_set_menus(main_window, menus, 3);
    main_window->draw = draw;
    main_window->resized = resized;
    main_window->command = command;
    main_window->prepare_menus = prepare_menus;

    files = list_add(main_window, rect_make(0, 0, 0, 0)); // first, so that it has the keyboard
    files->draw_row = draw_file;
    files->get_text = file_text;
    files->opened = file_opened;
    tree = list_add(main_window, rect_make(0, 0, 0, 0));
    tree->draw_row = draw_directory;
    tree->selection_changed = tree_selected;
    tree->opened = tree_opened;
    int top = MENU_BAR_HEIGHT + (BAR_HEIGHT - 24) / 2;
    button_add(main_window, rect_make(6, top, 84, 24), "&Memory", go_to_memory);
    button_add(main_window, rect_make(96, top, 84, 24), "&SD card", go_to_card);
    resized(main_window);
    refresh();
    return gui_run();
}
