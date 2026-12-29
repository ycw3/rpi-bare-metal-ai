// Compiled on the Pi by boot_test.py: all headers of the C standard that TinyCC can use, and a
// few others, in one program. The compiler and the C library have to agree about what is in
// them. <stdlib.h> comes before <stddef.h> because both define wchar_t.

#include <stdlib.h>
#include <stddef.h>

#include <alloca.h>
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <inttypes.h>
#include <iso646.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdalign.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdnoreturn.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <uchar.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

static double add_twice(int count, ...)
{
    va_list first, second;
    va_start(first, count);
    va_copy(second, first);
    double sum = 0;
    while (count--)
        sum += va_arg(first, double) + va_arg(second, double);
    va_end(first);
    va_end(second);
    return sum;
}

int main(void)
{
    wchar_t text[] = L"wide";
    const wchar_t *same = L"wide";
    assert(wcscmp(text, same) == 0 && wcslen(text) == 4 && (wchar_t)-1 > 0);
    assert(offsetof(struct stat, st_mode) > 0 && FLT_RADIX == 2 && INT64_MAX > UINT32_MAX);

    char *memory = alloca(16);
    strcpy(memory, "alloca");
    printf("%s %ls %.2f\n", memory, text, add_twice(3, 1.5, 2.5, 3.5));
    return 0;
}
