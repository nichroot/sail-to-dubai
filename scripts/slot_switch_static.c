/*
 * Freestanding static aarch64 A/B slot switcher (zero libc dependency).
 * Works on Android (/dev/block/sdd, /dev/block/sdf) and Sailfish/Linux (/dev/sdd, /dev/sdf).
 *
 * Verifies primary & backup GPT headers, entry arrays, and CRC32 before writing.
 * Only toggles GPT attribute bits (active=50, prio=48..49, tries=51..53, succ=54).
 */
typedef unsigned char uint8_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
typedef long ssize_t;
typedef long off_t;
typedef unsigned long size_t;

#define LBA 4096U
#define AT_FDCWD (-100)
#define O_RDONLY 0
#define O_RDWR   2

#define BIT_ACTIVE (1ULL << 50)
#define MASK_PRIO  (3ULL << 48)
#define MASK_TRIES (7ULL << 51)
#define BIT_SUCC   (1ULL << 54)

/* aarch64 Linux syscall numbers */
#define SYS_openat     56
#define SYS_close      57
#define SYS_write      64
#define SYS_pread64    67
#define SYS_pwrite64   68
#define SYS_sync       81
#define SYS_fsync      82
#define SYS_exit_group 94

static long sys1(long n, long a) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}
static long sys3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static long sys4(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

static int s_open(const char *p, int flags) {
    return (int)sys4(SYS_openat, AT_FDCWD, (long)p, flags, 0);
}
static int s_close(int fd) { return (int)sys1(SYS_close, fd); }
static ssize_t s_pread(int fd, void *buf, size_t n, off_t off) {
    return (ssize_t)sys4(SYS_pread64, fd, (long)buf, (long)n, (long)off);
}
static ssize_t s_pwrite(int fd, const void *buf, size_t n, off_t off) {
    return (ssize_t)sys4(SYS_pwrite64, fd, (long)buf, (long)n, (long)off);
}
static int s_fsync(int fd) { return (int)sys1(SYS_fsync, fd); }
static void s_sync(void) { sys1(SYS_sync, 0); }
static void s_exit(int code) {
    sys1(SYS_exit_group, code);
    for (;;) {}
}

static size_t s_len(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
static int s_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}
static int s_starts(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}
static int s_ends(const char *s, const char *suf) {
    size_t sl = s_len(s), fl = s_len(suf);
    if (sl < fl) return 0;
    return s_eq(s + sl - fl, suf);
}
static void s_out(int fd, const char *s) {
    size_t n = s_len(s);
    while (n > 0) {
        ssize_t w = (ssize_t)sys3(SYS_write, fd, (long)s, (long)n);
        if (w <= 0) break;
        s += w; n -= (size_t)w;
    }
}
static void s_out_u64(int fd, uint64_t v) {
    char buf[24];
    int i = 0;
    if (v == 0) { s_out(fd, "0"); return; }
    while (v > 0) { buf[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) {
        char c = buf[--i];
        sys3(SYS_write, fd, (long)&c, 1);
    }
}

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    while (n--) {
        if (*x != *y) return (int)*x - (int)*y;
        x++; y++;
    }
    return 0;
}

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
        out[j++] = (char)ent[i];
    }
    out[j] = '\0';
}

static int pread_full(int fd, void *buf, size_t n, off_t off) {
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) {
        ssize_t r = s_pread(fd, p, n, off);
        if (r <= 0) return -1;
        p += r; off += r; n -= (size_t)r;
    }
    return 0;
}
static int pwrite_full(int fd, const void *buf, size_t n, off_t off) {
    const uint8_t *p = (const uint8_t *)buf;
    while (n > 0) {
        ssize_t r = s_pwrite(fd, p, n, off);
        if (r <= 0) return -1;
        p += r; off += r; n -= (size_t)r;
    }
    return 0;
}

static int open_lun(const char *p1, const char *p2, int flags, const char **chosen) {
    int fd = s_open(p1, flags);
    if (fd >= 0) { *chosen = p1; return fd; }
    fd = s_open(p2, flags);
    if (fd >= 0) { *chosen = p2; return fd; }
    return -1;
}

