#include "devfs.h"
#include "kernel.h"

#define DEVFS_MAX_NODES 32
#define LOOP_MAX_DEVS    4

typedef struct {
    const vfs_node_t      *node;
    const anion_dev_ops_t *ops;
    void                  *ctx;
} devfs_entry_t;

typedef struct {
    uint8_t *base;
    uint32_t size;
    uint32_t offset;
    bool     active;
} loop_dev_t;

typedef struct {
    uint8_t         *virt;
    uint32_t         size;
    anion_fb_info_t  info;
    bool             available;
    bool             enabled;   /* stays false until triggered */
} fb_dev_t;

static devfs_entry_t g_devs[DEVFS_MAX_NODES];
static loop_dev_t    g_loops[LOOP_MAX_DEVS];
static fb_dev_t      g_fb;

static void *fb_map_mmio(uint32_t phys, uint32_t size) {
    /* Replace with your MMIO page-table mapper (PTE_P | PTE_RW | PTE_PCD | PTE_PWT)
     * if higher-half/identity mapping is not already active for LFB. */
    if (phys == 0 || size == 0) return NULL;
    return (void *)(uintptr_t)PHYS_TO_VIRT(phys);
}

static const devfs_entry_t *find_entry(const vfs_node_t *node) {
    if (!node) return NULL;
    for (int i = 0; i < DEVFS_MAX_NODES; i++) {
        if (g_devs[i].node == node)
            return &g_devs[i];
    }
    return NULL;
}

void devfs_register(vfs_node_t *node, const anion_dev_ops_t *ops, void *ctx) {
    if (!node || !ops) return;
    for (int i = 0; i < DEVFS_MAX_NODES; i++) {
        if (g_devs[i].node == NULL || g_devs[i].node == node) {
            g_devs[i].node = node;
            g_devs[i].ops  = ops;
            g_devs[i].ctx  = ctx;
            return;
        }
    }
}

bool devfs_has_ops(const vfs_node_t *node) {
    return find_entry(node) != NULL;
}

int devfs_read(const vfs_node_t *node, uint32_t offset, void *buf, size_t len) {
    const devfs_entry_t *e = find_entry(node);
    if (!e || !e->ops->read) return -1;
    return e->ops->read(e->ctx, offset, buf, len);
}

int devfs_write(const vfs_node_t *node, uint32_t offset, const void *buf, size_t len) {
    const devfs_entry_t *e = find_entry(node);
    if (!e || !e->ops->write) return -1;
    return e->ops->write(e->ctx, offset, buf, len);
}

int devfs_ioctl(const vfs_node_t *node, uint32_t req, void *arg) {
    const devfs_entry_t *e = find_entry(node);
    if (!e || !e->ops->ioctl) return -1;
    return e->ops->ioctl(e->ctx, req, arg);
}

static int loop_read_op(void *ctx, uint32_t offset, void *buf, size_t len) {
    loop_dev_t *ld = (loop_dev_t *)ctx;
    if (!ld || !ld->active || !ld->base || offset >= ld->size) return 0;
    uint32_t avail = ld->size - offset;
    if (len > avail) len = avail;
    k_memcpy(buf, ld->base + ld->offset + offset, len);
    return (int)len;
}

static int loop_write_op(void *ctx, uint32_t offset, const void *buf, size_t len) {
    loop_dev_t *ld = (loop_dev_t *)ctx;
    if (!ld || !ld->active || !ld->base || offset >= ld->size) return -1;
    uint32_t avail = ld->size - offset;
    if (len > avail) len = avail;
    k_memcpy(ld->base + ld->offset + offset, buf, len);
    return (int)len;
}

static const anion_dev_ops_t g_loop_ops = {
    .read  = loop_read_op,
    .write = loop_write_op,
    .ioctl = NULL,
};

int dev_loop_attach_buf(int idx, const void *buf, uint32_t size, uint32_t offset) {
    if (idx < 0 || idx >= LOOP_MAX_DEVS || !buf || size == 0 || offset >= size)
        return -1;
    g_loops[idx].base   = (uint8_t *)(uintptr_t)buf;
    g_loops[idx].size   = size;
    g_loops[idx].offset = offset;
    g_loops[idx].active = true;
    return 0;
}

int dev_loop_read(int idx, uint32_t offset, void *buf, size_t len) {
    if (idx < 0 || idx >= LOOP_MAX_DEVS) return -1;
    return loop_read_op(&g_loops[idx], offset, buf, len);
}

int dev_loop_write(int idx, uint32_t offset, const void *buf, size_t len) {
    if (idx < 0 || idx >= LOOP_MAX_DEVS) return -1;
    return loop_write_op(&g_loops[idx], offset, buf, len);
}

bool devfs_fb_is_enabled(void) {
    return g_fb.enabled;
}

int devfs_fb_trigger(void) {
    if (!g_fb.available) return -1;
    if (g_fb.enabled && g_fb.virt) return 0;

    g_fb.virt = (uint8_t *)fb_map_mmio(g_fb.info.phys_addr, g_fb.size);
    if (!g_fb.virt) return -1;
    g_fb.enabled = true;
    return 0;
}

static int fb_write_op(void *ctx, uint32_t offset, const void *buf, size_t len) {
    fb_dev_t *fb = (fb_dev_t *)ctx;
    if (!fb || !fb->available || offset >= fb->size) return -1;

    /* Trigger FB mapping on first explicit write */
    if (!fb->enabled && devfs_fb_trigger() != 0)
        return -1;

    uint32_t avail = fb->size - offset;
    if (len > avail) len = avail;
    k_memcpy(fb->virt + offset, buf, len);
    return (int)len;
}

static int fb_ioctl_op(void *ctx, uint32_t req, void *arg) {
    fb_dev_t *fb = (fb_dev_t *)ctx;
    if (!fb || !fb->available) return -1;

    switch (req) {
        case ANION_FBIOGET_INFO:
            if (!arg) return -1;
            k_memcpy(arg, &fb->info, sizeof(fb->info));
            return 0;
        case ANION_FBIOENABLE:
            return devfs_fb_trigger();
        case ANION_FBIODIABLE:
            fb->enabled = false;
            return 0;
        default:
            return -1;
    }
}

static const anion_dev_ops_t g_fb_ops = {
    .read  = NULL,
    .write = fb_write_op,
    .ioctl = fb_ioctl_op,
};

void devfs_init_devices(vfs_node_t *root,
                        const void *initrd, size_t initrd_size,
                        const anion_fb_info_t *fb_info) {
    if (!root) return;

    vfs_mkdir(root, "/dev");

    if (initrd && initrd_size > 0) {
        dev_loop_attach_buf(0, initrd, (uint32_t)initrd_size, 0);
        vfs_node_t *loop0 = vfs_open(root, "/dev/loop0", O_CREAT | O_RDWR);
        if (loop0) {
            loop0->size = (uint32_t)initrd_size;
            devfs_register(loop0, &g_loop_ops, &g_loops[0]);
        }
    }

    if (fb_info && fb_info->phys_addr != 0 && fb_info->pitch > 0 && fb_info->height > 0) {
        g_fb.info      = *fb_info;
        g_fb.size      = fb_info->pitch * fb_info->height;
        g_fb.virt      = NULL;
        g_fb.available = true;
        g_fb.enabled   = false; /* do not touch FB until triggered */

        vfs_node_t *fb0 = vfs_open(root, "/dev/fb0", O_CREAT | O_RDWR);
        if (fb0) {
            fb0->size = g_fb.size;
            devfs_register(fb0, &g_fb_ops, &g_fb);
        }
    }
}
