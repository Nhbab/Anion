#include <stdint.h>
#include <stddef.h>
#include "efos.h"

#define ANION_FBIOGET_INFO 0x4601u
#define ANION_FBIOENABLE   0x4602u

typedef struct {
    uint8_t  success;
    uint8_t  pad;
    uint16_t major_ver;
    uint16_t minor_ver;
    uint16_t len_words;
} __attribute__((packed)) x11_reply_hdr_t;

typedef struct {
    uint32_t id;
    int16_t  x, y;
    uint16_t w, h;
    uint32_t bg;
    uint8_t  mapped;
} x11_win_t;

static x11_win_t g_wins[32];
static int g_win_count = 0;

static void fb_blit_rect(int fb_fd, uint32_t pitch, int16_t x, int16_t y,
                         uint16_t w, uint16_t h, uint32_t argb) {
    (void)fb_fd; (void)pitch; (void)x; (void)y; (void)w; (void)h; (void)argb;
}

static void compose_all(int fb_fd, uint32_t pitch, uint32_t sw, uint32_t sh) {
    for (int i = 0; i < g_win_count; i++) {
        if (i > 0 && !g_wins[i].mapped) continue;
        int16_t x = g_wins[i].x, y = g_wins[i].y;
        uint16_t w = g_wins[i].w, h = g_wins[i].h;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if ((uint32_t)x >= sw || (uint32_t)y >= sh) continue;
        fb_blit_rect(fb_fd, pitch, x, y, w, h, g_wins[i].bg);
    }
}

static void handle_request(int client_fd, const uint8_t *req, size_t n,
                           int fb_fd, uint32_t pitch, uint32_t sw, uint32_t sh) {
    if (n < 4) return;
    switch (req[0]) {
        case 1: { /* CreateWindow */
            if (n < 32 || g_win_count >= 32) break;
            uint32_t wid = *(const uint32_t *)(req + 4);
            int16_t  x   = *(const int16_t  *)(req + 12);
            int16_t  y   = *(const int16_t  *)(req + 14);
            uint16_t w   = *(const uint16_t *)(req + 16);
            uint16_t h   = *(const uint16_t *)(req + 18);
            g_wins[g_win_count++] = (x11_win_t){ wid, x, y, w, h, 0xFF2B3340u, 0 };
            break;
        }
        case 8: { /* MapWindow */
            if (n < 8) break;
            uint32_t wid = *(const uint32_t *)(req + 4);
            for (int i = 0; i < g_win_count; i++) {
                if (g_wins[i].id == wid) g_wins[i].mapped = 1;
            }
            compose_all(fb_fd, pitch, sw, sh);
            break;
        }
        case 20: { /* GetProperty */
            uint8_t reply[32] = {0};
            reply[0] = 1;
            (void)write(client_fd, reply, sizeof(reply));
            break;
        }
        default:
            break;
    }
}

int main(void) {
    const char msg[] = "xserver_min: skeleton ready (needs socket/IPC transport)\n";
    (void)write(1, msg, sizeof(msg) - 1);
    return 0;
}
