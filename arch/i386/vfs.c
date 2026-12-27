#include "ext2.h"
#include "devfs.h"
#include "vfs.h"

static vfs_node_t *root_node;

static vfs_node_t *alloc_node(const char *name, uint32_t type, vfs_node_t *parent) {
    vfs_node_t *n = (vfs_node_t *)kzalloc(sizeof(vfs_node_t));
    if (!n) return NULL;
    k_strncpy(n->name, name, VFS_NAME_MAX - 1u);
    n->type = type;
    n->parent = parent ? parent : n;
    if (parent) {
        n->next = parent->children;
        parent->children = n;
    }
    return n;
}

static vfs_node_t *find_child(vfs_node_t *dir, const char *name) {
    if (!dir || dir->type != VFS_DIR) return NULL;
    if (k_strcmp(name, ".") == 0) return dir;
    if (k_strcmp(name, "..") == 0) return dir->parent ? dir->parent : dir;
    for (vfs_node_t *c = dir->children; c; c = c->next) {
        if (k_strcmp(c->name, name) == 0)
            return c;
    }
    return NULL;
}

static vfs_node_t *resolve_parent(vfs_node_t *cwd, const char *path, char *leaf_out) {
    if (!path || !*path) return NULL;
    vfs_node_t *cur = (path[0] == '/') ? root_node : (cwd ? cwd : root_node);
    const char *p = path;

    while (*p == '/') p++;
    if (!*p) return NULL;

    char seg[VFS_NAME_MAX];
    for (;;) {
        size_t len = 0;
        while (*p && *p != '/') {
            if (len < VFS_NAME_MAX - 1u)
                seg[len++] = *p;
            p++;
        }
        seg[len] = '\0';
        while (*p == '/') p++;

        if (!*p) {
            k_strcpy(leaf_out, seg);
            return cur;
        }
        cur = find_child(cur, seg);
        if (!cur || cur->type != VFS_DIR)
            return NULL;
    }
}

static vfs_node_t *mkdir_p(const char *path) {
    vfs_node_t *cur = root_node;
    const char *p = path;
    while (*p == '/') p++;
    char seg[VFS_NAME_MAX];
    while (*p) {
        size_t len = 0;
        while (*p && *p != '/') {
            if (len < VFS_NAME_MAX - 1u)
                seg[len++] = *p;
            p++;
        }
        seg[len] = '\0';
        while (*p == '/') p++;
        if (len == 0 || k_strcmp(seg, ".") == 0) continue;
        if (k_strcmp(seg, "..") == 0) {
            cur = cur->parent ? cur->parent : cur;
            continue;
        }
        vfs_node_t *nxt = find_child(cur, seg);
        if (!nxt)
            nxt = alloc_node(seg, VFS_DIR, cur);
        if (!nxt || nxt->type != VFS_DIR)
            return NULL;
        cur = nxt;
    }
    return cur;
}

static uint32_t parse_octal(const char *s, size_t n) {
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\0' || s[i] == ' ') {
            if (v > 0) break;
            continue;
        }
        if (s[i] >= '0' && s[i] <= '7')
            v = (v << 3) | (uint32_t)(s[i] - '0');
    }
    return v;
}

