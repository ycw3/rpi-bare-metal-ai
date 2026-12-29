// resize: tells the system how large the terminal is, so that programs such as vi use all of it,
// and no more.
//
//   resize          asks the terminal
//   resize 24 80    uses 24 rows and 80 columns
//   resize 0 0      uses the size of the Pi's screen again
//
// This is for when you use the serial port. The Pi can't know how large the window on your
// computer is.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

// Moves the cursor as far as it goes, and asks where it is. The answer looks like what the user
// types. It is "\033[24;80R".
static int ask_terminal(struct winsize *size)
{
    struct termios before, keys;
    if (tcgetattr(0, &before) < 0)
        return 0;
    keys = before;
    keys.c_lflag &= ~(ICANON | ECHO);
    keys.c_cc[VMIN] = 0;
    keys.c_cc[VTIME] = 10; // wait for up to a second
    tcsetattr(0, TCSAFLUSH, &keys);

    static const char question[] = "\0337\033[999;999H\033[6n\0338";
    write(1, question, strlen(question));
    char answer[32] = "";
    unsigned length = 0;
    while (length < sizeof answer - 1 && !strchr(answer, 'R')
           && read(0, answer + length, 1) == 1)
        answer[++length] = '\0';
    tcsetattr(0, TCSAFLUSH, &before);
    return sscanf(answer, "\033[%hu;%huR", &size->ws_row, &size->ws_col) == 2;
}

int main(int argc, char **argv)
{
    struct winsize size = { 0 };
    if (argc == 3) {
        size.ws_row = atoi(argv[1]);
        size.ws_col = atoi(argv[2]);
    } else if (argc != 1) {
        printf("usage: resize [rows columns]\n");
        return 1;
    } else if (!ask_terminal(&size)) {
        printf("The terminal didn't answer. Its size stays the same.\n");
        return 1;
    }
    if (ioctl(0, TIOCSWINSZ, &size) < 0 || ioctl(0, TIOCGWINSZ, &size) < 0) {
        perror("resize");
        return 1;
    }
    printf("%d rows, %d columns\n", size.ws_row, size.ws_col);
    return 0;
}
