// A filesystem that lives in memory. It starts out with the programs and files that
// were built into the kernel, and is gone when the power is.

#include <stdbool.h>

#include "arch/mmu.h"
#include "file.h"
#include "kerrno.h"
#include "kstring.h"
#include "pages.h"

#define NAME_SIZE 64

// A file or directory. Each one takes up a whole page, and what is left of the page
// is a list of the pages with the file's contents.
struct node {
    char name[NAME_SIZE];
    uint32_t type;
    struct node *parent;
    struct node *next;     // in the same directory
    struct node *children; // if this is a directory
    uint32_t size;
    int users;    // how many times it is open
    bool removed; // no longer in a directory, but kept because it's still open
    uint8_t *contents[];
};

#define MAX_PAGES ((PAGE_SIZE - sizeof(struct node)) / sizeof(uint8_t *))
#define MAX_SIZE  (MAX_PAGES * PAGE_SIZE) // almost 4 MB

static struct node root = { .type = FILE_DIRECTORY };

static struct node *find_child(struct node *directory, const char *name, size_t length)
{
    for (struct node *node = directory->children; node; node = node->next) {
        if (kstrlen(node->name) == length && memcmp(node->name, name, length) == 0)
            return node;
    }
    return NULL;
}

// Finds the directory that a path is in, and the last part of the path. The path
// doesn't have to exist, but the directory does.
static int find_parent(const char *path, struct node **parent, const char **name)
{
    struct node *directory = &root;
    const char *part = path + 1;
    for (;;) {
        size_t length = 0;
        while (part[length] && part[length] != '/')
            length++;
        if (part[length] == '\0') {
            *parent = directory;
            *name = part;
            return length < NAME_SIZE ? 0 : -ENAMETOOLONG;
        }

        directory = find_child(directory, part, length);
        if (!directory)
            return -ENOENT;
        if (directory->type != FILE_DIRECTORY)
            return -ENOTDIR;
        part += length + 1;
    }
}

static int find(const char *path, struct node **result)
{
    if (kstrcmp(path, "/") == 0) {
        *result = &root;
        return 0;
    }

    struct node *parent;
    const char *name;
    int error = find_parent(path, &parent, &name);
    if (error)
        return error;
    *result = find_child(parent, name, kstrlen(name));
    return *result ? 0 : -ENOENT;
}

static void add_to_directory(struct node *node, struct node *directory)
{
    struct node **end = &directory->children;
    while (*end)
        end = &(*end)->next;
    *end = node;
    node->next = NULL;
    node->parent = directory;
}

static void take_from_directory(struct node *node)
{
    struct node **link = &node->parent->children;
    while (*link != node)
        link = &(*link)->next;
    *link = node->next;
}

static int create(const char *path, uint32_t type, struct node **result)
{
    struct node *parent;
    const char *name;
    int error = find_parent(path, &parent, &name);
    if (error)
        return error;

    struct node *node = page_alloc();
    if (!node)
        return -ENOSPC;
    kstrlcpy(node->name, name, NAME_SIZE);
    node->type = type;
    add_to_directory(node, parent);
    *result = node;
    return 0;
}

// Makes a file shorter.
static void cut_off(struct node *node, uint32_t size)
{
    for (size_t i = PAGE_ROUND_UP(size) / PAGE_SIZE; i * PAGE_SIZE < node->size; i++) {
        if (node->contents[i])
            page_free(node->contents[i]);
        node->contents[i] = NULL;
    }
    // The rest of the last page has to be zeros if the file gets longer again.
    size_t offset = size % PAGE_SIZE;
    if (offset && node->contents[size / PAGE_SIZE])
        memset(node->contents[size / PAGE_SIZE] + offset, 0, PAGE_SIZE - offset);
    node->size = size;
}

static void free_if_unused(struct node *node)
{
    if (node->removed && node->users == 0) {
        cut_off(node, 0);
        page_free(node);
    }
}

// Open files

static int file_read_ram(struct file *file, void *buffer, size_t size)
{
    struct node *node = file->data;
    if (file->position >= node->size)
        return 0;
    if (size > node->size - file->position)
        size = node->size - file->position;

    for (size_t done = 0; done < size;) {
        size_t offset = file->position % PAGE_SIZE;
        size_t count = PAGE_SIZE - offset;
        if (count > size - done)
            count = size - done;

        // A page can be missing if the program moved past the end before writing.
        // That part of the file reads as zeros.
        const uint8_t *page = node->contents[file->position / PAGE_SIZE];
        if (page)
            memcpy((uint8_t *)buffer + done, page + offset, count);
        else
            memset((uint8_t *)buffer + done, 0, count);
        done += count;
        file->position += count;
    }
    return size;
}

