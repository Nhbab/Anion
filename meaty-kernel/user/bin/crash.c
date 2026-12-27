/* Isolation test: writes into kernel memory. Must be killed by a page fault,
 * and the shell must keep running afterwards. */
#include "ef_sys.h"

void _efl_start(void) {
    static const char msg[] = "crash test: touching kernel memory\n";
    ef_write(1, msg, sizeof msg - 1);
    volatile unsigned int *kernel_word = (volatile unsigned int *)0x100000;
    *kernel_word = 0xdead;
    ef_exit(0);     /* not reached */
}
