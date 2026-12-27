#include "ext2.h"
#include "ata_pio.h"
#include "devfs.h"
#include "kernel.h"
#include "string.h"

typedef struct {
    uint32_t inodes_count;
    uint32_t blocks_count;
    uint32_t r_blocks_count;
    uint32_t free_blocks_count;
    uint32_t free_inodes_count;
    uint32_t first_data_block;
    uint32_t log_block_size;
    uint32_t log_frag_size;
    uint32_t blocks_per_group;
    uint32_t frags_per_group;
    uint32_t inodes_per_group;
    uint32_t mtime;
    uint32_t wtime;
    uint16_t mnt_count;
    uint16_t max_mnt_count;
    uint16_t magic;
    uint16_t state;
    uint16_t errors;
    uint16_t minor_rev_level;
    uint32_t lastcheck;
    uint32_t checkinterval;
    uint32_t creator_os;
    uint32_t rev_level;
    uint16_t def_resuid;
    uint16_t def_resgid;
    uint32_t first_ino;
    uint16_t inode_size;
} __attribute__((packed)) ext2_sb_t;

typedef struct {
    uint32_t block_bitmap;
    uint32_t inode_bitmap;
    uint32_t inode_table;
    uint16_t free_blocks_count;
    uint16_t free_inodes_count;
    uint16_t used_dirs_count;
    uint16_t pad;
    uint32_t reserved[3];
} __attribute__((packed)) ext2_bgd_t;

typedef struct {
    uint16_t mode;
    uint16_t uid;
    uint32_t size;
    uint32_t atime;
    uint32_t ctime;
    uint32_t mtime;
    uint32_t dtime;
    uint16_t gid;
    uint16_t links_count;
    uint32_t blocks;
    uint32_t flags;
    uint32_t osd1;
    uint32_t block[15];
} __attribute__((packed)) ext2_inode_t;

typedef struct {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[];
} __attribute__((packed)) ext2_dirent_t;

static bool      g_ata_mounted = false;
static bool      g_populating  = false;
static ext2_sb_t g_sb;
static uint32_t  g_block_size  = 4096u;
static uint32_t  g_bgd_block   = 1u;

bool ext2_is_ata_mounted(void) {
    return g_ata_mounted;
}

static int dev_read_raw(int loop_idx, uint64_t offset, void *out, size_t len) {
    if (loop_idx < 0)
        return ata_pio_read_bytes(offset, out, len);
    return dev_loop_read(loop_idx, (uint32_t)offset, out, len);
}

static int read_block(int loop_idx, uint32_t block_size, uint32_t block_no, void *out) {
    if (block_no == 0) {
        k_memset(out, 0, block_size);
        return 0;
    }
    return dev_read_raw(loop_idx, (uint64_t)block_no * block_size, out, block_size);
}

static int write_block_ata(uint32_t block_no, const void *in) {
    if (block_no == 0) return -1;
    return ata_pio_write_bytes((uint64_t)block_no * g_block_size, in, g_block_size);
}

static int read_inode(int loop_idx, const ext2_sb_t *sb, uint32_t bgd_block,
                      uint32_t ino, ext2_inode_t *out) {
    if (ino == 0 || sb->inodes_per_group == 0) return -1;
    uint32_t block_size = 1024u << sb->log_block_size;
    uint32_t group      = (ino - 1u) / sb->inodes_per_group;
    uint32_t index      = (ino - 1u) % sb->inodes_per_group;
    uint16_t inode_sz   = sb->inode_size ? sb->inode_size : 128u;

    ext2_bgd_t bgd;
    if (dev_read_raw(loop_idx, (uint64_t)bgd_block * block_size + group * sizeof(bgd), &bgd, sizeof(bgd)) < 0)
        return -1;

    uint64_t off = (uint64_t)bgd.inode_table * block_size + (uint64_t)index * inode_sz;
    if (dev_read_raw(loop_idx, off, out, sizeof(*out)) < 0)
        return -1;
    return 0;
}

