#include <stdint.h>
#include <stdbool.h>

int math_call_count = 0;

int math_add(int a, int b) {
    math_call_count++;
    return a + b;
}

int math_mul(int a, int b) {
    math_call_count++;
    return a * b;
}

int math_pow(int base, int exp) {
    math_call_count++;
    int res = 1;
    for (int i = 0; i < exp; i++)
        res *= base;
    return res;
}

int math_fib(int n) {
    math_call_count++;
    if (n <= 0) return 0;
    if (n == 1) return 1;
    int a = 0, b = 1;
    for (int i = 2; i <= n; i++) {
        int c = a + b;
        a = b;
        b = c;
    }
    return b;
}

int math_is_prime(int n) {
    math_call_count++;
    if (n < 2) return 0;
    for (int d = 2; d * d <= n; d++) {
        if (n % d == 0) return 0;
    }
    return 1;
}

int math_gcd(int a, int b) {
    math_call_count++;
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

int math_get_calls(void) {
    return math_call_count;
}
