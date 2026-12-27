/* hello.c - a test program for the Anion cc compiler */

/* Declare libc's printf by hand. Avoid #include <stdio.h>,
   since the real headers use structs that this compiler can't parse. */
int printf(const char *fmt, ...);

int counter = 0;

int square(int x)
{
    return x * x;
}

int sum_to(int n)
{
    int total = 0;
    int i;
    for (i = 1; i <= n; i++) {
        total += i;
    }
    return total;
}

int main(void)
{
    int i;
    printf("Hello from Anion OS!\n");

    for (i = 1; i <= 5; i++) {
        printf("square of %d = %d\n", i, square(i));
        counter++;
    }

    printf("sum 1..10 = %d\n", sum_to(10));
    printf("loop ran %d times\n", counter);
    return 0;
}