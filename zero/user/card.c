// Shows what is on the SD card, and counts how many times this program has run. The
// count is kept on the card, so it survives turning off the power.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    DIR *directory = opendir("/sd");
    if (!directory) {
        printf("Can't open the SD card: error %d\n", errno);
        return 1;
    }
    printf("/sd contains:");
    struct dirent *entry;
    while ((entry = readdir(directory)))
        printf(" %s%s", entry->d_name, entry->d_type == DT_DIR ? "/" : "");
    printf("\n");
    closedir(directory);

    int fd = open("/sd/count.txt", O_RDWR | O_CREAT, 0644);
    if (fd < 0) {
        printf("Can't open /sd/count.txt: error %d\n", errno);
        return 1;
    }
    char text[16];
    int count = 0;
    int length = read(fd, text, sizeof text);
    for (int i = 0; i < length && text[i] >= '0' && text[i] <= '9'; i++)
        count = count * 10 + (text[i] - '0');
    count++;

    length = 0;
    for (int value = count; value; value /= 10)
        length++;
    text[length] = '\n';
    for (int i = length - 1, value = count; i >= 0; i--, value /= 10)
        text[i] = '0' + value % 10;
    lseek(fd, 0, SEEK_SET);
    write(fd, text, length + 1);
    close(fd);

    printf("This program has run %d time%s\n", count, count == 1 ? "" : "s");
    return 0;
}
