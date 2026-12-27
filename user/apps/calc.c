#include "efos.h"

typedef int (*fn2_t)(int, int);
typedef int (*fn1_t)(int);

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("Usage: calc <add|mul|pow|gcd> <a> <b>  OR  calc <fib|prime> <n>\n");
        return 1;
    }

    int h = dlopen("/lib/libmath.efl");
    if (h < 0) {
        printf("calc: failed to load /lib/libmath.efl\n");
        return 1;
    }

    const char *op = argv[1];
    int a = atoi(argv[2]);
    int b = (argc >= 4) ? atoi(argv[3]) : 0;

    if (strcmp(op, "add") == 0 && argc >= 4) {
        fn2_t fn = (fn2_t)dlsym(h, "math_add");
        printf("%d + %d = %d\n", a, b, fn(a, b));
    } else if (strcmp(op, "mul") == 0 && argc >= 4) {
        fn2_t fn = (fn2_t)dlsym(h, "math_mul");
        printf("%d * %d = %d\n", a, b, fn(a, b));
    } else if (strcmp(op, "pow") == 0 && argc >= 4) {
        fn2_t fn = (fn2_t)dlsym(h, "math_pow");
        printf("%d ^ %d = %d\n", a, b, fn(a, b));
    } else if (strcmp(op, "gcd") == 0 && argc >= 4) {
        fn2_t fn = (fn2_t)dlsym(h, "math_gcd");
        printf("gcd(%d, %d) = %d\n", a, b, fn(a, b));
    } else if (strcmp(op, "fib") == 0) {
        fn1_t fn = (fn1_t)dlsym(h, "math_fib");
        printf("fib(%d) = %d\n", a, fn(a));
    } else if (strcmp(op, "prime") == 0) {
        fn1_t fn = (fn1_t)dlsym(h, "math_is_prime");
        printf("%d is %s\n", a, fn(a) ? "prime" : "not prime");
    } else {
        printf("calc: invalid operation '%s'\n", op);
    }

    dlclose(h);
    return 0;
}
