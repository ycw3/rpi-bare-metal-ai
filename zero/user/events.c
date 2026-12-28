// events: shows what the kernel reports about the USB keyboard and mouse.

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#include "input_event.h"

int main(void)
{
    int fd = open("/dev/input", O_RDONLY);
    if (fd < 0) {
        perror("/dev/input");
        return 1;
    }
    printf("Press Escape to stop.\n");

    int x = 0, y = 0;
    struct input_event event;
    while (read(fd, &event, sizeof event) == sizeof event) {
        if (event.type == INPUT_KEY) {
            printf("key %02x %s", event.key, event.is_down ? "down" : "up");
            if (event.is_down && event.character >= ' ' && event.character <= '~')
                printf(" '%c'", event.character);
            printf("\n");
            if (event.is_down && event.key == KEY_ESCAPE)
                return 0;
        } else {
            x += event.x;
            y += event.y;
            printf("mouse at %d,%d", x, y);
            printf("%s%s%s", event.buttons & BUTTON_LEFT ? " left" : "",
                   event.buttons & BUTTON_MIDDLE ? " middle" : "",
                   event.buttons & BUTTON_RIGHT ? " right" : "");
            if (event.wheel)
                printf(" wheel %d", event.wheel);
            printf("\n");
        }
    }
    return 0;
}
