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
    uint8_t  byte_order;
    uint8_t  pad1;
    uint16_t major_version;
    uint16_t minor_version;
    uint16_t nbytes_vendor;
    uint32_t release_number;
    uint32_t resource_id_base;
    uint32_t resource_id_mask;
    uint32_t motion_buffer_size;
    uint16_t nbytes_names;
    uint16_t max_request_length;
    uint8_t  roots_len;
    uint8_t  pixmap_formats_len;
    uint8_t  image_byte_order;
    uint8_t  bitmap_format_bit_order;
    uint8_t  bitmap_format_scanline_unit;
    uint8_t  bitmap_format_scanline_pad;
    uint8_t  min_keycode;
    uint8_t  max_keycode;
    uint32_t pad2;
} __attribute__((packed)) x11_setup_prefix_t;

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

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static size_t slen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static void write_str(int fd, const char *s) {
    (void)write(fd, s, slen(s));
}

static void write_i32(int fd, int v) {
    char buf[16];
    int i = 0;
    uint32_t u;
    if (v < 0) {
        write_str(fd, "-");
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) { write_str(fd, "0"); return; }
    while (u > 0 && i < 15) {
        buf[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (i > 0) write(fd, &buf[--i], 1);
}

static uint8_t g_vfb_shadow[64u * 1024u];

static void vfb_fill_rect(uint32_t pitch, uint32_t height, uint32_t x, uint32_t y,
                           uint32_t w, uint32_t h, uint32_t px) {
    if (pitch == 0 || height == 0) return;
    for (uint32_t r = y; r < y + h && r < height; r++) {
        uint32_t off = r * pitch + x * 4u;
        if (off >= sizeof(g_vfb_shadow)) break;
        for (uint32_t c = 0; c < w && off + 3u < sizeof(g_vfb_shadow); c++, off += 4u) {
            g_vfb_shadow[off + 0] = (uint8_t)(px & 0xFFu);
            g_vfb_shadow[off + 1] = (uint8_t)((px >> 8) & 0xFFu);
            g_vfb_shadow[off + 2] = (uint8_t)((px >> 16) & 0xFFu);
            g_vfb_shadow[off + 3] = (uint8_t)((px >> 24) & 0xFFu);
        }
    }
}

static void build_x11_screen_setup(x11_setup_prefix_t *out, uint16_t w, uint16_t h, uint8_t depth) {
    uint8_t *p = (uint8_t *)out;
    for (size_t i = 0; i < sizeof(*out); i++) p[i] = 0;
    out->byte_order = 'l';
    out->major_version = 11;
    out->minor_version = 0;
    out->release_number = 12101000u;
    out->resource_id_base = 0x00200000u;
    out->resource_id_mask = 0x001FFFFFu;
    out->max_request_length = 65535u;
    out->roots_len = 1;
    out->pixmap_formats_len = 1;
    out->image_byte_order = 0;
    out->bitmap_format_bit_order = 0;
    out->bitmap_format_scanline_unit = 32;
    out->bitmap_format_scanline_pad = 32;
    out->min_keycode = 8;
    out->max_keycode = 255;
    (void)w; (void)h; (void)depth;
}

int main(int argc, char **argv) {
    const char *display = ":99";
    uint32_t width = 800, height = 600, bpp = 32, pitch = 800 * 4;
    int bind_fb0 = 0;
    int flush_once = 0;

    write_str(1, "xvfb: enter\n");

    for (int i = 1; i < argc; i++) {
        if (argv[i] && argv[i][0] == ':') {
            display = argv[i];
        } else if (argv[i] && (streq(argv[i], "-fb") || streq(argv[i], "--enable-fb"))) {
            bind_fb0 = 1;
        } else if (argv[i] && streq(argv[i], "-flush")) {
            flush_once = 1;
            bind_fb0 = 1;
        } else if (argv[i] && streq(argv[i], "-screen") && i + 1 < argc) {
            const char *s = argv[++i];
            uint32_t v = 0;
            int stage = 0;
            for (const char *c = s; ; c++) {
                if (*c >= '0' && *c <= '9') {
                    v = v * 10u + (uint32_t)(*c - '0');
                } else if (*c == 'x' || *c == '\0') {
                    if (stage == 0 && v) width = v;
                    else if (stage == 1 && v) height = v;
                    else if (stage == 2 && v) bpp = v;
                    v = 0;
                    stage++;
                    if (*c == '\0') break;
                }
            }
            pitch = width * (bpp / 8u ? bpp / 8u : 4u);
        }
    }

    int fb_fd = open("/dev/fb0", 2);
    write_str(1, "xvfb: open(/dev/fb0)=");
    write_i32(1, fb_fd);
    write_str(1, "\n");

    anion_fb_info_t info;
    int have_fb = 0;
    if (fb_fd >= 0) {
        int io_rc = sys_ioctl_raw(fb_fd, ANION_FBIOGET_INFO, &info);
        write_str(1, "xvfb: ioctl(GET_INFO)=");
        write_i32(1, io_rc);
        write_str(1, "\n");
        if (io_rc == 0) {
            have_fb = 1;
            if (info.width)  width  = info.width;
            if (info.height) height = info.height;
            if (info.pitch)  pitch  = info.pitch;
            if (info.bpp)    bpp    = info.bpp;
        }
    }

    vfb_fill_rect(pitch, height, 0, 0, width, height, 0x001E242Bu);
    vfb_fill_rect(pitch, height, 16, 16, 128, 32, 0x003B82F6u);

    x11_setup_prefix_t setup;
    build_x11_screen_setup(&setup, (uint16_t)width, (uint16_t)height, (uint8_t)bpp);

    write_str(1, "Xvfb (X11r11 shadow DDX) display=");
    write_str(1, display);
    write_str(1, " ");
    write_i32(1, (int)width);
    write_str(1, "x");
    write_i32(1, (int)height);
    write_str(1, "x");
    write_i32(1, (int)bpp);

    if (!bind_fb0) {
        write_str(1, " [fb0 dormant; pass -fb to trigger]\n");
        if (fb_fd >= 0) close(fb_fd);
        return 0;
    }

    if (!have_fb) {
        write_str(2, "\nXvfb: /dev/fb0 ioctl unavailable\n");
        if (fb_fd >= 0) close(fb_fd);
        return 1;
    }

    int en_rc = sys_ioctl_raw(fb_fd, ANION_FBIOENABLE, NULL);
    write_str(1, "\nxvfb: ioctl(ENABLE)=");
    write_i32(1, en_rc);
    write_str(1, "\n");
    if (en_rc < 0) {
        write_str(2, "Xvfb: ANION_FBIOENABLE failed\n");
        close(fb_fd);
        return 2;
    }

    if (flush_once) {
        size_t chunk = pitch < sizeof(g_vfb_shadow) ? pitch : sizeof(g_vfb_shadow);
        if (chunk > 0) (void)write(fb_fd, g_vfb_shadow, chunk);
    }

    write_str(1, " [fb0 triggered & active]\n");
    close(fb_fd);
    return 0;
}
