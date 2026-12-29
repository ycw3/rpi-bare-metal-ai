// System calls that give programs more memory, or take it back.
//
// malloc() in the C library is built on these. It uses the heap for small things, and asks
// for large ones with mmap(), because those can be given back in any order.

#include <stdbool.h>

#include "arch/cache.h"
#include "arch/cpu.h"
#include "arch/mmu.h"
#include "file.h"
#include "kerrno.h"
#include "pages.h"
#include "process.h"
#include "system_calls.h"

// Gives the program empty pages. If there aren't enough, it gets none.
static bool add_pages(uintptr_t start, uintptr_t end, unsigned flags)
{
    for (uintptr_t at = start; at < end; at += PAGE_SIZE) {
        void *page = page_alloc();
        if (!page || !mmu_map(current->page_table, at, page, flags)) {
            if (page)
                page_free(page);
            mmu_unmap(current->page_table, start, at);
            return false;
        }
    }
    return true;
}

static bool is_free(uintptr_t start, uintptr_t end)
{
    for (uintptr_t at = start; at < end; at += PAGE_SIZE) {
        if (mmu_page(current->page_table, at))
            return false;
    }
    return true;
}

// Moves the end of the heap. Unlike the other calls, this one doesn't report errors. If
// the heap can't end where the program asked, it stays as it was, and the program can tell
// from the result.
int sys_brk(uintptr_t end)
{
    if (end < current->heap_start || end > MAPPINGS_END)
        return current->heap_end;

    uintptr_t mapped = PAGE_ROUND_UP(current->heap_end);
    uintptr_t wanted = PAGE_ROUND_UP(end);
    if (wanted < mapped)
        mmu_unmap(current->page_table, wanted, mapped);
    else if (!is_free(mapped, wanted) || !add_pages(mapped, wanted, MAP_READ | MAP_WRITE))
        return current->heap_end;
    current->heap_end = end;
    return end;
}

// Finds the highest free space of this size. Returns 0 if there is none.
static uintptr_t find_space(size_t size)
{
    uintptr_t end = MAPPINGS_END; // of the free space that we are in
    for (uintptr_t at = end; at > current->heap_end + PAGE_SIZE;) {
        at -= PAGE_SIZE;
        if (mmu_page(current->page_table, at))
            end = at;
        else if (end - at == size)
            return at;
    }
    return 0;
}

// Copies part of a file into pages that the program just got. The rest stays zero if the
// file ends before that.
static int read_pages(struct file *file, uint32_t first_page, uintptr_t start, size_t size)
{
    uint32_t position_before = file->position;
    int result = file_seek(file, (int64_t)first_page * PAGE_SIZE, SEEK_SET);
    for (size_t done = 0; done < size && result >= 0; done += PAGE_SIZE) {
        // Go through the kernel's own view of the page, since the program may not be
        // allowed to write to it.
        uint8_t *page = mmu_page(current->page_table, start + done);
        result = file_read(file, page, PAGE_SIZE);
        cache_flush(page, PAGE_SIZE); // it may contain instructions
        if (result == 0)
            break;
    }
    cpu_forget_instructions();
    file->operations->seek(file, position_before);
    return result < 0 ? result : 0;
}

static bool is_valid_range(uintptr_t start, size_t size)
{
    return start % PAGE_SIZE == 0 && start >= USER_START && start < USER_END
        && size <= USER_END - start;
}

// Lets the program use the pages of a file directly, so that everyone who does the same sees
// what the others write there.
static int share_pages(struct file *file, uint32_t first_page, uintptr_t start, size_t size,
                       unsigned protection)
{
    unsigned flags = protection | MAP_IS_SHARED
                   | (file->operations->is_uncached ? MAP_UNCACHED : 0);
    for (size_t done = 0; done < size; done += PAGE_SIZE) {
        void *page = file->operations->page(file, first_page + done / PAGE_SIZE);
        if (page)
            page_share(page);
        if (!page || !mmu_map(current->page_table, start + done, page, flags)) {
            if (page)
                page_free(page);
            mmu_unmap(current->page_table, start, start + done);
            return page ? -ENOMEM : -EINVAL; // the file isn't that long
        }
    }
    return 0;
}

int sys_mmap2(uintptr_t address, size_t size, unsigned protection, int flags, int fd,
              uint32_t first_page)
{
    int sharing = flags & (MAP_SHARED | MAP_PRIVATE);
    if (size == 0 || (sharing != MAP_SHARED && sharing != MAP_PRIVATE))
        return -EINVAL;
    if (size > USER_END - USER_START)
        return -ENOMEM;
    size = PAGE_ROUND_UP(size);

    struct file *file = NULL;
    if (!(flags & MAP_ANONYMOUS)) {
        file = get_file(fd);
        if (!file)
            return -EBADF;
        if ((file->flags & O_ACCMODE) == O_WRONLY)
            return -EACCES;
        // Files on the SD card can't be shared, but if the program only wants to read, a
        // copy will do.
        bool can_share = sharing == MAP_SHARED && file->operations->page;
        if (sharing == MAP_SHARED && (protection & PROT_WRITE)) {
            if ((file->flags & O_ACCMODE) != O_RDWR)
                return -EACCES;
            if (!can_share)
                return -ENODEV;
        }
        if (!can_share && (!file->operations->read || !file->operations->seek))
            return -ENODEV;
    }

    if (flags & MAP_FIXED) { // exactly there, replacing what is there now
        if (!is_valid_range(address, size))
            return -EINVAL;
        mmu_unmap(current->page_table, address, address + size);
    } else {
        address = find_space(size);
        if (!address)
            return -ENOMEM;
    }

    protection &= PROT_ALL;
    if (file && sharing == MAP_SHARED && file->operations->page) {
        int error = share_pages(file, first_page, address, size, protection);
        return error ? error : (int)address;
    }

    if (!add_pages(address, address + size,
                   protection | (sharing == MAP_SHARED ? MAP_IS_SHARED : 0)))
        return -ENOMEM;
    int error = file ? read_pages(file, first_page, address, size) : 0;
    if (error) {
        mmu_unmap(current->page_table, address, address + size);
        return error;
    }
    return address;
}

int sys_munmap(uintptr_t address, size_t size)
{
    if (size == 0 || !is_valid_range(address, size))
        return -EINVAL;
    mmu_unmap(current->page_table, address, address + size);
    return 0;
}

int sys_mprotect(uintptr_t address, size_t size, unsigned protection)
{
    if (!is_valid_range(address, size))
        return -EINVAL;
    for (uintptr_t at = address; at < address + size; at += PAGE_SIZE) {
        if (!mmu_protect(current->page_table, at, protection & PROT_ALL))
            return -ENOMEM; // nothing is there
    }
    return 0;
}

// For programs that write instructions. The CPU has separate caches for instructions and
// data, so it could miss what they have written. mprotect() also takes care of that, for pages
// that become executable. This is for changing something in a page that already is.
int sys_cacheflush(uintptr_t start, uintptr_t end, int flags)
{
    if (end < start || flags != 0)
        return -EINVAL;
    if (start < USER_START || end > USER_END)
        return -EFAULT;
    for (uintptr_t at = PAGE_ROUND_DOWN(start); at < end; at += PAGE_SIZE) {
        void *page = mmu_page(current->page_table, at);
        if (!page)
            return -EFAULT;
        cache_flush(page, PAGE_SIZE);
    }
    cpu_forget_instructions();
    return 0;
}
