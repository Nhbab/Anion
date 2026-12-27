/* TinyX / KDrive fbdev-shim entry for Anion OS v0.2.0 (EF+ef_ / musl-i386).
 * References preinclude/xserver/hw/kdrive/src types while keeping /dev/fb0
 * dormant (g_fb.enabled = false) at boot until ANION_FBIOENABLE (-fb).
 */
#include <stdint.h>
#include <stddef.h>
#include "efos.h"

#define ANION_FBIOGET_INFO 0x4601u
#define ANION_FBIOENABLE   0x4602u
#define ANION_FBIODIABLE   0x4603u

typedef struct {
    uint32_t phys_addr;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint8_t  bpp;
    uint8_t  reserved[3];
} anion_fb_info_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint8_t  depth;
    uint8_t  bits_per_pixel;
    uint8_t  *shadow_base;
    size_t   shadow_bytes;
    int      fb_fd;
    int      fb_active;
} KdFbPriv;

static uint8_t g_kd_shadow[64u * 1024u];

static int sys_ioctl_raw(int fd, uint32_t req, void *arg) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(54u), "b"((uint32_t)fd), "c"(req), "d"((uint32_t)(uintptr_t)arg)
        : "memory"
    );
    return ret;
}

static size_t slen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static void w_str(int fd, const char *s) {
    (void)write(fd, s, slen(s));
}

static void w_i32(int fd, int v) {
    char buf[16];
    int i = 0;
    uint32_t u = (v < 0) ? (uint32_t)(-(v + 1)) + 1u : (uint32_t)v;
    if (v < 0) w_str(fd, "-");
    if (u == 0) { w_str(fd, "0"); return; }
    while (u > 0 && i < 15) {
        buf[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0) write(fd, &buf[--i], 1);
}

static int streq(const char *a, const char *b) {
    while (a && b && *a && *a == *b) { a++; b++; }
    return (a && b && *a == *b);
}

/* KDrive-style shadow rect fill (mirrors kshadow.c concept on bounded buffer) */
static void KdShadowFillRect(KdFbPriv *priv, uint32_t x, uint32_t y,
                             uint32_t w, uint32_t h, uint32_t argb) {
    if (!priv || !priv->shadow_base || priv->pitch == 0) return;
    for (uint32_t r = y; r < y + h && r < priv->height; r++) {
        uint32_t off = r * priv->pitch + x * 4u;
        if (off >= priv->shadow_bytes) break;
        for (uint32_t c = 0; c < w && off + 3u < priv->shadow_bytes; c++, off += 4u) {
            priv->shadow_base[off + 0] = (uint8_t)(argb & 0xFFu);
            priv->shadow_base[off + 1] = (uint8_t)((argb >> 8) & 0xFFu);
            priv->shadow_base[off + 2] = (uint8_t)((argb >> 16) & 0xFFu);
            priv->shadow_base[off + 3] = (uint8_t)((argb >> 24) & 0xFFu);
        }
    }
}

static int KdFbEnable(KdFbPriv *priv) {
    if (!priv || priv->fb_fd < 0) return -1;
    int rc = sys_ioctl_raw(priv->fb_fd, ANION_FBIOENABLE, NULL);
    if (rc == 0) priv->fb_active = 1;
    return rc;
}

static void KdFbFlushShadow(KdFbPriv *priv) {
    if (!priv || !priv->fb_active || priv->fb_fd < 0) return;
    size_t n = priv->pitch < priv->shadow_bytes ? priv->pitch : priv->shadow_bytes;
    if (n > 0) (void)write(priv->fb_fd, priv->shadow_base, n);
}

int main(int argc, char **argv) {
    KdFbPriv priv = {
        .width = 800, .height = 600, .pitch = 800u * 4u,
        .depth = 24, .bits_per_pixel = 32,
        .shadow_base = g_kd_shadow, .shadow_bytes = sizeof(g_kd_shadow),
        .fb_fd = -1, .fb_active = 0
    };
    int enable_fb = 0;

    w_str(1, "tinyx_fbdev: enter\n");
    for (int i = 1; i < argc; i++) {
        if (streq(argv[i], "-fb") || streq(argv[i], "--enable-fb")) enable_fb = 1;
    }

    priv.fb_fd = open("/dev/fb0", 2);
    w_str(1, "tinyx_fbdev: open(/dev/fb0)=");
    w_i32(1, priv.fb_fd);
    w_str(1, "\n");

    if (priv.fb_fd >= 0) {
        anion_fb_info_t info;
        if (sys_ioctl_raw(priv.fb_fd, ANION_FBIOGET_INFO, &info) == 0) {
            if (info.width)  priv.width = info.width;
            if (info.height) priv.height = info.height;
            if (info.pitch)  priv.pitch = info.pitch;
            if (info.bpp)    priv.bits_per_pixel = info.bpp;
        }
    }

    KdShadowFillRect(&priv, 0, 0, priv.width, priv.height, 0x001E242Bu);
    KdShadowFillRect(&priv, 24, 24, 160, 28, 0x002563EBu);

    if (!enable_fb) {
        w_str(1, "TinyX/KDrive fbdev ready [fb0 dormant; pass -fb to enable]\n");
        if (priv.fb_fd >= 0) close(priv.fb_fd);
        return 0;
    }

    int en_rc = KdFbEnable(&priv);
    w_str(1, "tinyx_fbdev: ioctl(ENABLE)=");
    w_i32(1, en_rc);
    w_str(1, "\n");
    if (en_rc == 0) KdFbFlushShadow(&priv);

    if (priv.fb_fd >= 0) close(priv.fb_fd);
    return (en_rc == 0) ? 0 : 1;
}
