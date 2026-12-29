// A program to compile on the Pi: "tcc -o primes primes.c", then "./primes 100".
// Or in one step: "tcc -run primes.c 100".

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int is_prime(int number)
{
    for (int i = 2; i <= sqrt(number); i++) {
        if (number % i == 0)
            return 0;
    }
    return number > 1;
}

int main(int argc, char **argv)
{
    int limit = argc > 1 ? atoi(argv[1]) : 50;
    int count = 0;
    for (int i = 1; i <= limit; i++) {
        if (is_prime(i)) {
            printf("%d ", i);
            count++;
        }
    }
    printf("\n%.1f%% of the numbers up to %d are prime.\n", 100.0 * count / limit, limit);
    return 0;
}