static void unpack_tar(const uint8_t *tar, size_t size) {
    size_t off = 0;
    while (off + 512u <= size) {
        const uint8_t *hdr = tar + off;
        bool zero = true;
        for (size_t i = 0; i < 512u; i++) {
            if (hdr[i] != 0) { zero = false; break; }
        }
        if (zero) break;

        char name[VFS_PATH_MAX];
        const char *raw_name = (const char *)hdr;
        const char *prefix   = (const char *)(hdr + 345);
        size_t idx = 0;

        if (prefix[0]) {
            for (size_t i = 0; i < 155u && prefix[i] && idx < VFS_PATH_MAX - 2u; i++)
                name[idx++] = prefix[i];
            name[idx++] = '/';
        }
        for (size_t i = 0; i < 100u && raw_name[i] && idx < VFS_PATH_MAX - 1u; i++)
            name[idx++] = raw_name[i];
        name[idx] = '\0';

        uint32_t fsize = parse_octal((const char *)(hdr + 124), 12);
        char typeflag = (char)hdr[156];
        off += 512u;

        size_t blocks_bytes = ((size_t)fsize + 511u) & ~(size_t)511u;
        if (off + blocks_bytes > size) break;

        /* Skip pax extended headers */
        if (typeflag == 'x' || typeflag == 'g') {
            off += blocks_bytes;
            continue;
        }

        const char *clean = name;
        while (clean[0] == '.' && clean[1] == '/') clean += 2;
        while (clean[0] == '/') clean++;

        if (*clean) {
            if (typeflag == '5') {
                mkdir_p(clean);
            } else if (typeflag == '0' || typeflag == '\0') {
                /* Ensure parent directory exists */
                char dir_path[VFS_PATH_MAX];
                k_strncpy(dir_path, clean, VFS_PATH_MAX - 1u);
                int last_slash = -1;
                for (int i = 0; dir_path[i]; i++) {
                    if (dir_path[i] == '/') last_slash = i;
                }
                vfs_node_t *parent = root_node;
                const char *leaf = clean;
                if (last_slash >= 0) {
                    dir_path[last_slash] = '\0';
                    parent = mkdir_p(dir_path);
                    leaf = clean + last_slash + 1;
                }
                if (parent && *leaf) {
                    vfs_node_t *fn = find_child(parent, leaf);
                    if (!fn) fn = alloc_node(leaf, VFS_FILE, parent);
                    if (fn && fn->type == VFS_FILE) {
                        fn->size = 0;
                        if (fsize > 0)
                            vfs_write(fn, 0, tar + off, fsize);
                    }
                }
            }
        }

        off += blocks_bytes;
    }
}


static anion_fb_info_t g_pending_fb;
static bool            g_has_pending_fb;

void vfs_set_framebuffer(const struct anion_fb_info *fb_info) {
    const anion_fb_info_t *info = (const anion_fb_info_t *)fb_info;
    if (!info || info->phys_addr == 0 || info->pitch == 0 || info->height == 0)
        return;
    g_pending_fb = *info;
    g_has_pending_fb = true;
    if (root_node)
        devfs_init_devices(root_node, NULL, 0, &g_pending_fb);
}

void vfs_init(const void *initrd, size_t initrd_size) {
    root_node = alloc_node("", VFS_DIR, NULL);
    mkdir_p("bin");
    mkdir_p("lib");
    mkdir_p("etc");
    mkdir_p("tmp");
    mkdir_p("home");

    if (initrd && initrd_size >= 512u)
        unpack_tar((const uint8_t *)initrd, initrd_size);

    if (!vfs_resolve(root_node, "/etc/motd")) {
        vfs_node_t *motd = vfs_open(root_node, "/etc/motd", O_CREAT | O_WRONLY);
        if (motd) {
            const char *txt = "Welcome to Anion OS (EF+ef_ .ef/.efl runtime)\n";
            vfs_write(motd, 0, txt, k_strlen(txt));
        }
    }
    devfs_init_devices(root_node, initrd, initrd_size, g_has_pending_fb ? &g_pending_fb : NULL);
    ext2_mount_loop(root_node, 0, "/mnt/ext2");

}

vfs_node_t *vfs_root(void) {
    return root_node;
}

vfs_node_t *vfs_resolve(vfs_node_t *cwd, const char *path) {
    if (!path || !*path) return NULL;
    vfs_node_t *cur = (path[0] == '/') ? root_node : (cwd ? cwd : root_node);
    const char *p = path;
    while (*p == '/') p++;
    if (!*p) return cur;

    char seg[VFS_NAME_MAX];
    while (*p) {
        size_t len = 0;
        while (*p && *p != '/') {
            if (len < VFS_NAME_MAX - 1u)
                seg[len++] = *p;
            p++;
        }
        seg[len] = '\0';
        while (*p == '/') p++;
        cur = find_child(cur, seg);
        if (!cur) return NULL;
        if (*p && cur->type != VFS_DIR) return NULL;
    }
    return cur;
}

vfs_node_t *vfs_open(vfs_node_t *cwd, const char *path, int flags) {
    vfs_node_t *n = vfs_resolve(cwd, path);
    if (n) {
        if (n->type == VFS_FILE && (flags & O_TRUNC)) {
            n->size = 0;
            ext2_sync_node(n);
        }
        return n;
    }
    if (!(flags & O_CREAT))
        return NULL;

    char leaf[VFS_NAME_MAX];
    vfs_node_t *parent = resolve_parent(cwd, path, leaf);
    if (!parent || parent->type != VFS_DIR)
        return NULL;
    if (k_strcmp(leaf, ".") == 0 || k_strcmp(leaf, "..") == 0 || !*leaf)
        return NULL;
    vfs_node_t *created = alloc_node(leaf, VFS_FILE, parent);
    if (created) ext2_sync_node(created);
    return created;
}

