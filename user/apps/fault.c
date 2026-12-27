#include "efos.h"

int main(int argc, char **argv) {
    printf("[fault pid=%d] Testing Ring 3 fault isolation...\n", getpid());
    if (argc >= 2 && strcmp(argv[1], "div0") == 0) {
        volatile int zero = 0;
        volatile int x = 42 / zero;
        (void)x;
    } else {
        volatile uint32_t *bad = (volatile uint32_t *)0xDEADBEE0u;
        *bad = 0x12345678u;
    }
    printf("UNREACHABLE\n");
    return 0;
}
