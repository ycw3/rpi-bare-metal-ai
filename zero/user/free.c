// free: shows how much memory is available.

#include <stdio.h>

#include "user.h"

int main(void)
{
    int pages = free_pages();
    printf("%d pages of 4 KB, %d MB\n", pages, pages / 256);
    return 0;
}