static int file_write_ram(struct file *file, const void *buffer, size_t size)
{
    struct node *node = file->data;
    if (file->flags & O_APPEND)
        file->position = node->size;

    for (size_t done = 0; done < size;) {
        if (file->position >= MAX_SIZE)
            return done ? (int)done : -EFBIG;
        uint8_t **page = &node->contents[file->position / PAGE_SIZE];
        if (!*page)
            *page = page_alloc();
        if (!*page)
            return done ? (int)done : -ENOSPC;

        size_t offset = file->position % PAGE_SIZE;
        size_t count = PAGE_SIZE - offset;
        if (count > size - done)
            count = size - done;
        memcpy(*page + offset, (const uint8_t *)buffer + done, count);
        done += count;
        file->position += count;
        if (file->position > node->size)
            node->size = file->position;
    }
    return size;
}

static int seek(struct file *file, uint32_t position)
{
    file->position = position;
    return 0;
}

// Files already consist of pages. Sharing one only means that more programs see it.
static void *get_page(struct file *file, uint32_t number)
{
    struct node *node = file->data;
    if (number >= MAX_PAGES || number * PAGE_SIZE >= node->size)
        return NULL;
    if (!node->contents[number]) // a part that was never written
        node->contents[number] = page_alloc();
    return node->contents[number];
}

static int resize(struct file *file, uint32_t size)
{
    struct node *node = file->data;
    if (size > MAX_SIZE)
        return -EFBIG;
    if (size < node->size)
        cut_off(node, size);
    node->size = size;
    return 0;
}

static void node_info(const struct node *node, struct file_info *info)
{
    *info = (struct file_info){ .type = node->type, .size = node->size };
}

static int open_info(struct file *file, struct file_info *info)
{
    node_info(file->data, info);
    return 0;
}

static int read_directory(struct file *file, struct directory_entry *entry)
{
    struct node *node = ((struct node *)file->data)->children;
    for (uint32_t i = 0; node && i < file->position; i++)
        node = node->next;
    if (!node)
        return 0;
    entry->type = node->type;
    kstrlcpy(entry->name, node->name, sizeof entry->name);
    file->position++;
    return 1;
}

static void close(struct file *file)
{
    struct node *node = file->data;
    node->users--;
    free_if_unused(node);
}

static const struct file_operations file_operations = {
    .read = file_read_ram,
    .write = file_write_ram,
    .info = open_info,
    .seek = seek,
    .page = get_page,
    .resize = resize,
    .close = close,
};

static const struct file_operations directory_operations = {
    .info = open_info,
    .seek = seek,
    .read_directory = read_directory,
    .close = close,
};

// Paths

static int open(const char *path, int flags, struct file *file)
{
    struct node *node;
    int error = find(path, &node);
    if (error == -ENOENT && (flags & O_CREAT))
        error = create(path, FILE_REGULAR, &node);
    else if (!error && (flags & O_CREAT) && (flags & O_EXCL))
        error = -EEXIST;
    if (error)
        return error;

    bool writing = (flags & O_ACCMODE) != O_RDONLY;
    if (node->type == FILE_DIRECTORY) {
        if (writing)
            return -EISDIR;
        file->operations = &directory_operations;
    } else {
        if (writing && (flags & O_TRUNC))
            cut_off(node, 0);
        file->operations = &file_operations;
    }
    file->data = node;
    node->users++;
    return 0;
}

static int info(const char *path, struct file_info *info)
{
    struct node *node;
    int error = find(path, &node);
    if (!error)
        node_info(node, info);
    return error;
}

static int remove(const char *path)
{
    struct node *node;
    int error = find(path, &node);
    if (error)
        return error;
    if (node == &root)
        return -EBUSY;
    if (node->children)
        return -ENOTEMPTY;

    take_from_directory(node);
    node->removed = true;
    free_if_unused(node);
    return 0;
}

static int make_directory(const char *path)
{
    struct node *node;
    int error = find(path, &node);
    if (!error)
        return -EEXIST;
    if (error != -ENOENT)
        return error;
    return create(path, FILE_DIRECTORY, &node);
}

static int rename(const char *from, const char *to)
{
    struct node *node, *parent, *existing;
    const char *name;
    int error = find(from, &node);
    if (!error)
        error = find_parent(to, &parent, &name);
    if (error)
        return error;
    if (node == &root || *name == '\0')
        return -EBUSY;

    // A directory can't be moved into itself.
    for (struct node *above = parent; above; above = above->parent) {
        if (above == node)
            return -EINVAL;
    }

    existing = find_child(parent, name, kstrlen(name));
    if (existing == node)
        return 0;
    if (existing) { // gets replaced
        if (existing->type == FILE_DIRECTORY && node->type != FILE_DIRECTORY)
            return -EISDIR;
        if (existing->type != FILE_DIRECTORY && node->type == FILE_DIRECTORY)
            return -ENOTDIR;
        error = remove(to);
        if (error)
            return error;
    }

    take_from_directory(node);
    kstrlcpy(node->name, name, NAME_SIZE);
    add_to_directory(node, parent);
    return 0;
}

const struct filesystem ram_filesystem = {
    .open = open,
    .info = info,
    .remove = remove,
    .make_directory = make_directory,
    .rename = rename,
};
