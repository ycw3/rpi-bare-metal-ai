// Draws the Mandelbrot set with characters. All of its arithmetic uses fractions, which
// the compiler does in software, since the kernel doesn't turn on the floating-point
// unit.

#include <stdio.h>

#define WIDTH  76
#define HEIGHT 24
#define LIMIT  60

int main(void)
{
    static const char shades[] = " .:-=+*#%@";

    for (int row = 0; row < HEIGHT; row++) {
        for (int column = 0; column < WIDTH; column++) {
            double x0 = -2.2 + 3.2 * column / WIDTH;
            double y0 = -1.2 + 2.4 * row / HEIGHT;
            double x = 0, y = 0;
            int steps = 0;
            while (x * x + y * y < 4 && steps < LIMIT) {
                double next = x * x - y * y + x0;
                y = 2 * x * y + y0;
                x = next;
                steps++;
            }
            putchar(shades[steps == LIMIT ? 9 : steps % 9]);
        }
        putchar('\n');
    }
    return 0;
}