vfs_node_t *vfs_mkdir(vfs_node_t *cwd, const char *path) {
    if (vfs_resolve(cwd, path))
        return NULL;
    char leaf[VFS_NAME_MAX];
    vfs_node_t *parent = resolve_parent(cwd, path, leaf);
    if (!parent || parent->type != VFS_DIR || !*leaf)
        return NULL;
    vfs_node_t *dir = alloc_node(leaf, VFS_DIR, parent);
    if (dir) ext2_sync_node(dir);
    return dir;
}

int vfs_unlink(vfs_node_t *cwd, const char *path) {
    char leaf[VFS_NAME_MAX];
    vfs_node_t *parent = resolve_parent(cwd, path, leaf);
    if (!parent || parent->type != VFS_DIR)
        return -1;
    vfs_node_t *prev = NULL;
    for (vfs_node_t *c = parent->children; c; prev = c, c = c->next) {
        if (k_strcmp(c->name, leaf) == 0) {
            if (c->type == VFS_DIR && c->children != NULL)
                return -1; /* directory not empty */
            if (prev) prev->next = c->next;
            else      parent->children = c->next;
            ext2_sync_unlink(parent, leaf);
            if (c->data) kfree(c->data);
            kfree(c);
            return 0;
        }
    }
    return -1;
}

int vfs_read(vfs_node_t *node, uint32_t offset, void *buf, size_t len) {
    if (devfs_has_ops(node))
        return devfs_read(node, offset, buf, len);
    if (!node || node->type != VFS_FILE) return -1;
    if (offset >= node->size) return 0;
    size_t avail = node->size - offset;
    if (len > avail) len = avail;
    if (len > 0 && node->data)
        k_memcpy(buf, node->data + offset, len);
    return (int)len;
}

int vfs_write(vfs_node_t *node, uint32_t offset, const void *buf, size_t len) {
    if (devfs_has_ops(node))
        return devfs_write(node, offset, buf, len);
    if (!node || node->type != VFS_FILE) return -1;
    if (len == 0) return 0;
    uint32_t end = offset + (uint32_t)len;
    if (end < offset) return -1;

    if (end > node->capacity) {
        size_t new_cap = node->capacity ? node->capacity : 256u;
        while (new_cap < end) new_cap *= 2u;
        uint8_t *nd = (uint8_t *)krealloc(node->data, new_cap);
        if (!nd) return -1;
        if (new_cap > node->capacity)
            k_memset(nd + node->capacity, 0, new_cap - node->capacity);
        node->data = nd;
        node->capacity = (uint32_t)new_cap;
    }
    k_memcpy(node->data + offset, buf, len);
    if (end > node->size)
        node->size = end;
    ext2_sync_node(node);
    return (int)len;
}

bool vfs_readdir(vfs_node_t *dir, uint32_t index, struct vfs_dirent *out) {
    if (!dir || dir->type != VFS_DIR || !out) return false;
    uint32_t i = 0;
    for (vfs_node_t *c = dir->children; c; c = c->next) {
        if (i == index) {
            k_strncpy(out->name, c->name, VFS_NAME_MAX - 1u);
            out->name[VFS_NAME_MAX - 1u] = '\0';
            out->type = c->type;
            out->size = c->size;
            return true;
        }
        i++;
    }
    return false;
}

void vfs_get_path(vfs_node_t *node, char *buf, size_t buf_sz) {
    if (!buf || buf_sz < 2u) return;
    if (!node || node == root_node) {
        buf[0] = '/';
        buf[1] = '\0';
        return;
    }
    const char *parts[16];
    int depth = 0;
    vfs_node_t *cur = node;
    while (cur && cur != root_node && depth < 16) {
        parts[depth++] = cur->name;
        cur = cur->parent;
    }
    size_t pos = 0;
    for (int i = depth - 1; i >= 0; i--) {
        if (pos + 1u < buf_sz) buf[pos++] = '/';
        const char *s = parts[i];
        while (*s && pos + 1u < buf_sz)
            buf[pos++] = *s++;
    }
    if (pos == 0 && buf_sz >= 2u) buf[pos++] = '/';
    buf[pos] = '\0';
}
