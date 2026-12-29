// Small windows that ask something. While one is open, the program's other windows don't work.

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "widget.h"

#define BUTTON_WIDTH  80
#define BUTTON_HEIGHT 26
#define SPACE         14

static int answer; // which button it was

static void press(struct button *button)
{
    answer = (int)button->widget.data;
    window_close(button->widget.window);
}

static void cancel(struct window *window)
{
    answer = -1;
    window_close(window);
}

static void add_button(struct window *window, int number, struct rect place, const char *label,
                       bool is_default, bool is_cancel)
{
    struct button *button = button_add(window, place, label, press);
    button->widget.data = (void *)number;
    if (is_default)
        button_make_default(button);
    if (is_cancel)
        button_make_cancel(button);
}

// Messages

struct message_box {
    const struct icon *icon;
    const char *text;
};

static void draw_message(struct window *window)
{
    const struct message_box *box = window->data;
    struct bitmap *to = &window->canvas;
    draw_fill(to, rect_make(0, 0, to->width, to->height), WHITE);
    draw_icon(to, SPACE, SPACE, box->icon);
    int y = SPACE + 2;
    for (const char *line = box->text; line;) {
        const char *end = strchr(line, '\n');
        int length = end ? end - line : (int)strlen(line);
        draw_text_n(to, 2 * SPACE + ICON_SIZE, y, &font_bold, BLACK, line, length);
        y += font_bold.height + 3;
        line = end ? end + 1 : NULL;
    }
}

int dialog_message(const char *title, const char *icon, const char *text,
                   const char *const *buttons, int count)
{
    int text_right = 0, lines = 0;
    for (const char *line = text; line; lines++) {
        const char *end = strchr(line, '\n');
        int length = end ? end - line : (int)strlen(line);
        int width = text_width_n(&font_bold, line, length);
        text_right = width > text_right ? width : text_right;
        line = end ? end + 1 : NULL;
    }
    int buttons_width = count * (BUTTON_WIDTH + SPACE) - SPACE;
    int width = 3 * SPACE + ICON_SIZE + text_right;
    if (width < buttons_width + 2 * SPACE)
        width = buttons_width + 2 * SPACE;
    int text_height = lines * (font_bold.height + 3);
    int height = SPACE + (text_height > ICON_SIZE ? text_height : ICON_SIZE) + SPACE
               + BUTTON_HEIGHT + SPACE;

    struct message_box box = { icon_find(icon), text };
    struct window *window = window_open(title, ANYWHERE, ANYWHERE, width, height, WINDOW_DIALOG);
    if (!window)
        return -1;
    window->data = &box;
    window->draw = draw_message;
    window->close = cancel;
    for (int i = 0; i < count; i++) {
        struct rect place = rect_make((width - buttons_width) / 2 + i * (BUTTON_WIDTH + SPACE),
                                      height - SPACE - BUTTON_HEIGHT, BUTTON_WIDTH, BUTTON_HEIGHT);
        add_button(window, i, place, buttons[i], i == 0, i == count - 1);
    }
    gui_run_until_closed(window);
    return answer < 0 ? count - 1 : answer;
}

void dialog_error(const char *title, const char *text)
{
    static const char *const buttons[] = { "OK" };
    dialog_message(title, "error", text, buttons, 1);
}

// Asking for text

struct question {
    const char *text;
    struct editor *editor;
    struct list *list; // only for files
    char *buffer;
    size_t size;
};

static void draw_question(struct window *window)
{
    const struct question *question = window->data;
    struct bitmap *to = &window->canvas;
    draw_fill(to, rect_make(0, 0, to->width, to->height), WHITE);
    draw_text(to, SPACE, SPACE, &font_bold, BLACK, question->text);
}

static void accept_text(struct button *button)
{
    struct question *question = button->widget.window->data;
    snprintf(question->buffer, question->size, "%s", editor_get_text(question->editor));
    press(button);
}

static void add_text_buttons(struct window *window, int x, int y)
{
    add_button(window, 1, rect_make(x, y, BUTTON_WIDTH, BUTTON_HEIGHT), "OK", true, false);
    ((struct button *)window->default_button)->action = accept_text;
    add_button(window, -1, rect_make(x, y + BUTTON_HEIGHT + 8, BUTTON_WIDTH, BUTTON_HEIGHT),
               "Cancel", false, true);
}

bool dialog_text(const char *title, const char *text, char *buffer, size_t size)
{
    const int width = 380, height = 2 * SPACE + 2 * BUTTON_HEIGHT + 8;
    struct question question = { .text = text, .buffer = buffer, .size = size };
    struct window *window = window_open(title, ANYWHERE, ANYWHERE, width, height, WINDOW_DIALOG);
    if (!window)
        return false;
    window->data = &question;
    window->draw = draw_question;
    window->close = cancel;
    int right = width - SPACE - BUTTON_WIDTH;
    question.editor = editor_add(window, rect_make(SPACE, 42, right - 2 * SPACE, 24), true);
    editor_set_text(question.editor, buffer, strlen(buffer));
    editor_select(question.editor, 0, strlen(buffer));
    add_text_buttons(window, right, SPACE);
    gui_run_until_closed(window);
    return answer == 1;
}

