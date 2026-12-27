#include "ata_pio.h"
#include "kernel.h"
#include "string.h"

#define ATA_IO_BASE   0x1F0
#define ATA_CTRL_BASE 0x3F6

#define ATA_REG_DATA       (ATA_IO_BASE + 0)
#define ATA_REG_SECCOUNT0  (ATA_IO_BASE + 2)
#define ATA_REG_LBA0       (ATA_IO_BASE + 3)
#define ATA_REG_LBA1       (ATA_IO_BASE + 4)
#define ATA_REG_LBA2       (ATA_IO_BASE + 5)
#define ATA_REG_HDDEVSEL   (ATA_IO_BASE + 6)
#define ATA_REG_COMMAND    (ATA_IO_BASE + 7)
#define ATA_REG_STATUS     (ATA_IO_BASE + 7)

#define ATA_SR_BSY  0x80
#define ATA_SR_DRQ  0x08
#define ATA_SR_ERR  0x01
#define ATA_CMD_READ_PIO    0x20
#define ATA_CMD_WRITE_PIO   0x30
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_CMD_IDENTIFY    0xEC

static bool ata_present = false;
static uint32_t part_lba_start = 0;

static inline uint16_t inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void outw(uint16_t port, uint16_t val) {
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline void ata_delay_400ns(void) {
    (void)inb(ATA_CTRL_BASE);
    (void)inb(ATA_CTRL_BASE);
    (void)inb(ATA_CTRL_BASE);
    (void)inb(ATA_CTRL_BASE);
}

static bool ata_wait_not_bsy(void) {
    int timeout = 1000000;
    while ((inb(ATA_REG_STATUS) & ATA_SR_BSY) && --timeout > 0)
        ;
    return timeout > 0;
}

static bool ata_wait_drq(void) {
    ata_delay_400ns();
    int timeout = 1000000;
    while (--timeout > 0) {
        uint8_t st = inb(ATA_REG_STATUS);
        if (st & ATA_SR_ERR) return false;
        if (!(st & ATA_SR_BSY) && (st & ATA_SR_DRQ)) return true;
    }
    return false;
}

static bool ata_read_sector28(uint32_t lba, void *out512) {
    if (!ata_wait_not_bsy()) return false;

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay_400ns();
    outb(ATA_REG_SECCOUNT0, 1);
    outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_REG_COMMAND, ATA_CMD_READ_PIO);

    if (!ata_wait_drq()) return false;

    uint16_t *w = (uint16_t *)out512;
    for (int i = 0; i < 256; i++)
        w[i] = inw(ATA_REG_DATA);

    ata_delay_400ns();
    return true;
}

static bool ata_write_sector28(uint32_t lba, const void *in512) {
    if (!ata_wait_not_bsy()) return false;

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay_400ns();
    outb(ATA_REG_SECCOUNT0, 1);
    outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

    if (!ata_wait_drq()) return false;

    const uint16_t *w = (const uint16_t *)in512;
    for (int i = 0; i < 256; i++) {
        outw(ATA_REG_DATA, w[i]);
        __asm__ volatile ("nop; nop; nop");
    }

    outb(ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_wait_not_bsy();
    ata_delay_400ns();
    return true;
}

bool ata_pio_init(void) {
    if (inb(ATA_REG_STATUS) == 0xFF)
        return false;

    outb(ATA_REG_HDDEVSEL, 0xA0);
    ata_delay_400ns();
    outb(ATA_REG_SECCOUNT0, 0);
    outb(ATA_REG_LBA0, 0);
    outb(ATA_REG_LBA1, 0);
    outb(ATA_REG_LBA2, 0);
    outb(ATA_REG_COMMAND, ATA_CMD_IDENTIFY);

    uint8_t st = inb(ATA_REG_STATUS);
    if (st == 0 || !ata_wait_drq())
        return false;

    for (int i = 0; i < 256; i++)
        (void)inw(ATA_REG_DATA);

    ata_present = true;

    uint8_t mbr[512];
    if (ata_read_sector28(0, mbr) && mbr[510] == 0x55 && mbr[511] == 0xAA) {
        uint8_t ptype = mbr[446 + 4];
        uint32_t lba = *(uint32_t *)(mbr + 446 + 8);
        if (ptype != 0 && lba > 0)
            part_lba_start = lba;
    }
    return true;
}

int ata_pio_read_bytes(uint64_t byte_offset, void *buf, size_t len) {
    if (!ata_present || !buf) return -1;
    uint8_t *dst = (uint8_t *)buf;
    uint8_t sec[512];
    size_t done = 0;

    while (done < len) {
        uint64_t pos = byte_offset + done;
        uint32_t lba = part_lba_start + (uint32_t)(pos / 512u);
        uint32_t off = (uint32_t)(pos % 512u);
        size_t chunk = 512u - off;
        if (chunk > len - done) chunk = len - done;

        if (!ata_read_sector28(lba, sec))
            return -1;

        k_memcpy(dst + done, sec + off, chunk);
        done += chunk;
    }
    return (int)done;
}

int ata_pio_write_bytes(uint64_t byte_offset, const void *buf, size_t len) {
    if (!ata_present || !buf) return -1;
    const uint8_t *src = (const uint8_t *)buf;
    uint8_t sec[512];
    size_t done = 0;

    while (done < len) {
        uint64_t pos = byte_offset + done;
        uint32_t lba = part_lba_start + (uint32_t)(pos / 512u);
        uint32_t off = (uint32_t)(pos % 512u);
        size_t chunk = 512u - off;
        if (chunk > len - done) chunk = len - done;

        if (off != 0 || chunk != 512u) {
            if (!ata_read_sector28(lba, sec))
                return -1;
        }
        k_memcpy(sec + off, src + done, chunk);
        if (!ata_write_sector28(lba, sec))
            return -1;

        done += chunk;
    }
    return (int)done;
}
