/* Test EF+ef_ program. Built with ld/program_port.ld, linked at 0x400000. */
#include "ef_sys.h"

static void put_u32(uint32_t v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);

    char out[12];
    int k = 0;
    while (n)
        out[k++] = tmp[--n];
    ef_write(1, out, (uint32_t)k);
}

void _efl_start(void) {
    static const char hello[] = "hello from a .ef program!\n";
    ef_write(1, hello, sizeof hello - 1);

    ef_write(1, "ticks: ", 7);
    put_u32(ef_ticks());
    ef_write(1, "\nsay something: ", 16);

    char line[64];
    int32_t n = ef_read(0, line, sizeof line);
    ef_write(1, "you said: ", 10);
    if (n > 0)
        ef_write(1, line, (uint32_t)n);

    ef_exit(0);
}
