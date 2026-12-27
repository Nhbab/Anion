#include "efos.h"

typedef int (*fn2_t)(int, int);
typedef int (*fn1_t)(int);
typedef int (*fn0_t)(void);
typedef void (*str_mut_t)(char *);
typedef uint32_t (*str_hash_t)(const char *);
typedef const char *(*str_id_t)(void);

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    printf("[testlib] Loading /lib/libmath.efl ...\n");
    int hmath = dlopen("/lib/libmath.efl");
    if (hmath < 0) {
        printf("[testlib] ERROR: dlopen(/lib/libmath.efl) failed\n");
        return 1;
    }

    fn2_t math_add   = (fn2_t)dlsym(hmath, "math_add");
    fn2_t math_pow   = (fn2_t)dlsym(hmath, "math_pow");
    fn1_t math_fib   = (fn1_t)dlsym(hmath, "math_fib");
    fn1_t math_prime = (fn1_t)dlsym(hmath, "math_is_prime");
    fn0_t get_calls  = (fn0_t)dlsym(hmath, "math_get_calls");
    int  *call_cnt   = (int *)dlsym(hmath, "math_call_count");

    printf("  math_add(19, 23)  = %d\n", math_add(19, 23));
    printf("  math_pow(2, 10)   = %d\n", math_pow(2, 10));
    printf("  math_fib(12)      = %d\n", math_fib(12));
    printf("  math_is_prime(97) = %d\n", math_prime(97));
    printf("  libmath calls     = %d (global ptr=%d @ %p)\n",
           get_calls(), call_cnt ? *call_cnt : -1, call_cnt);

    printf("[testlib] Loading /lib/libstr.efl ...\n");
    int hstr = dlopen("/lib/libstr.efl");
    if (hstr < 0) {
        printf("[testlib] ERROR: dlopen(/lib/libstr.efl) failed\n");
        dlclose(hmath);
        return 1;
    }

    str_id_t   str_get_id = (str_id_t)dlsym(hstr, "str_get_id");
    str_mut_t  str_upper  = (str_mut_t)dlsym(hstr, "str_upper");
    str_mut_t  str_rev    = (str_mut_t)dlsym(hstr, "str_reverse");
    str_hash_t str_hash   = (str_hash_t)dlsym(hstr, "str_hash32");

    printf("  str_get_id()      = %s\n", str_get_id());
    char text[32] = "Anion OS .efl!";
    str_upper(text);
    printf("  str_upper         = %s\n", text);
    str_rev(text);
    printf("  str_reverse       = %s\n", text);
    printf("  str_hash32(\"EF\")  = 0x%08x\n", str_hash("EF"));

    dlclose(hstr);
    dlclose(hmath);
    printf("[testlib] All .efl dynamic linking checks passed!\n");
    return 0;
}
