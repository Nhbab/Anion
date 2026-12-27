#include "efos.h"

static int ctor_ran = 0;

__attribute__((constructor))
static void on_init(void) {
    ctor_ran = 1;
}

int main(int argc, char **argv) {
    printf("Hello from Ring 3 .ef executable! (pid=%d, init_array=%d)\n",
           getpid(), ctor_ran);
    printf("Arguments (%d):", argc);
    for (int i = 0; i < argc; i++) {
        printf(" [%s]", argv[i]);
    }
    printf("\n");

    char *buf = (char *)malloc(64);
    if (buf) {
        strcpy(buf, "Dynamic user heap via sbrk works!");
        printf("Heap test @ %p: %s\n", buf, buf);
        free(buf);
    }
    return 0;
}
