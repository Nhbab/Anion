#ifndef ANION_EXT2_H
#define ANION_EXT2_H

#include <stdbool.h>
#include <stdint.h>
#include "vfs.h"

#define EXT2_SUPER_MAGIC 0xEF53u

bool ext2_mount_loop(vfs_node_t *root, int loop_idx, const char *mount_path);
bool ext2_mount_ata_root(vfs_node_t *root);
bool ext2_is_ata_mounted(void);
void ext2_sync_node(vfs_node_t *node);
void ext2_sync_unlink(vfs_node_t *parent, const char *name);

#endif