// Asking for a file

#define MAX_ENTRIES 200

static struct entry {
    char name[256];
    bool is_directory;
} entries[MAX_ENTRIES];
static int entry_count;
static char directory_path[256];

static int compare_entries(const void *a, const void *b)
{
    const struct entry *x = a, *y = b;
    if (x->is_directory != y->is_directory)
        return y->is_directory - x->is_directory;
    return strcmp(x->name, y->name);
}

static void add_entry(const char *name, bool is_directory)
{
    if (entry_count == MAX_ENTRIES)
        return;
    struct entry *entry = &entries[entry_count++];
    snprintf(entry->name, sizeof entry->name, "%s", name);
    entry->is_directory = is_directory;
}

static void read_directory(struct list *list, const char *path)
{
    DIR *directory = opendir(path);
    if (!directory)
        return;
    snprintf(directory_path, sizeof directory_path, "%s", path);
    entry_count = 0;
    if (strcmp(path, "/") != 0)
        add_entry("..", true);
    struct dirent *entry;
    while ((entry = readdir(directory)))
        add_entry(entry->d_name, entry->d_type == DT_DIR);
    closedir(directory);
    qsort(entries, entry_count, sizeof entries[0], compare_entries);
    list_set_count(list, entry_count);
    window_redraw(list->widget.window);
}

// Puts a name after a directory. ".." removes the last part instead.
static void join(char *result, size_t size, const char *directory, const char *name)
{
    char before[256];
    snprintf(before, sizeof before, "%s", strcmp(directory, "/") == 0 ? "" : directory);
    if (strcmp(name, "..") == 0) {
        char *last = strrchr(before, '/');
        if (last)
            *last = '\0';
        snprintf(result, size, "%s", before[0] ? before : "/");
    } else {
        snprintf(result, size, "%s/%s", before, name);
    }
}

static void draw_entry(struct list *list, int row, struct bitmap *to, struct rect r, uint32_t color)
{
    (void)list;
    char text[260];
    snprintf(text, sizeof text, entries[row].is_directory ? "[%s]" : "%s", entries[row].name);
    draw_text(to, r.x + 5, r.y + 2, &font_bold, color, text);
}

static const char *entry_text(struct list *list, int row)
{
    (void)list;
    return entries[row].name;
}

static void select_entry(struct list *list)
{
    struct question *question = list->widget.window->data;
    if (list->selected >= 0 && !entries[list->selected].is_directory)
        editor_set_text(question->editor, entries[list->selected].name,
                        strlen(entries[list->selected].name));
}

static void open_entry(struct list *list)
{
    const struct entry *entry = &entries[list->selected];
    if (entry->is_directory) {
        char path[512];
        join(path, sizeof path, directory_path, entry->name);
        read_directory(list, path);
    } else {
        struct button *button = (struct button *)list->widget.window->default_button;
        button->action(button);
    }
}

static void draw_file_question(struct window *window)
{
    draw_question(window);
    draw_text(&window->canvas, SPACE, 72, &font_plain, BLACK, directory_path);
}

static void accept_file(struct button *button)
{
    struct question *question = button->widget.window->data;
    const char *name = editor_get_text(question->editor);
    char path[512];
    struct stat info;
    if (name[0] == '\0')
        return;
    if (name[0] == '/')
        snprintf(path, sizeof path, "%s", name);
    else
        join(path, sizeof path, directory_path, name);

    if (stat(path, &info) == 0 && S_ISDIR(info.st_mode)) { // go there instead
        editor_set_text(question->editor, "", 0);
        read_directory(question->list, path);
        return;
    }
    snprintf(question->buffer, question->size, "%s", path);
    press(button);
}

bool dialog_file(const char *title, char *path, size_t size)
{
    const int width = 380, height = 290;
    struct question question = { .text = "File Name:", .buffer = path, .size = size };
    struct window *window = window_open(title, ANYWHERE, ANYWHERE, width, height, WINDOW_DIALOG);
    if (!window)
        return false;
    window->data = &question;
    window->draw = draw_file_question;
    window->close = cancel;

    // Start where the last file was.
    char start[256];
    snprintf(start, sizeof start, "%s", path);
    char *name = strrchr(start, '/');
    int right = width - SPACE - BUTTON_WIDTH;
    question.editor = editor_add(window, rect_make(SPACE, 38, right - 2 * SPACE, 24), true);
    struct list *list = list_add(window, rect_make(SPACE, 92, right - 2 * SPACE, height - 92 - SPACE));
    question.list = list;
    list->draw_row = draw_entry;
    list->get_text = entry_text;
    list->opened = open_entry;
    if (name) {
        *name++ = '\0';
        read_directory(list, start[0] ? start : "/");
        editor_set_text(question.editor, name, strlen(name));
        editor_select(question.editor, 0, strlen(name));
    } else if (getcwd(start, sizeof start)) {
        read_directory(list, start);
    }
    list->selection_changed = select_entry; // only from now on
    add_text_buttons(window, right, SPACE);
    ((struct button *)window->default_button)->action = accept_file;
    gui_run_until_closed(window);
    return answer == 1;
}
