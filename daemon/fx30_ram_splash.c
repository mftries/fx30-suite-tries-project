/* Sony ILME-FX30 (Ver. 6.01) — 100% RAM-Only Custom Boot Splash Preview
 * Displays OPENGATE_BOOT.BMP (24-bit BMP up to 640x480 on SD root) or a built-in
 * "TRIES PROJECT / FX30 6.01" dark cinema splash on the LCD for ~2.2s, then restores OSD.
 * Zero writes to /usr, /setting, or NVRAM.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/mman.h>

#define RESULT_PATH              "/tmp_wbshd/readcheck_result.txt"
#define FX30_LIBOBJ_GRM_PTR_OFF  0x002ce528ULL
#define OSD_W                    640u
#define OSD_H                    480u
#define OSD_PIXELS               (OSD_W * OSD_H)
#define OSD_BYTES                (OSD_PIXELS * 2u)

static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline void dcache_clean_range(const void *ptr, size_t len) {
    uintptr_t p = (uintptr_t)ptr & ~63UL, end = (uintptr_t)ptr + len;
    while (p < end) { __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory"); p += 64UL; }
    __asm__ volatile("dsb sy" ::: "memory");
}

static int find_sd_bmp(char *out, size_t cap) {
    static const char *const dirs[] = { "/image_msa", "/image_msb", "/mnt/sd0", "/mnt/sd1", "/setting" };
    static const char *const names[] = { "OPENGATE_BOOT.BMP", "opengate_boot.bmp" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        for (size_t j = 0; j < 2; j++) {
            snprintf(out, cap, "%s/%s", dirs[i], names[j]);
            int fd = open(out, O_RDONLY);
            if (fd >= 0) { close(fd); return 1; }
        }
    }
    return 0;
}

static int load_bmp_rgba4444(const char *path, uint16_t *out_fb) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    uint8_t hdr[54];
    if (read(fd, hdr, 54) != 54) { close(fd); return -2; }
    if (hdr[0] != 'B' || hdr[1] != 'M') { close(fd); return -3; }
    uint32_t pix_off = rd32(hdr + 10);
    int32_t  sw = (int32_t)rd32(hdr + 18);
    int32_t  sh = (int32_t)rd32(hdr + 22);
    uint16_t bpp = rd16(hdr + 28);
    uint32_t comp = rd32(hdr + 30);
    if (sw <= 0 || sh == 0 || bpp != 24u || comp != 0u) { close(fd); return -4; }
    uint32_t w = (uint32_t)sw;
    int topdown = (sh < 0);
    uint32_t h = (uint32_t)(topdown ? -sh : sh);
    if (w > OSD_W || h > OSD_H) { close(fd); return -5; }

    for (uint32_t i = 0; i < OSD_PIXELS; i++) out_fb[i] = 0x000fu;
    uint32_t stride = ((w * 3u) + 3u) & ~3u;
    uint8_t row[OSD_W * 3u + 4u];
    uint32_t x0 = (OSD_W - w) / 2u, y0 = (OSD_H - h) / 2u;
    if (lseek(fd, (off_t)pix_off, SEEK_SET) < 0) { close(fd); return -6; }

    for (uint32_t r = 0; r < h; r++) {
        uint32_t got = 0;
        while (got < stride) {
            ssize_t n = read(fd, row + got, stride - got);
            if (n <= 0) { close(fd); return -7; }
            got += (uint32_t)n;
        }
        uint32_t dy = y0 + (topdown ? r : (h - 1u - r));
        uint16_t *dst = out_fb + dy * OSD_W + x0;
        for (uint32_t x = 0; x < w; x++) {
            uint16_t b4 = (uint16_t)(row[x * 3u + 0u] >> 4);
            uint16_t g4 = (uint16_t)(row[x * 3u + 1u] >> 4);
            uint16_t r4 = (uint16_t)(row[x * 3u + 2u] >> 4);
            dst[x] = (uint16_t)((r4 << 12) | (g4 << 8) | (b4 << 4) | 0x000fu);
        }
    }
    close(fd);
    return 0;
}

static const uint8_t *font5x7(char c) {
    static const struct { char ch; uint8_t r[7]; } t[] = {
        {'A',{0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}}, {'C',{0x0e,0x11,0x10,0x10,0x10,0x11,0x0e}},
        {'E',{0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f}}, {'F',{0x1f,0x10,0x10,0x1e,0x10,0x10,0x10}},
        {'I',{0x0e,0x04,0x04,0x04,0x04,0x04,0x0e}}, {'J',{0x01,0x01,0x01,0x01,0x11,0x11,0x0e}},
        {'O',{0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}}, {'P',{0x1e,0x11,0x11,0x1e,0x10,0x10,0x10}},
        {'R',{0x1e,0x11,0x11,0x1e,0x14,0x12,0x11}}, {'S',{0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e}},
        {'T',{0x1f,0x04,0x04,0x04,0x04,0x04,0x04}}, {'X',{0x11,0x11,0x0a,0x04,0x0a,0x11,0x11}},
        {'0',{0x0e,0x11,0x13,0x15,0x19,0x11,0x0e}}, {'1',{0x04,0x0c,0x04,0x04,0x04,0x04,0x0e}},
        {'3',{0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e}}, {'6',{0x06,0x08,0x10,0x1e,0x11,0x11,0x0e}},
        {'.',{0x00,0x00,0x00,0x00,0x00,0x0c,0x0c}}, {' ',{0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    };
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (t[i].ch == c) return t[i].r;
    return t[sizeof(t) / sizeof(t[0]) - 1].r;
}

static void draw_str(uint16_t *fb, const char *s, uint32_t y0, uint32_t sc, uint16_t col) {
    uint32_t len = (uint32_t)strlen(s), adv = 6u * sc;
    uint32_t tw = len ? (len * adv - sc) : 0u;
    uint32_t x0 = (tw < OSD_W) ? (OSD_W - tw) / 2u : 8u;
    for (uint32_t i = 0; i < len; i++) {
        const uint8_t *g = font5x7(s[i]);
        uint32_t cx = x0 + i * adv;
        if (cx + 5u * sc >= OSD_W) break;
        for (uint32_t ry = 0; ry < 7u; ry++)
            for (uint32_t rx = 0; rx < 5u; rx++)
                if (g[ry] & (0x10u >> rx))
                    for (uint32_t sy = 0; sy < sc; sy++)
                        for (uint32_t sx = 0; sx < sc; sx++)
                            fb[(y0 + ry * sc + sy) * OSD_W + (cx + rx * sc + sx)] = col;
    }
}

static void render_default_splash(uint16_t *fb) {
    for (uint32_t y = 0; y < OSD_H; y++) {
        uint16_t bg = (y < 64u || y >= OSD_H - 64u) ? 0x001fu : 0x012fu;
        for (uint32_t x = 0; x < OSD_W; x++) fb[y * OSD_W + x] = bg;
    }
    for (uint32_t x = 90u; x < OSD_W - 90u; x++) {
        fb[180u * OSD_W + x] = 0x3bffu;
        fb[300u * OSD_W + x] = 0x3bffu;
    }
    draw_str(fb, "TRIES PROJECT", 206u, 5u, 0xffffu);
    draw_str(fb, "FX30 6.01", 262u, 3u, 0x3bffu);
}

static int find_grm_fbs(uint64_t *op0, uint64_t *op1) {
    *op0 = 0; *op1 = 0;
    DIR *d = opendir("/proc");
    if (!d) return -1;
    int pid = -1; struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char p[64], cmd[128]; snprintf(p, sizeof(p), "/proc/%s/cmdline", de->d_name);
        int fd = open(p, O_RDONLY); if (fd < 0) continue;
        ssize_t n = read(fd, cmd, sizeof(cmd) - 1); close(fd);
        if (n > 0) { cmd[n] = 0; if (strstr(cmd, "im.elf")) { pid = atoi(de->d_name); break; } }
    }
    closedir(d);
    if (pid < 0) return -2;

    uint64_t libobj = 0;
    char mp[64], line[512]; snprintf(mp, sizeof(mp), "/proc/%d/maps", pid);
    FILE *fp = fopen(mp, "r"); if (!fp) return -3;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long long st = 0;
        if (sscanf(line, "%llx-", &st) == 1 && strstr(line, "libObj.so")) { libobj = (uint64_t)st; break; }
    }
    fclose(fp);
    if (!libobj) return -4;

    snprintf(mp, sizeof(mp), "/proc/%d/mem", pid);
    int fd_mem = open(mp, O_RDONLY);
    if (fd_mem < 0) return -5;
    uint64_t grm = 0, scr = 0, s0 = 0, s1 = 0, p0 = 0, p1 = 0;
    if (pread(fd_mem, &grm, 8, (off_t)(libobj + FX30_LIBOBJ_GRM_PTR_OFF)) == 8 && grm >= 0x10000ULL &&
        pread(fd_mem, &scr, 8, (off_t)(grm + 0x08ULL)) == 8 && scr >= 0x10000ULL) {
        if (pread(fd_mem, &s0, 8, (off_t)(scr + 0x60ULL)) == 8 && s0 >= 0x10000ULL)
            (void)pread(fd_mem, &p0, 8, (off_t)(s0 + 0x18ULL));
        if (pread(fd_mem, &s1, 8, (off_t)(scr + 0x68ULL)) == 8 && s1 >= 0x10000ULL)
            (void)pread(fd_mem, &p1, 8, (off_t)(s1 + 0x18ULL));
    }
    close(fd_mem);
    *op0 = p0; *op1 = p1;
    return (p0 >= 0x400000000ULL && p0 < 0x500000000ULL) ? 0 : -6;
}

static void paint_splash_child(void) {
    /* Wait for FX30 to exit USB mode and remount SD card (/image_msa / /image_msb) */
    usleep(1800000u);
    uint16_t *splash = (uint16_t *)malloc(OSD_BYTES);
    if (!splash) _exit(0);

    int loaded = 0;
    char bmp[160];
    for (int tries = 0; tries < 24; tries++) {
        if (find_sd_bmp(bmp, sizeof(bmp)) && load_bmp_rgba4444(bmp, splash) == 0) {
            loaded = 1;
            break;
        }
        usleep(250000u);
    }
    if (!loaded) render_default_splash(splash);

    uint64_t p0 = 0, p1 = 0;
    if (find_grm_fbs(&p0, &p1) != 0) { free(splash); _exit(0); }
    int mfd = open("/dev/mem", O_RDWR);
    if (mfd < 0) { free(splash); _exit(0); }

    uint64_t pb0 = p0 & ~0xFFFULL, po0 = p0 - pb0;
    size_t l0 = (size_t)((po0 + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
    void *m0 = mmap(NULL, l0, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb0);
    uint16_t *fb0 = (m0 != MAP_FAILED) ? (uint16_t *)((uintptr_t)m0 + (uintptr_t)po0) : NULL;

    void *m1 = MAP_FAILED; size_t l1 = 0; uint16_t *fb1 = NULL;
    if (p1 && p1 != p0 && p1 >= 0x400000000ULL && p1 < 0x500000000ULL) {
        uint64_t pb1 = p1 & ~0xFFFULL, po1 = p1 - pb1;
        l1 = (size_t)((po1 + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
        m1 = mmap(NULL, l1, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb1);
        if (m1 != MAP_FAILED) fb1 = (uint16_t *)((uintptr_t)m1 + (uintptr_t)po1);
    }

    uint16_t *sv0 = (uint16_t *)malloc(OSD_BYTES);
    uint16_t *sv1 = (uint16_t *)malloc(OSD_BYTES);
    if (sv0 && sv1 && (fb0 || fb1)) {
        if (fb0) memcpy(sv0, fb0, OSD_BYTES);
        if (fb1) memcpy(sv1, fb1, OSD_BYTES);
        for (int t = 0; t < 500; t++) {
            if (fb0) { memcpy(fb0, splash, OSD_BYTES); dcache_clean_range(fb0, OSD_BYTES); }
            if (fb1) { memcpy(fb1, splash, OSD_BYTES); dcache_clean_range(fb1, OSD_BYTES); }
            usleep(4500u);
        }
        if (fb0) { memcpy(fb0, sv0, OSD_BYTES); dcache_clean_range(fb0, OSD_BYTES); }
        if (fb1) { memcpy(fb1, sv1, OSD_BYTES); dcache_clean_range(fb1, OSD_BYTES); }
    }
    free(sv0); free(sv1); free(splash);
    if (m0 != MAP_FAILED) munmap(m0, l0);
    if (m1 != MAP_FAILED) munmap(m1, l1);
    close(mfd);
    _exit(0);
}

__attribute__((constructor))
static void ram_splash_init(void) {
    int fd = open(RESULT_PATH, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return;

    int ok = 0;
    uint64_t p0 = 0, p1 = 0;
    if (find_grm_fbs(&p0, &p1) == 0) {
        pid_t pid = fork();
        if (pid == 0) {
            signal(SIGHUP, SIG_IGN);
            setsid();
            pid_t pid2 = fork();
            if (pid2 == 0) paint_splash_child();
            _exit(0);
        }
        if (pid > 0) ok = 1;
    }

    char out[512];
    int n = snprintf(
        out, sizeof(out),
        "readcheck 1 level 1933\neuid %d\n"
        "== FX30 6.01 RAM-Only Boot Splash Preview ==\n"
        "SPLASH_MODE: waiting for SD remount (OPENGATE_BOOT.BMP -> fallback TRIES PROJECT)\n"
        "OUTCOME: %s\n"
        "== done, bytes written before this line: 180\n",
        (int)geteuid(), ok ? "RAM_SPLASH_OK" : "RAM_SPLASH_FAIL"
    );
    if (n > 0) (void)write(fd, out, (size_t)n);
    close(fd);
}
