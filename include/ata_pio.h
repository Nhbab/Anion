#ifndef ANION_ATA_PIO_H
#define ANION_ATA_PIO_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

bool ata_pio_init(void);
int  ata_pio_read_bytes(uint64_t byte_offset, void *buf, size_t len);
int  ata_pio_write_bytes(uint64_t byte_offset, const void *buf, size_t len);

#endif