static int write_inode_ata(uint32_t ino, const ext2_inode_t *in) {
    if (ino == 0 || g_sb.inodes_per_group == 0) return -1;
    uint32_t group    = (ino - 1u) / g_sb.inodes_per_group;
    uint32_t index    = (ino - 1u) % g_sb.inodes_per_group;
    uint16_t inode_sz = g_sb.inode_size ? g_sb.inode_size : 128u;

    ext2_bgd_t bgd;
    if (ata_pio_read_bytes((uint64_t)g_bgd_block * g_block_size + group * sizeof(bgd), &bgd, sizeof(bgd)) < 0)
        return -1;

    uint64_t off = (uint64_t)bgd.inode_table * g_block_size + (uint64_t)index * inode_sz;
    return ata_pio_write_bytes(off, in, sizeof(*in));
}

static void flush_sb_ata(void) {
    ata_pio_write_bytes(1024u, &g_sb, sizeof(g_sb));
}

static uint32_t alloc_block_ata(void) {
    uint32_t num_groups = (g_sb.blocks_count + g_sb.blocks_per_group - 1u) / g_sb.blocks_per_group;
    uint8_t *bm = (uint8_t *)kzalloc(g_block_size);
    if (!bm) return 0;

    for (uint32_t g = 0; g < num_groups; g++) {
        ext2_bgd_t bgd;
        uint64_t bgd_off = (uint64_t)g_bgd_block * g_block_size + g * sizeof(bgd);
        if (ata_pio_read_bytes(bgd_off, &bgd, sizeof(bgd)) < 0) continue;
        if (bgd.free_blocks_count == 0) continue;

        if (read_block(-1, g_block_size, bgd.block_bitmap, bm) < 0) continue;
        uint32_t max_bits = g_sb.blocks_per_group;
        if (g * g_sb.blocks_per_group + max_bits > g_sb.blocks_count)
            max_bits = g_sb.blocks_count - g * g_sb.blocks_per_group;

        for (uint32_t bit = 0; bit < max_bits; bit++) {
            if ((bm[bit >> 3] & (1u << (bit & 7u))) == 0) {
                bm[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
                write_block_ata(bgd.block_bitmap, bm);
                bgd.free_blocks_count--;
                ata_pio_write_bytes(bgd_off, &bgd, sizeof(bgd));
                if (g_sb.free_blocks_count > 0) g_sb.free_blocks_count--;
                flush_sb_ata();

                uint32_t blk_no = g_sb.first_data_block + g * g_sb.blocks_per_group + bit;
                k_memset(bm, 0, g_block_size);
                write_block_ata(blk_no, bm);
                kfree(bm);
                return blk_no;
            }
        }
    }
    kfree(bm);
    return 0;
}

static void free_block_ata(uint32_t blk_no) {
    if (blk_no < g_sb.first_data_block || blk_no >= g_sb.blocks_count) return;
    uint32_t rel = blk_no - g_sb.first_data_block;
    uint32_t g   = rel / g_sb.blocks_per_group;
    uint32_t bit = rel % g_sb.blocks_per_group;

    ext2_bgd_t bgd;
    uint64_t bgd_off = (uint64_t)g_bgd_block * g_block_size + g * sizeof(bgd);
    if (ata_pio_read_bytes(bgd_off, &bgd, sizeof(bgd)) < 0) return;

    uint8_t *bm = (uint8_t *)kzalloc(g_block_size);
    if (!bm) return;
    if (read_block(-1, g_block_size, bgd.block_bitmap, bm) >= 0) {
        if (bm[bit >> 3] & (1u << (bit & 7u))) {
            bm[bit >> 3] &= (uint8_t)~(1u << (bit & 7u));
            write_block_ata(bgd.block_bitmap, bm);
            bgd.free_blocks_count++;
            ata_pio_write_bytes(bgd_off, &bgd, sizeof(bgd));
            g_sb.free_blocks_count++;
            flush_sb_ata();
        }
    }
    kfree(bm);
}

static uint32_t alloc_inode_ata(bool is_dir) {
    uint32_t num_groups = (g_sb.inodes_count + g_sb.inodes_per_group - 1u) / g_sb.inodes_per_group;
    uint8_t *bm = (uint8_t *)kzalloc(g_block_size);
    if (!bm) return 0;

    for (uint32_t g = 0; g < num_groups; g++) {
        ext2_bgd_t bgd;
        uint64_t bgd_off = (uint64_t)g_bgd_block * g_block_size + g * sizeof(bgd);
        if (ata_pio_read_bytes(bgd_off, &bgd, sizeof(bgd)) < 0) continue;
        if (bgd.free_inodes_count == 0) continue;

        if (read_block(-1, g_block_size, bgd.inode_bitmap, bm) < 0) continue;
        for (uint32_t bit = 0; bit < g_sb.inodes_per_group; bit++) {
            uint32_t ino = g * g_sb.inodes_per_group + bit + 1u;
            if (ino < 11u) continue; /* skip reserved inodes 1..10 */
            if ((bm[bit >> 3] & (1u << (bit & 7u))) == 0) {
                bm[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
                write_block_ata(bgd.inode_bitmap, bm);
                bgd.free_inodes_count--;
                if (is_dir) bgd.used_dirs_count++;
                ata_pio_write_bytes(bgd_off, &bgd, sizeof(bgd));
                if (g_sb.free_inodes_count > 0) g_sb.free_inodes_count--;
                flush_sb_ata();
                kfree(bm);
                return ino;
            }
        }
    }
    kfree(bm);
    return 0;
}

static void free_inode_ata(uint32_t ino, bool is_dir) {
    if (ino < 11u || ino > g_sb.inodes_count) return;
    uint32_t g   = (ino - 1u) / g_sb.inodes_per_group;
    uint32_t bit = (ino - 1u) % g_sb.inodes_per_group;

    ext2_bgd_t bgd;
    uint64_t bgd_off = (uint64_t)g_bgd_block * g_block_size + g * sizeof(bgd);
    if (ata_pio_read_bytes(bgd_off, &bgd, sizeof(bgd)) < 0) return;

    uint8_t *bm = (uint8_t *)kzalloc(g_block_size);
    if (!bm) return;
    if (read_block(-1, g_block_size, bgd.inode_bitmap, bm) >= 0) {
        if (bm[bit >> 3] & (1u << (bit & 7u))) {
            bm[bit >> 3] &= (uint8_t)~(1u << (bit & 7u));
            write_block_ata(bgd.inode_bitmap, bm);
            bgd.free_inodes_count++;
            if (is_dir && bgd.used_dirs_count > 0) bgd.used_dirs_count--;
            ata_pio_write_bytes(bgd_off, &bgd, sizeof(bgd));
            g_sb.free_inodes_count++;
            flush_sb_ata();
        }
    }
    kfree(bm);
}

static void free_inode_blocks_ata(ext2_inode_t *ino) {
    uint32_t ptrs = g_block_size / 4u;
    for (uint32_t i = 0; i < 12; i++) {
        if (ino->block[i]) {
            free_block_ata(ino->block[i]);
            ino->block[i] = 0;
        }
    }
    if (ino->block[12]) {
        uint32_t *ind = (uint32_t *)kzalloc(g_block_size);
        if (ind && read_block(-1, g_block_size, ino->block[12], ind) >= 0) {
            for (uint32_t j = 0; j < ptrs; j++) {
                if (ind[j]) free_block_ata(ind[j]);
            }
        }
        if (ind) kfree(ind);
        free_block_ata(ino->block[12]);
        ino->block[12] = 0;
    }
    if (ino->block[13]) {
        uint32_t *dind = (uint32_t *)kzalloc(g_block_size);
        uint32_t *ind  = (uint32_t *)kzalloc(g_block_size);
        if (dind && ind && read_block(-1, g_block_size, ino->block[13], dind) >= 0) {
            for (uint32_t k = 0; k < ptrs; k++) {
                if (!dind[k]) continue;
                if (read_block(-1, g_block_size, dind[k], ind) >= 0) {
                    for (uint32_t j = 0; j < ptrs; j++) {
                        if (ind[j]) free_block_ata(ind[j]);
                    }
                }
                free_block_ata(dind[k]);
            }
        }
        if (ind) kfree(ind);
        if (dind) kfree(dind);
        free_block_ata(ino->block[13]);
        ino->block[13] = 0;
    }
    ino->blocks = 0;
}

static uint8_t *read_inode_data(int loop_idx, uint32_t block_size, const ext2_inode_t *ino) {
    uint32_t size = ino->size;
    uint8_t *buf = (uint8_t *)kzalloc(size ? size : 1u);
    if (!buf) return NULL;
    uint8_t *blk = (uint8_t *)kzalloc(block_size);
    if (!blk) {
        kfree(buf);
        return NULL;
    }
    uint32_t done = 0;
    uint32_t ptrs_per_blk = block_size / 4u;
    for (uint32_t i = 0; i < 12 && done < size; i++) {
        read_block(loop_idx, block_size, ino->block[i], blk);
        uint32_t chunk = size - done;
        if (chunk > block_size) chunk = block_size;
        k_memcpy(buf + done, blk, chunk);
        done += chunk;
    }
    if (done < size && ino->block[12] != 0) {
        uint32_t *ind = (uint32_t *)kzalloc(block_size);
        if (ind) {
            if (read_block(loop_idx, block_size, ino->block[12], ind) >= 0) {
                for (uint32_t j = 0; j < ptrs_per_blk && done < size; j++) {
                    read_block(loop_idx, block_size, ind[j], blk);
                    uint32_t chunk = size - done;
                    if (chunk > block_size) chunk = block_size;
                    k_memcpy(buf + done, blk, chunk);
                    done += chunk;
                }
            }
            kfree(ind);
        }
    }
    if (done < size && ino->block[13] != 0) {
        uint32_t *dind = (uint32_t *)kzalloc(block_size);
        uint32_t *ind  = (uint32_t *)kzalloc(block_size);
        if (dind && ind && read_block(loop_idx, block_size, ino->block[13], dind) >= 0) {
            for (uint32_t k = 0; k < ptrs_per_blk && done < size; k++) {
                if (dind[k] == 0) continue;
                if (read_block(loop_idx, block_size, dind[k], ind) < 0) break;
                for (uint32_t j = 0; j < ptrs_per_blk && done < size; j++) {
                    read_block(loop_idx, block_size, ind[j], blk);
                    uint32_t chunk = size - done;
                    if (chunk > block_size) chunk = block_size;
                    k_memcpy(buf + done, blk, chunk);
                    done += chunk;
                }
            }
        }
        if (ind) kfree(ind);
        if (dind) kfree(dind);
    }
    kfree(blk);
    return buf;
}

static uint32_t dir_lookup_ino(uint32_t dir_ino, const char *target_name) {
    ext2_inode_t dino;
    if (read_inode(-1, &g_sb, g_bgd_block, dir_ino, &dino) < 0) return 0;
    uint8_t *data = read_inode_data(-1, g_block_size, &dino);
    if (!data) return 0;
    uint32_t found = 0;
    uint32_t off = 0;
    while (off + sizeof(ext2_dirent_t) <= dino.size) {
        const ext2_dirent_t *de = (const ext2_dirent_t *)(data + off);
        if (de->rec_len == 0) break;
        if (de->inode != 0 && de->name_len > 0) {
            char name[VFS_NAME_MAX];
            uint32_t nlen = de->name_len;
            if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
            k_memcpy(name, de->name, nlen);
            name[nlen] = '\0';
            if (k_strcmp(name, target_name) == 0) {
                found = de->inode;
                break;
            }
        }
        off += de->rec_len;
    }
    kfree(data);
    return found;
}

static bool dir_add_entry_ata(uint32_t dir_ino, uint32_t child_ino, const char *name, uint8_t file_type) {
    ext2_inode_t dino;
    if (read_inode(-1, &g_sb, g_bgd_block, dir_ino, &dino) < 0) return false;
    uint8_t *data = read_inode_data(-1, g_block_size, &dino);
    if (!data) return false;
    uint8_t nlen = (uint8_t)k_strlen(name);
    uint16_t needed = (uint16_t)((8u + nlen + 3u) & ~3u);
    uint32_t off = 0;
    bool inserted = false;
    while (off + sizeof(ext2_dirent_t) <= dino.size) {
        ext2_dirent_t *de = (ext2_dirent_t *)(data + off);
        if (de->rec_len == 0) break;
        uint16_t actual = (de->inode == 0) ? 0u : (uint16_t)((8u + de->name_len + 3u) & ~3u);
        uint16_t slack = (uint16_t)(de->rec_len - actual);
        if (slack >= needed) {
            if (de->inode == 0) {
                de->inode = child_ino;
                de->name_len = nlen;
                de->file_type = file_type;
                k_memcpy(de->name, name, nlen);
            } else {
                uint16_t old_rec = de->rec_len;
                de->rec_len = actual;
                ext2_dirent_t *nde = (ext2_dirent_t *)(data + off + actual);
                nde->inode = child_ino;
                nde->rec_len = (uint16_t)(old_rec - actual);
                nde->name_len = nlen;
                nde->file_type = file_type;
                k_memcpy(nde->name, name, nlen);
            }
            inserted = true;
            break;
        }
        off += de->rec_len;
    }
    if (inserted) {
        uint32_t num_blks = (dino.size + g_block_size - 1u) / g_block_size;
        for (uint32_t i = 0; i < num_blks && i < 12; i++) {
            if (dino.block[i])
                write_block_ata(dino.block[i], data + i * g_block_size);
        }
    } else {
        /* Append a brand-new directory block if existing blocks are full */
        uint32_t slot = dino.size / g_block_size;
        if (slot < 12) {
            uint32_t nblk = alloc_block_ata();
            if (nblk) {
                uint8_t *blk = (uint8_t *)kzalloc(g_block_size);
                if (blk) {
                    ext2_dirent_t *nde = (ext2_dirent_t *)blk;
                    nde->inode = child_ino;
                    nde->rec_len = (uint16_t)g_block_size;
                    nde->name_len = nlen;
                    nde->file_type = file_type;
                    k_memcpy(nde->name, name, nlen);
                    write_block_ata(nblk, blk);
                    kfree(blk);
                    dino.block[slot] = nblk;
                    dino.size += g_block_size;
                    dino.blocks += (g_block_size / 512u);
                    write_inode_ata(dir_ino, &dino);
                    inserted = true;
                }
            }
        }
    }
    kfree(data);
    return inserted;
}

static void populate_dir(vfs_node_t *parent, int loop_idx, const ext2_sb_t *sb,
                         uint32_t bgd_block, uint32_t dir_ino, int depth) {
    if (depth > 8) return;
    ext2_inode_t ino;
    if (read_inode(loop_idx, sb, bgd_block, dir_ino, &ino) < 0) return;
    uint32_t block_size = 1024u << sb->log_block_size;
    uint8_t *data = read_inode_data(loop_idx, block_size, &ino);
    if (!data) return;
    uint32_t off = 0;
    while (off + sizeof(ext2_dirent_t) <= ino.size) {
        const ext2_dirent_t *de = (const ext2_dirent_t *)(data + off);
        if (de->rec_len == 0) break;
        if (de->inode != 0 && de->name_len > 0) {
            char name[VFS_NAME_MAX];
            uint32_t nlen = de->name_len;
            if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
            k_memcpy(name, de->name, nlen);
            name[nlen] = '\0';
            if (k_strcmp(name, ".") != 0 && k_strcmp(name, "..") != 0 &&
                k_strcmp(name, "lost+found") != 0) {
                uint8_t ft = de->file_type;
                ext2_inode_t child_ino;
                bool have_ino = (read_inode(loop_idx, sb, bgd_block, de->inode, &child_ino) == 0);
                if (ft == 0 && have_ino) {
                    uint16_t fmt = child_ino.mode & 0xF000u;
                    if (fmt == 0x4000u) ft = 2;
                    else if (fmt == 0x8000u) ft = 1;
                }
                if (ft == 2) {
                    vfs_node_t *sub = vfs_resolve(parent, name);
                    if (!sub) sub = vfs_mkdir(parent, name);
                    if (sub) populate_dir(sub, loop_idx, sb, bgd_block, de->inode, depth + 1);
                } else if (ft == 1 && have_ino) {
                    vfs_node_t *fn = vfs_open(parent, name, O_CREAT | O_WRONLY);
                    if (fn && child_ino.size > 0) {
                        uint8_t *cdata = read_inode_data(loop_idx, block_size, &child_ino);
                        if (cdata) {
                            vfs_write(fn, 0, cdata, child_ino.size);
                            kfree(cdata);
                        }
                    }
                }
            }
        }
        off += de->rec_len;
    }
    kfree(data);
}

static uint32_t ensure_dir_ino_ata(vfs_node_t *dir) {
    if (!dir || dir == vfs_root()) return 2u;
    uint32_t p_ino = ensure_dir_ino_ata(dir->parent);
    if (p_ino == 0) return 0;
    uint32_t ino = dir_lookup_ino(p_ino, dir->name);
    if (ino != 0) return ino;
    ino = alloc_inode_ata(true);
    if (!ino) return 0;
    uint32_t blk = alloc_block_ata();
    if (!blk) { free_inode_ata(ino, true); return 0; }
    uint8_t *buf = (uint8_t *)kzalloc(g_block_size);
    if (!buf) return 0;
    ext2_dirent_t *dot = (ext2_dirent_t *)buf;
    dot->inode = ino;
    dot->rec_len = 12;
    dot->name_len = 1;
    dot->file_type = 2;
    dot->name[0] = '.';
    ext2_dirent_t *dotdot = (ext2_dirent_t *)(buf + 12);
    dotdot->inode = p_ino;
    dotdot->rec_len = (uint16_t)(g_block_size - 12u);
    dotdot->name_len = 2;
    dotdot->file_type = 2;
    dotdot->name[0] = '.';
    dotdot->name[1] = '.';
    write_block_ata(blk, buf);
    kfree(buf);
    ext2_inode_t dino;
    k_memset(&dino, 0, sizeof(dino));
    dino.mode = 0x41EDu; /* S_IFDIR | 0755 */
    dino.size = g_block_size;
    dino.links_count = 2;
    dino.blocks = g_block_size / 512u;
    dino.block[0] = blk;
    write_inode_ata(ino, &dino);
    dir_add_entry_ata(p_ino, ino, dir->name, 2);
    ext2_inode_t pino;
    if (read_inode(-1, &g_sb, g_bgd_block, p_ino, &pino) == 0) {
        pino.links_count++;
        write_inode_ata(p_ino, &pino);
    }
    return ino;
}

void ext2_sync_node(vfs_node_t *node) {
    if (!g_ata_mounted || g_populating || !node || node == vfs_root())
        return;
    /* Skip /dev virtual device files */
    char path[VFS_PATH_MAX];
    vfs_get_path(node, path, sizeof(path));
    if (k_strncmp(path, "/dev", 4) == 0 && (path[4] == '\0' || path[4] == '/'))
        return;
    if (node->type == VFS_DIR) {
        (void)ensure_dir_ino_ata(node);
        return;
    }
    if (node->type != VFS_FILE)
        return;
    uint32_t p_ino = ensure_dir_ino_ata(node->parent);
    if (p_ino == 0) return;
    uint32_t ino = dir_lookup_ino(p_ino, node->name);
    ext2_inode_t fino;
    if (ino == 0) {
        ino = alloc_inode_ata(false);
        if (ino == 0) return;
        k_memset(&fino, 0, sizeof(fino));
        fino.mode = 0x81EDu; /* S_IFREG | 0755 */
        fino.links_count = 1;
        if (!dir_add_entry_ata(p_ino, ino, node->name, 1)) {
            free_inode_ata(ino, false);
            return;
        }
    } else {
        if (read_inode(-1, &g_sb, g_bgd_block, ino, &fino) < 0)
            return;
        free_inode_blocks_ata(&fino);
    }
    uint32_t size = node->size;
    uint32_t ptrs = g_block_size / 4u;
    uint32_t *ind = NULL;
    uint32_t sec_cnt = 0;
    uint8_t *blk_buf = (uint8_t *)kzalloc(g_block_size);
    if (!blk_buf) return;
    uint32_t done = 0;
    uint32_t bidx = 0;
    while (done < size) {
        uint32_t bno = alloc_block_ata();
        if (bno == 0) break;
        k_memset(blk_buf, 0, g_block_size);
        uint32_t chunk = size - done;
        if (chunk > g_block_size) chunk = g_block_size;
        if (node->data)
            k_memcpy(blk_buf, node->data + done, chunk);
        write_block_ata(bno, blk_buf);
        if (bidx < 12) {
            fino.block[bidx] = bno;
        } else if (bidx < 12 + ptrs) {
            if (!ind) {
                fino.block[12] = alloc_block_ata();
                if (!fino.block[12]) break;
                sec_cnt += (g_block_size / 512u);
                ind = (uint32_t *)kzalloc(g_block_size);
                if (!ind) break;
            }
            ind[bidx - 12] = bno;
        } else {
            break;
        }
        sec_cnt += (g_block_size / 512u);
        done += chunk;
        bidx++;
    }
    if (ind && fino.block[12]) {
        write_block_ata(fino.block[12], ind);
        kfree(ind);
    }
    kfree(blk_buf);
    fino.size = done;
    fino.blocks = sec_cnt;
    write_inode_ata(ino, &fino);
}

void ext2_sync_unlink(vfs_node_t *parent, const char *name) {
    if (!g_ata_mounted || g_populating || !parent || !name)
        return;
    uint32_t p_ino = ensure_dir_ino_ata(parent);
    if (p_ino == 0) return;
    ext2_inode_t dino;
    if (read_inode(-1, &g_sb, g_bgd_block, p_ino, &dino) < 0) return;
    uint8_t *data = read_inode_data(-1, g_block_size, &dino);
    if (!data) return;
    uint32_t off = 0;
    ext2_dirent_t *prev = NULL;
    uint32_t target_ino = 0;
    while (off + sizeof(ext2_dirent_t) <= dino.size) {
        ext2_dirent_t *de = (ext2_dirent_t *)(data + off);
        if (de->rec_len == 0) break;
        if (de->inode != 0 && de->name_len > 0) {
            char cur[VFS_NAME_MAX];
            uint32_t nlen = de->name_len;
            if (nlen >= sizeof(cur)) nlen = sizeof(cur) - 1u;
            k_memcpy(cur, de->name, nlen);
            cur[nlen] = '\0';
            if (k_strcmp(cur, name) == 0) {
                target_ino = de->inode;
                if (prev && (off / g_block_size) == (((uint8_t *)prev - data) / g_block_size)) {
                    prev->rec_len = (uint16_t)(prev->rec_len + de->rec_len);
                } else {
                    de->inode = 0;
                }
                break;
            }
        }
        prev = de;
        off += de->rec_len;
    }
    if (target_ino != 0) {
        uint32_t num_blks = (dino.size + g_block_size - 1u) / g_block_size;
        for (uint32_t i = 0; i < num_blks && i < 12; i++) {
            if (dino.block[i])
                write_block_ata(dino.block[i], data + i * g_block_size);
        }
        ext2_inode_t tino;
        if (read_inode(-1, &g_sb, g_bgd_block, target_ino, &tino) == 0) {
            bool is_dir = ((tino.mode & 0xF000u) == 0x4000u);
            free_inode_blocks_ata(&tino);
            tino.size = 0;
            tino.links_count = 0;
            write_inode_ata(target_ino, &tino);
            free_inode_ata(target_ino, is_dir);
        }
    }
    kfree(data);
}

bool ext2_mount_loop(vfs_node_t *root, int loop_idx, const char *mount_path) {
    if (!root || !mount_path) return false;
    ext2_sb_t sb;
    if (dev_loop_read(loop_idx, 1024u, &sb, sizeof(sb)) < (int)sizeof(sb))
        return false;
    if (sb.magic != EXT2_SUPER_MAGIC)
        return false;
    uint32_t block_size = 1024u << sb.log_block_size;
    uint32_t bgd_block  = (block_size == 1024u) ? 2u : 1u;
    vfs_node_t *mnt = vfs_mkdir(root, mount_path);
    if (!mnt) return false;
    populate_dir(mnt, loop_idx, &sb, bgd_block, 2u, 0);
    return true;
}

bool ext2_mount_ata_root(vfs_node_t *root) {
    if (!root || !ata_pio_init()) return false;
    if (ata_pio_read_bytes(1024u, &g_sb, sizeof(g_sb)) < (int)sizeof(g_sb))
        return false;
    if (g_sb.magic != EXT2_SUPER_MAGIC)
        return false;
    g_block_size  = 1024u << g_sb.log_block_size;
    g_bgd_block   = (g_block_size == 1024u) ? 2u : 1u;
    g_ata_mounted = true;
    g_populating  = true;
    populate_dir(root, -1, &g_sb, g_bgd_block, 2u, 0);
    g_populating  = false;
    return true;
}
