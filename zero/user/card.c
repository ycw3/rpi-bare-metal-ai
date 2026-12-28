// Shows what is on the SD card, and counts how many times this program has run. The
// count is kept on the card, so it survives turning off the power.

#include <dirent.h>
#include <stdio.h>

int main(void)
{
    DIR *directory = opendir("/sd");
    if (!directory) {
        perror("/sd");
        return 1;
    }
    printf("/sd contains:");
    struct dirent *entry;
    while ((entry = readdir(directory)))
        printf(" %s%s", entry->d_name, entry->d_type == DT_DIR ? "/" : "");
    printf("\n");
    closedir(directory);

    int count = 0;
    FILE *file = fopen("/sd/count.txt", "r");
    if (file) {
        if (fscanf(file, "%d", &count) != 1)
            count = 0;
        fclose(file);
    }
    count++;

    file = fopen("/sd/count.txt", "w");
    if (!file || fprintf(file, "%d\n", count) < 0 || fclose(file) != 0) {
        perror("/sd/count.txt");
        return 1;
    }
    printf("This program has run %d time%s\n", count, count == 1 ? "" : "s");
    return 0;
}
