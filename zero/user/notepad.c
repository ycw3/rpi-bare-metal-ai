// notepad: edits text files. "notepad FILE" opens one.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gui/widget.h"

#define NAME "Notepad"
#define MAX_SIZE (1024 * 1024)

enum {
    NEW, OPEN, SAVE, SAVE_AS, EXIT, UNDO, CUT, COPY, PASTE, DELETE, SELECT_ALL, FIND, FIND_NEXT,
    ABOUT,
};

static struct menu_item file_items[] = {
    { "&New", NULL, NEW, false, false },
    { "&Open...", "Ctrl+O", OPEN, false, false },
    { "&Save", "Ctrl+S", SAVE, false, false },
    { "Save &As...", NULL, SAVE_AS, false, false },
    { NULL, NULL, 0, false, false },
    { "E&xit", NULL, EXIT, false, false },
};
static struct menu_item edit_items[] = {
    { "&Undo", "Ctrl+Z", UNDO, false, false },
    { NULL, NULL, 0, false, false },
    { "Cu&t", "Ctrl+X", CUT, false, false },
    { "&Copy", "Ctrl+C", COPY, false, false },
    { "&Paste", "Ctrl+V", PASTE, false, false },
    { "&Delete", "Del", DELETE, false, false },
    { NULL, NULL, 0, false, false },
    { "Select &All", "Ctrl+A", SELECT_ALL, false, false },
};
static struct menu_item search_items[] = {
    { "&Find...", "Ctrl+F", FIND, false, false },
    { "Find &Next", "F3", FIND_NEXT, false, false },
};
static struct menu_item help_items[] = {
    { "&About Notepad...", NULL, ABOUT, false, false },
};
static const struct menu menus[] = {
    { "&File", file_items, 6 },
    { "&Edit", edit_items, 8 },
    { "&Search", search_items, 2 },
    { "&Help", help_items, 1 },
};

static struct editor *editor;
static char path[256]; // of the file, or empty
static char wanted[64]; // the text to look for

static void show_name(struct window *window)
{
    const char *name = strrchr(path, '/');
    char title[128];
    snprintf(title, sizeof title, NAME " - %.80s", name ? name + 1 : path[0] ? path : "(Untitled)");
    window_set_title(window, title);
}

static void report(const char *what)
{
    char text[400];
    snprintf(text, sizeof text, "%s\n%s.", what, strerror(errno));
    dialog_error(NAME, text);
}

static bool read_file(const char *name)
{
    struct stat info;
    int fd = open(name, O_RDONLY);
    if (fd < 0 || fstat(fd, &info) < 0) {
        report(name);
        return false;
    }
    if (S_ISDIR(info.st_mode))
        errno = EISDIR;
    else if (info.st_size > MAX_SIZE)
        errno = EFBIG;
    char *text = S_ISREG(info.st_mode) && info.st_size <= MAX_SIZE ? malloc(info.st_size + 1) : NULL;
    int length = text ? read(fd, text, info.st_size) : -1;
    close(fd);
    if (length < 0) {
        report(name);
        free(text);
        return false;
    }
    editor_set_text(editor, text, length);
    free(text);
    return true;
}

static bool write_file(const char *name)
{
    const char *text = editor_get_text(editor);
    int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    bool works = fd >= 0 && write(fd, text, editor->length) == editor->length;
    if (fd >= 0 && close(fd) < 0)
        works = false;
    if (!works)
        report(name);
    else
        editor->is_modified = false;
    return works;
}

static bool save_as(struct window *window)
{
    char name[sizeof path];
    snprintf(name, sizeof name, "%s", path[0] ? path : "/tmp/");
    if (!dialog_file("Save As", name, sizeof name) || !write_file(name))
        return false;
    strcpy(path, name);
    show_name(window);
    return true;
}

static bool save(struct window *window)
{
    return path[0] ? write_file(path) : save_as(window);
}

