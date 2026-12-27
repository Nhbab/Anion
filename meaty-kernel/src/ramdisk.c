#include "kernel.h"

/* ramdisk_files / ramdisk_count are generated into build/rootfs_image.c */
const struct ramdisk_file *ramdisk_lookup(const char *path) {
    for (uint32_t i = 0; i < ramdisk_count; i++)
        if (strcmp(ramdisk_files[i].path, path) == 0)
            return &ramdisk_files[i];
    return NULL;
}