static int verify_and_update_lun(const char *p1, const char *p2, const char *suffix, int make_active, int dry_run) {
    const char *dev = p1;
    int fd = open_lun(p1, p2, dry_run ? O_RDONLY : O_RDWR, &dev);
    if (fd < 0) {
        s_out(2, "error: cannot open "); s_out(2, p1); s_out(2, " or "); s_out(2, p2); s_out(2, "\n");
        return -1;
    }

    uint8_t phdr[LBA], bhdr[LBA], pe[LBA], bpe[LBA];
    if (pread_full(fd, phdr, LBA, (off_t)1 * LBA) < 0) { s_close(fd); return -1; }
    if (memcmp(phdr, "EFI PART", 8) != 0) { s_out(2, dev); s_out(2, ": bad primary GPT\n"); s_close(fd); return -1; }

    uint32_t hsz = g32(phdr + 12);
    uint64_t bak_lba = g64(phdr + 32);
    uint64_t pe_lba = g64(phdr + 72);
    uint32_t npe = g32(phdr + 80);
    uint32_t pesz = g32(phdr + 84);
    uint32_t orig_pe_crc = g32(phdr + 88);
    uint32_t orig_ph_crc = g32(phdr + 16);

    if (hsz != 92 || pesz != 128 || npe * pesz > LBA) {
        s_out(2, dev); s_out(2, ": unexpected GPT layout\n"); s_close(fd); return -1;
    }

    uint8_t tmp[92];
    memcpy(tmp, phdr, 92); p32(tmp + 16, 0);
    if (crc32_calc(tmp, 92) != orig_ph_crc) {
        s_out(2, dev); s_out(2, ": primary GPT header CRC mismatch!\n"); s_close(fd); return -1;
    }
    if (pread_full(fd, pe, LBA, (off_t)pe_lba * LBA) < 0) { s_close(fd); return -1; }
    if (crc32_calc(pe, (size_t)npe * pesz) != orig_pe_crc) {
        s_out(2, dev); s_out(2, ": primary GPT entry CRC mismatch!\n"); s_close(fd); return -1;
    }

    if (pread_full(fd, bhdr, LBA, (off_t)bak_lba * LBA) < 0) { s_close(fd); return -1; }
    if (memcmp(bhdr, "EFI PART", 8) != 0) { s_out(2, dev); s_out(2, ": bad backup GPT\n"); s_close(fd); return -1; }
    uint64_t bpe_lba = g64(bhdr + 72);
    if (pread_full(fd, bpe, LBA, (off_t)bpe_lba * LBA) < 0) { s_close(fd); return -1; }
    if (memcmp(pe, bpe, (size_t)npe * pesz) != 0) {
        s_out(2, dev); s_out(2, ": primary and backup entries differ!\n"); s_close(fd); return -1;
    }

    int changed = 0;
    for (uint32_t i = 0; i < npe; i++) {
        uint8_t *e = pe + i * pesz;
        char name[64];
        utf16_name(e, name, sizeof(name));
        if (!s_ends(name, suffix)) continue;

        uint64_t attrs = g64(e + 48);
        if (dry_run) {
            if (s_starts(name, "boot_")) {
                s_out(1, dev); s_out(1, " "); s_out(1, name);
                s_out(1, ": active="); s_out_u64(1, (attrs >> 50) & 1);
                s_out(1, " prio=");    s_out_u64(1, (attrs >> 48) & 3);
                s_out(1, " tries=");   s_out_u64(1, (attrs >> 51) & 7);
                s_out(1, " succ=");    s_out_u64(1, (attrs >> 54) & 1);
                s_out(1, "\n");
            }
            continue;
        }
        uint64_t nattrs = attrs;
        if (make_active) nattrs |= BIT_ACTIVE;
        else             nattrs &= ~BIT_ACTIVE;

        if (s_starts(name, "boot_")) {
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

    if (dry_run || changed == 0) { s_close(fd); return 0; }

    uint32_t new_pe_crc = crc32_calc(pe, (size_t)npe * pesz);
    p32(phdr + 88, new_pe_crc); p32(phdr + 16, 0);
    p32(phdr + 16, crc32_calc(phdr, 92));

    p32(bhdr + 88, new_pe_crc); p32(bhdr + 16, 0);
    p32(bhdr + 16, crc32_calc(bhdr, 92));

    if (pwrite_full(fd, pe, LBA, (off_t)pe_lba * LBA) < 0 ||
        pwrite_full(fd, phdr, LBA, (off_t)1 * LBA) < 0 ||
        pwrite_full(fd, pe, LBA, (off_t)bpe_lba * LBA) < 0 ||
        pwrite_full(fd, bhdr, LBA, (off_t)bak_lba * LBA) < 0 ||
        s_fsync(fd) < 0) {
        s_out(2, dev); s_out(2, ": write/fsync failed!\n");
        s_close(fd);
        return -1;
    }
    s_close(fd);
    s_out(1, dev); s_out(1, ": updated "); s_out_u64(1, (uint64_t)changed);
    s_out(1, " '"); s_out(1, suffix); s_out(1, "' entries (active=");
    s_out_u64(1, (uint64_t)make_active); s_out(1, ")\n");
    return 0;
}

__attribute__((used)) int c_main(int argc, char **argv) {
    crc32_init();
    const char *cmd = (argc > 1) ? argv[1] : "status";
    if (s_eq(cmd, "status")) {
        if (verify_and_update_lun("/dev/block/sdd", "/dev/sdd", "_a", 0, 1) < 0) return 1;
        if (verify_and_update_lun("/dev/block/sdf", "/dev/sdf", "_b", 0, 1) < 0) return 1;
        return 0;
    }
    if (s_eq(cmd, "a")) {
        if (verify_and_update_lun("/dev/block/sdd", "/dev/sdd", "_a", 1, 0) < 0) return 1;
        if (verify_and_update_lun("/dev/block/sdf", "/dev/sdf", "_b", 0, 0) < 0) return 1;
        s_sync();
        s_out(1, "Switched active slot to A (Sailfish OS).\n");
        return 0;
    }
    if (s_eq(cmd, "b")) {
        if (verify_and_update_lun("/dev/block/sdf", "/dev/sdf", "_b", 1, 0) < 0) return 1;
        if (verify_and_update_lun("/dev/block/sdd", "/dev/sdd", "_a", 0, 0) < 0) return 1;
        s_sync();
        s_out(1, "Switched active slot to B (Infinity X 4.2).\n");
        return 0;
    }
    s_out(2, "usage: slot_switch [status|a|b]\n");
    return 2;
}

__asm__(
    ".global _start\n"
    "_start:\n"
    "    ldr x0, [sp]\n"
    "    add x1, sp, #8\n"
    "    bl c_main\n"
    "    mov x8, #94\n"
    "    svc #0\n"
);
