#include "user_memory.h"

#include "arch/mmu.h"
#include "kerrno.h"
#include "kstring.h"
#include "process.h"

bool user_can_access(uintptr_t start, size_t size, bool for_writing)
{
    if (size == 0)
        return true;
    if (start < USER_START || start >= USER_END || size > USER_END - start)
        return false;
    for (uintptr_t page = PAGE_ROUND_DOWN(start); page < start + size; page += PAGE_SIZE) {
        // The program may not have used this part of its stack yet.
        if (!mmu_find(current->page_table, page, for_writing) && !process_grow_stack(page))
            return false;
    }
    return true;
}

int copy_to_program(uintptr_t address, const void *data, size_t size)
{
    if (!user_can_access(address, size, true))
        return -EFAULT;
    memcpy((void *)address, data, size);
    return 0;
}

int copy_from_program(void *data, uintptr_t address, size_t size)
{
    if (!user_can_access(address, size, false))
        return -EFAULT;
    memcpy(data, (const void *)address, size);
    return 0;
}

int check_string(uintptr_t address, size_t max_size)
{
    for (size_t i = 0; i < max_size; i++) {
        if (!user_can_access(address + i, 1, false))
            return -EFAULT;
        if (*(const char *)(address + i) == '\0')
            return 0;
    }
    return -ENAMETOOLONG;
}

int get_path(uintptr_t address, char *result)
{
    int error = check_string(address, PATH_SIZE);
    return error ? error : path_resolve(current->directory, (const char *)address, result);
}
