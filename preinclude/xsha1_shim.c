#include <stddef.h>
#include <stdlib.h>

void *x_sha1_init(void) { return calloc(1, 1); }
int x_sha1_update(void *ctx, void *data, int size) { (void)ctx; (void)data; (void)size; return 1; }
int x_sha1_final(void *ctx, unsigned char result[20]) {
    free(ctx);
    for (int i = 0; i < 20; i++) result[i] = 0;
    return 1;
}
