/* Drop-in AF_UNIX stream socket + poll(168) helpers for arch/i386/syscall.c.
 * Wire task_alloc_sock_fd / task_fd_to_sock to t->fds[] and call
 * usock_read / usock_write / usock_close from sys_read / sys_write / sys_close.
 * Keep /dev/fb0 dormant (g_fb.enabled = false) until ANION_FBIOENABLE.
 */
#include <stdint.h>
#include <stddef.h>

#define UNIX_SOCK_MAX   32
#define UNIX_RING_SZ    4096u
#define UNIX_PATH_MAX   108

typedef struct {
    int      in_use;
    int      listening;
    int      connected;
    int      closed;
    int      peer;
    int      backlog_q[8];
    int      backlog_head;
    int      backlog_tail;
    char     path[UNIX_PATH_MAX];
    uint8_t  rx[UNIX_RING_SZ];
    uint32_t rx_head, rx_tail, rx_count;
} unix_sock_t;

static unix_sock_t g_usocks[UNIX_SOCK_MAX];

static int usock_alloc(void) {
    for (int i = 0; i < UNIX_SOCK_MAX; i++) {
        if (!g_usocks[i].in_use) {
            uint8_t *p = (uint8_t *)&g_usocks[i];
            for (size_t k = 0; k < sizeof(g_usocks[i]); k++) p[k] = 0;
            g_usocks[i].in_use = 1;
            g_usocks[i].peer = -1;
            return i;
        }
    }
    return -24; /* -EMFILE */
}

static int usock_write(int sid, const uint8_t *src, uint32_t len) {
    if (sid < 0 || sid >= UNIX_SOCK_MAX || !g_usocks[sid].in_use) return -9;
    int peer = g_usocks[sid].peer;
    if (peer < 0 || !g_usocks[peer].in_use || g_usocks[peer].closed) return -32; /* -EPIPE */
    unix_sock_t *dst = &g_usocks[peer];
    uint32_t n = 0;
    while (n < len && dst->rx_count < UNIX_RING_SZ) {
        dst->rx[dst->rx_head] = src[n++];
        dst->rx_head = (dst->rx_head + 1u) % UNIX_RING_SZ;
        dst->rx_count++;
    }
    return (int)n;
}

static int usock_read(int sid, uint8_t *dst, uint32_t len) {
    if (sid < 0 || sid >= UNIX_SOCK_MAX || !g_usocks[sid].in_use) return -9;
    unix_sock_t *s = &g_usocks[sid];
    uint32_t n = 0;
    while (n < len && s->rx_count > 0) {
        dst[n++] = s->rx[s->rx_tail];
        s->rx_tail = (s->rx_tail + 1u) % UNIX_RING_SZ;
        s->rx_count--;
    }
    if (n == 0 && s->closed) return 0;
    return (int)n;
}

static void usock_close(int sid) {
    if (sid < 0 || sid >= UNIX_SOCK_MAX || !g_usocks[sid].in_use) return;
    int peer = g_usocks[sid].peer;
    g_usocks[sid].closed = 1;
    g_usocks[sid].listening = 0;
    if (peer >= 0 && peer < UNIX_SOCK_MAX && g_usocks[peer].in_use) {
        g_usocks[peer].closed = 1;
        g_usocks[peer].peer = -1;
    }
    g_usocks[sid].peer = -1;
    g_usocks[sid].in_use = 0;
}
