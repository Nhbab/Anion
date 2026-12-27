#ifndef ANION_VFS_H
#define ANION_VFS_H

#include "kernel.h"

#define VFS_FILE 1u
#define VFS_DIR  2u

#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR   0x0002
#define O_CREAT  0x0040
#define O_TRUNC  0x0200
#define O_APPEND 0x0400

#define VFS_NAME_MAX 64
#define VFS_PATH_MAX 256

typedef struct vfs_node {
    char     name[VFS_NAME_MAX];
    uint32_t type;
    uint32_t size;
    uint32_t capacity;
    uint8_t *data;
    struct vfs_node *parent;
    struct vfs_node *children;
    struct vfs_node *next;
} vfs_node_t;

struct vfs_stat {
    uint32_t type;
    uint32_t size;
};

struct vfs_dirent {
    char     name[VFS_NAME_MAX];
    uint32_t type;
    uint32_t size;
};

void        vfs_init(const void *initrd, size_t initrd_size);
vfs_node_t *vfs_root(void);
vfs_node_t *vfs_resolve(vfs_node_t *cwd, const char *path);
vfs_node_t *vfs_open(vfs_node_t *cwd, const char *path, int flags);
vfs_node_t *vfs_mkdir(vfs_node_t *cwd, const char *path);
int         vfs_unlink(vfs_node_t *cwd, const char *path);
int         vfs_read(vfs_node_t *node, uint32_t offset, void *buf, size_t len);
int         vfs_write(vfs_node_t *node, uint32_t offset, const void *buf, size_t len);
bool        vfs_readdir(vfs_node_t *dir, uint32_t index, struct vfs_dirent *out);
void        vfs_get_path(vfs_node_t *node, char *buf, size_t buf_sz);


struct anion_fb_info;
void vfs_set_framebuffer(const struct anion_fb_info *fb_info);

#endif
