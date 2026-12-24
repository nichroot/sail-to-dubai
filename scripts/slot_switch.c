#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#define LBA 4096U
#define BIT_ACTIVE (1ULL << 50)
#define MASK_PRIO  (3ULL << 48)
#define MASK_TRIES (7ULL << 51)
#define BIT_SUCC   (1ULL << 54)

static uint32_t crc32_tbl[256];
static void crc32_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++)
            c = (c & 1) ? (0xedb88320U ^ (c >> 1)) : (c >> 1);
        crc32_tbl[i] = c;
    }
}
static uint32_t crc32_calc(const uint8_t *buf, size_t len) {
    uint32_t c = 0xffffffffU;
    for (size_t i = 0; i < len; i++)
        c = crc32_tbl[(c ^ buf[i]) & 0xff] ^ (c >> 8);
    return ~c;
}

static uint32_t g32(const uint8_t *p) { return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static uint64_t g64(const uint8_t *p) { return (uint64_t)g32(p)|((uint64_t)g32(p+4)<<32); }
static void p32(uint8_t *p, uint32_t v) { p[0]=v&0xff; p[1]=(v>>8)&0xff; p[2]=(v>>16)&0xff; p[3]=(v>>24)&0xff; }
static void p64(uint8_t *p, uint64_t v) { p32(p, (uint32_t)v); p32(p+4, (uint32_t)(v>>32)); }

static void utf16_name(const uint8_t *ent, char *out, size_t outsz) {
    size_t j = 0;
    for (size_t i = 56; i < 128 && j + 1 < outsz; i += 2) {
        if (ent[i] == 0 && ent[i+1] == 0) break;
        out[j++] = ent[i];
    }
    out[j] = '\0';
}

static int pread_full(int fd, void *buf, size_t n, off_t off) {
    uint8_t *p = buf;
    while (n > 0) {
        ssize_t r = pread(fd, p, n, off);
        if (r <= 0) return -1;
        p += r; off += r; n -= (size_t)r;
    }
    return 0;
}
static int pwrite_full(int fd, const void *buf, size_t n, off_t off) {
    const uint8_t *p = buf;
    while (n > 0) {
        ssize_t r = pwrite(fd, p, n, off);
        if (r <= 0) return -1;
        p += r; off += r; n -= (size_t)r;
    }
    return 0;
}

static int verify_and_update_lun(const char *dev, const char *suffix, int make_active, int dry_run) {
    int fd = open(dev, dry_run ? O_RDONLY : O_RDWR);
    if (fd < 0) { perror(dev); return -1; }

    uint8_t phdr[LBA], bhdr[LBA], pe[LBA], bpe[LBA];
    if (pread_full(fd, phdr, LBA, (off_t)1 * LBA) < 0) { close(fd); return -1; }
    if (memcmp(phdr, "EFI PART", 8) != 0) { fprintf(stderr, "%s: bad primary GPT\n", dev); close(fd); return -1; }

    uint32_t hsz = g32(phdr + 12);
    uint64_t bak_lba = g64(phdr + 32);
    uint64_t pe_lba = g64(phdr + 72);
    uint32_t npe = g32(phdr + 80);
    uint32_t pesz = g32(phdr + 84);
    uint32_t orig_pe_crc = g32(phdr + 88);
    uint32_t orig_ph_crc = g32(phdr + 16);

    if (hsz != 92 || pesz != 128 || npe * pesz > LBA) {
        fprintf(stderr, "%s: unexpected GPT layout hsz=%u npe=%u pesz=%u\n", dev, hsz, npe, pesz);
        close(fd); return -1;
    }

    uint8_t tmp[92];
    memcpy(tmp, phdr, 92); p32(tmp + 16, 0);
    if (crc32_calc(tmp, 92) != orig_ph_crc) {
        fprintf(stderr, "%s: primary GPT header CRC mismatch!\n", dev);
        close(fd); return -1;
    }
    if (pread_full(fd, pe, LBA, (off_t)pe_lba * LBA) < 0) { close(fd); return -1; }
    if (crc32_calc(pe, (size_t)npe * pesz) != orig_pe_crc) {
        fprintf(stderr, "%s: primary GPT entry CRC mismatch!\n", dev);
        close(fd); return -1;
    }

    if (pread_full(fd, bhdr, LBA, (off_t)bak_lba * LBA) < 0) { close(fd); return -1; }
    if (memcmp(bhdr, "EFI PART", 8) != 0) { fprintf(stderr, "%s: bad backup GPT\n", dev); close(fd); return -1; }
    uint64_t bpe_lba = g64(bhdr + 72);
    if (pread_full(fd, bpe, LBA, (off_t)bpe_lba * LBA) < 0) { close(fd); return -1; }
    if (memcmp(pe, bpe, (size_t)npe * pesz) != 0) {
        fprintf(stderr, "%s: primary and backup entries differ!\n", dev);
        close(fd); return -1;
    }

    int changed = 0;
    size_t slen = strlen(suffix);
    for (uint32_t i = 0; i < npe; i++) {
        uint8_t *e = pe + i * pesz;
        char name[64];
        utf16_name(e, name, sizeof(name));
        size_t nl = strlen(name);
        if (nl < slen || strcmp(name + nl - slen, suffix) != 0) continue;

        uint64_t attrs = g64(e + 48);
        if (dry_run) {
            if (!strncmp(name, "boot_", 5))
                printf("%s %s: active=%llu prio=%llu tries=%llu succ=%llu\n",
                       dev, name,
                       (unsigned long long)((attrs >> 50) & 1),
                       (unsigned long long)((attrs >> 48) & 3),
                       (unsigned long long)((attrs >> 51) & 7),
                       (unsigned long long)((attrs >> 54) & 1));
            continue;
        }
        uint64_t nattrs = attrs;
        if (make_active) nattrs |= BIT_ACTIVE;
        else             nattrs &= ~BIT_ACTIVE;

        if (!strncmp(name, "boot_", 5)) {
            nattrs &= ~MASK_PRIO;
            nattrs |= (make_active ? 3ULL : 2ULL) << 48;
            if (make_active) {
                nattrs &= ~MASK_TRIES;
                nattrs |= (6ULL << 51) | BIT_SUCC;
            }
        }
        if (nattrs != attrs) {
            p64(e + 48, nattrs);
            changed++;
        }
    }

    if (dry_run || changed == 0) { close(fd); return 0; }

    uint32_t new_pe_crc = crc32_calc(pe, (size_t)npe * pesz);
    p32(phdr + 88, new_pe_crc); p32(phdr + 16, 0);
    p32(phdr + 16, crc32_calc(phdr, 92));

    p32(bhdr + 88, new_pe_crc); p32(bhdr + 16, 0);
    p32(bhdr + 16, crc32_calc(bhdr, 92));

    if (pwrite_full(fd, pe, LBA, (off_t)pe_lba * LBA) < 0 ||
        pwrite_full(fd, phdr, LBA, (off_t)1 * LBA) < 0 ||
        pwrite_full(fd, pe, LBA, (off_t)bpe_lba * LBA) < 0 ||
        pwrite_full(fd, bhdr, LBA, (off_t)bak_lba * LBA) < 0 ||
        fsync(fd) < 0) {
        perror("write/fsync");
        close(fd);
        return -1;
    }
    close(fd);
    printf("%s: updated %d '%s' entries (active=%d)\n", dev, changed, suffix, make_active);
    return 0;
}

int main(int argc, char **argv) {
    crc32_init();
    const char *cmd = (argc > 1) ? argv[1] : "status";
    if (!strcmp(cmd, "status")) {
        if (verify_and_update_lun("/dev/sdd", "_a", 0, 1) < 0) return 1;
        if (verify_and_update_lun("/dev/sdf", "_b", 0, 1) < 0) return 1;
        return 0;
    }
    if (!strcmp(cmd, "a")) {
        if (verify_and_update_lun("/dev/sdd", "_a", 1, 0) < 0) return 1;
        if (verify_and_update_lun("/dev/sdf", "_b", 0, 0) < 0) return 1;
        sync();
        printf("Switched active slot to A (Sailfish OS).\n");
        return 0;
    }
    if (!strcmp(cmd, "b")) {
        if (verify_and_update_lun("/dev/sdf", "_b", 1, 0) < 0) return 1;
        if (verify_and_update_lun("/dev/sdd", "_a", 0, 0) < 0) return 1;
        sync();
        printf("Switched active slot to B (Infinity X 4.2).\n");
        return 0;
    }
    fprintf(stderr, "usage: %s [status|a|b]\n", argv[0]);
    return 2;
}
