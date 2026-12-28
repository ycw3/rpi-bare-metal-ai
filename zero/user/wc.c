// wc: counts the lines, words and bytes in its input.

#include <stdio.h>
#include <unistd.h>

int main(void)
{
    int lines = 0, words = 0, bytes = 0, in_word = 0;
    char buffer[1024];
    int length;
    while ((length = read(0, buffer, sizeof buffer)) > 0) {
        for (int i = 0; i < length; i++) {
            int space = buffer[i] == ' ' || buffer[i] == '\n' || buffer[i] == '\t';
            lines += buffer[i] == '\n';
            words += !space && !in_word;
            in_word = !space;
        }
        bytes += length;
    }
    printf("%7d %7d %7d\n", lines, words, bytes);
    return 0;
}
