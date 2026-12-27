#include "efos.h"

int main(int argc, char **argv) {
    int count = (argc >= 2) ? atoi(argv[1]) : 5;
    int delay = (argc >= 3) ? atoi(argv[2]) : 250;
    int pid = getpid();

    for (int i = 1; i <= count; i++) {
        printf("[counter pid=%d] %d/%d (ticks=%u)\n", pid, i, count, ticks());
        sleep_ms((uint32_t)delay);
    }
    return 0;
}