// Returns false if the user wants to keep working on this text after all.
static bool may_discard(struct window *window)
{
    static const char *const buttons[] = { "&Yes", "&No", "Cancel" };
    if (!editor->is_modified)
        return true;
    char text[400];
    snprintf(text, sizeof text, "The text in the %s file has changed.\n\nDo you want to save the changes?",
             path[0] ? path : "(Untitled)");
    int answer = dialog_message(NAME, "question", text, buttons, 3);
    return answer == 0 ? save(window) : answer == 1;
}

static void find_next(void)
{
    const char *text = editor_get_text(editor);
    int start = editor->cursor > editor->anchor ? editor->cursor : editor->anchor;
    int length = strlen(wanted);
    for (int i = start; length && i + length <= editor->length; i++) {
        if (strncasecmp(text + i, wanted, length) == 0) {
            editor_select(editor, i, i + length);
            return;
        }
    }
    char message[128];
    snprintf(message, sizeof message, "Cannot find \"%s\"", wanted);
    static const char *const buttons[] = { "OK" };
    dialog_message(NAME, "question", message, buttons, 1);
}

static void close_window(struct window *window)
{
    if (may_discard(window))
        window_close(window);
}

static void command(struct window *window, int command)
{
    static const char *const buttons[] = { "OK" };
    char name[sizeof path];
    switch (command) {
    case NEW:
        if (may_discard(window)) {
            editor_set_text(editor, "", 0);
            path[0] = '\0';
            show_name(window);
        }
        break;
    case OPEN:
        if (!may_discard(window))
            break;
        snprintf(name, sizeof name, "%s", path[0] ? path : "/");
        if (dialog_file("Open", name, sizeof name) && read_file(name)) {
            strcpy(path, name);
            show_name(window);
        }
        break;
    case SAVE:       save(window); break;
    case SAVE_AS:    save_as(window); break;
    case EXIT:       close_window(window); break;
    case UNDO:       editor_undo(editor); break;
    case CUT:        editor_copy(editor); editor_insert(editor, "", 0); break;
    case COPY:       editor_copy(editor); break;
    case PASTE:      editor_paste(editor); break;
    case DELETE:     editor_insert(editor, "", 0); break;
    case SELECT_ALL: editor_select(editor, 0, editor->length); break;
    case FIND:
        if (dialog_text("Find", "Find what:", wanted, sizeof wanted))
            find_next();
        break;
    case FIND_NEXT:
        find_next();
        break;
    case ABOUT:
        dialog_message("About Notepad", "notepad", "Notepad\n\nA small editor for text files.",
                       buttons, 1);
        break;
    }
}

static void prepare_menus(struct window *window)
{
    (void)window;
    bool has_selection = editor_has_selection(editor);
    edit_items[0].is_disabled = !editor->undo_text;
    edit_items[2].is_disabled = edit_items[3].is_disabled = !has_selection;
    edit_items[5].is_disabled = !has_selection;
    search_items[1].is_disabled = !wanted[0];
}

static void resized(struct window *window)
{
    // The editor's own outline is hidden behind that of the window.
    editor->widget.place = rect_shrink(window_inside(window), -1);
}

int main(int argc, char **argv)
{
    struct window *window = window_open(NAME " - (Untitled)", ANYWHERE, ANYWHERE, 500, 340,
                                        WINDOW_NORMAL);
    if (!window)
        return 1;
    window_set_icon(window, "notepad");
    window_set_menus(window, menus, 4);
    window->command = command;
    window->prepare_menus = prepare_menus;
    window->resized = resized;
    window->close = close_window;
    editor = editor_add(window, rect_make(0, 0, 0, 0), false);
    resized(window);
    if (argc > 1) {
        // A file that doesn't exist yet gets created when it is saved.
        snprintf(path, sizeof path, "%s", argv[1]);
        if (access(path, F_OK) == 0 && !read_file(path))
            path[0] = '\0';
        show_name(window);
    }
    return gui_run();
}
