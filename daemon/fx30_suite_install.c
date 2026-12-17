/* FX30 6.01 Permanent Suite Installer & Uninstaller (-DMODE_UNINSTALL=0 or 1)
 *
 * HIBERNATION-SAFE IN-PLACE ARCHITECTURE (zero Sony ELF binaries modified, zero new files on /usr!):
 *   - Installs standalone daemon to /setting/fx30_suited (/dev/nflasha2 vfat RW, outside /usr ext2).
 *   - Runs live `/setting/fx30_suited --self-check` BEFORE remounting /usr RW (aborts with 0 /usr writes on any fail).
 *   - Writes ONLY /usr/bin/startBTCore.sh (503 bytes) IN-PLACE (O_WRONLY, NO O_TRUNC, NO rename,
 *     EXACT same 503-byte length, same inode & ext2 data block) + saves factory backup to /setting/startBTCore.sh.stock.
 *   - Uninstaller restores exact 503-byte factory /usr/bin/startBTCore.sh in-place and removes /setting/fx30_suited.
 */
#include <stdint.h>
#include <stddef.h>
#include "bt_scripts.h"
#if !MODE_UNINSTALL
#include "suited_payload.h"
#endif

#define RESULT_PATH "/tmp_wbshd/readcheck_result.txt"
#define DAEMON_PATH "/setting/fx30_suited"
#define SC_PATH     "/tmp_wbshd/fx30_suite_selfcheck.txt"
#define BT_PATH     "/usr/bin/startBTCore.sh"
#define BT_BAK_PATH "/setting/startBTCore.sh.stock"

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT  0x40
#define O_EXCL   0x80
#define O_TRUNC  0x200
#define F_NEW    (O_WRONLY | O_CREAT | O_EXCL)
#define F_OVER   (O_WRONLY | O_CREAT | O_TRUNC)
#define PROT_READ   1
#define PROT_WRITE  2
#define MAP_PRIVATE 0x02
#define MAP_ANON    0x20
#define MAP_FAILED  ((void *)-1)

#define MS_RDONLY  1UL
#define MS_REMOUNT 32UL

extern int     open(const char *path, int flags, ...);
extern int     close(int fd);
extern int64_t read(int fd, void *buf, uint64_t count);
extern int64_t write(int fd, const void *buf, uint64_t count);
extern int64_t pwrite(int fd, const void *buf, uint64_t count, int64_t offset);
extern int     fsync(int fd);
extern void   *mmap(void *addr, uint64_t length, int prot, int flags, int fd, int64_t offset);
extern int     munmap(void *addr, uint64_t length);

static int g_fd = -1;
static uint64_t g_tot = 0;
static void out_raw(const char *p, uint64_t n) {
    if (g_fd < 0) return;
    while (n > 0) { int64_t w = write(g_fd, p, n); if (w <= 0) { g_fd = -1; return; } p += w; n -= (uint64_t)w; g_tot += (uint64_t)w; }
}
static void out_s(const char *s) { uint64_t n = 0; while (s[n]) n++; out_raw(s, n); }
static void out_dec(int64_t v) {
    char b[32]; int i = 0; uint64_t u;
    if (v < 0) { out_raw("-", 1); u = (uint64_t)(-(v + 1)) + 1ULL; } else u = (uint64_t)v;
    if (u == 0) { out_raw("0", 1); return; }
    while (u > 0) { b[i++] = (char)('0' + (u % 10)); u /= 10; }
    while (i > 0) out_raw(&b[--i], 1);
}
static void out_hex(const uint8_t *b, uint32_t n) {
    static const char H[] = "0123456789abcdef";
    char o[2];
    for (uint32_t i = 0; i < n; i++) { o[0] = H[b[i] >> 4]; o[1] = H[b[i] & 15]; out_raw(o, 2); }
}
static inline int64_t sc6(int64_t nr, int64_t a0, int64_t a1, int64_t a2, int64_t a3, int64_t a4, int64_t a5) {
    register int64_t x8 __asm__("x8") = nr, x0 __asm__("x0") = a0, x1 __asm__("x1") = a1;
    register int64_t x2 __asm__("x2") = a2, x3 __asm__("x3") = a3, x4 __asm__("x4") = a4, x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8) : "memory");
    return x0;
}
static int64_t sys_remount(const char *target, unsigned long flags) { return sc6(40, 0, (int64_t)target, 0, (int64_t)flags, 0, 0); }
static void sys_sync(void) { (void)sc6(81, 0, 0, 0, 0, 0, 0); }
static int eq32(const uint8_t a[32], const uint8_t b[32]) { for (int i = 0; i < 32; i++) if (a[i] != b[i]) return 0; return 1; }

/* Minimal SHA-256 */
static const uint32_t K256[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static inline uint32_t ror32(uint32_t v, uint32_t n) { return (v >> n) | (v << (32u - n)); }
static void sha256_buf(const uint8_t *data, uint32_t len, uint8_t out[32]) {
    uint32_t h[8] = { 0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u };
    uint32_t tot_blk = (len + 9u + 63u) / 64u;
    for (uint32_t bi = 0; bi < tot_blk; bi++) {
        uint8_t blk[64]; for (uint32_t i = 0; i < 64u; i++) {
            uint32_t idx = bi * 64u + i;
            if (idx < len) blk[i] = data[idx]; else if (idx == len) blk[i] = 0x80u; else blk[i] = 0u;
        }
        if (bi == tot_blk - 1u) {
            uint64_t bits = (uint64_t)len * 8ULL;
            for (int i = 0; i < 8; i++) blk[63 - i] = (uint8_t)(bits >> (i * 8));
        }
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = ((uint32_t)blk[i*4]<<24)|((uint32_t)blk[i*4+1]<<16)|((uint32_t)blk[i*4+2]<<8)|blk[i*4+3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = ror32(w[i-15],7)^ror32(w[i-15],18)^(w[i-15]>>3);
            uint32_t s1 = ror32(w[i-2],17)^ror32(w[i-2],19)^(w[i-2]>>10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ror32(e,6)^ror32(e,11)^ror32(e,25), ch=(e&f)^((~e)&g), t1=hh+S1+ch+K256[i]+w[i];
            uint32_t S0 = ror32(a,2)^ror32(a,13)^ror32(a,22), maj=(a&b)^(a&c)^(b&c), t2=S0+maj;
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    for (int i = 0; i < 8; i++) { out[i*4]=(uint8_t)(h[i]>>24); out[i*4+1]=(uint8_t)(h[i]>>16); out[i*4+2]=(uint8_t)(h[i]>>8); out[i*4+3]=(uint8_t)h[i]; }
}

static int read_bt_sha(uint8_t dig[32], int64_t *out_len) {
    uint8_t buf[1024]; int fd = open(BT_PATH, O_RDONLY);
    if (fd < 0) return -1;
    int64_t n = read(fd, buf, sizeof(buf)); close(fd);
    if (out_len) *out_len = n;
    if (n != BT_LEN) return -2;
    sha256_buf(buf, BT_LEN, dig);
    return 0;
}

static int write_bt_inplace(const uint8_t data[BT_LEN]) {
    if (sys_remount("/usr", MS_REMOUNT) != 0) return -1;
    /* CRITICAL: O_WRONLY only (NO O_TRUNC, NO O_CREAT, NO rename) -> exact same ext2 inode & data block! */
    int fd = open(BT_PATH, O_WRONLY);
    if (fd < 0) { (void)sys_remount("/usr", MS_REMOUNT | MS_RDONLY); return -2; }
    int64_t w = pwrite(fd, data, BT_LEN, 0);
    int fs = fsync(fd);
    close(fd);
    sys_sync();
    (void)sys_remount("/usr", MS_REMOUNT | MS_RDONLY);
    return (w == (int64_t)BT_LEN && fs == 0) ? 0 : -3;
}

#if !MODE_UNINSTALL
static uint32_t lzss_decompress(const uint8_t *src, uint32_t slen, uint8_t *dst, uint32_t dcap) {
    uint32_t si = 0, di = 0;
    while (si < slen && di < dcap) {
        uint8_t flags = src[si++];
        for (int bit = 0; bit < 8 && si < slen && di < dcap; bit++) {
            if (flags & (1u << bit)) {
                if (si + 1u >= slen) return di;
                uint16_t tok = (uint16_t)src[si] | ((uint16_t)src[si + 1u] << 8);
                si += 2u;
                uint32_t dist = ((uint32_t)tok >> 4) + 1u, len = ((uint32_t)tok & 0xfu) + 3u;
                if (dist > di) return 0;
                for (uint32_t k = 0; k < len && di < dcap; k++) dst[di] = dst[di - dist], di++;
            } else dst[di++] = src[si++];
        }
    }
    return di;
}
#endif

static void run_op(void) {
    g_fd = open(RESULT_PATH, F_NEW, 0600);
    if (g_fd < 0) return;
    g_tot = 0;

#if !MODE_UNINSTALL
    out_s("readcheck 1 level 97\neuid 0\n== FX30 6.01 Permanent Suite INSTALL (in-place 503B) ==\n");
    uint8_t dig[32]; int64_t bt_len = 0;
    if (read_bt_sha(dig, &bt_len) != 0) { out_s("!! startBTCore.sh read failed len="); out_dec(bt_len); out_s("\n"); goto done; }
    int is_stock = eq32(dig, SHA_BT_STOCK), is_hooked = eq32(dig, SHA_BT_HOOKED);
    out_s("bt_before: "); out_hex(dig, 32u); out_s(is_stock ? " (STOCK)\n" : is_hooked ? " (ALREADY_HOOKED)\n" : " (FOREIGN)\n");
    if (!is_stock && !is_hooked) { out_s("!! FOREIGN startBTCore.sh - aborting with 0 /usr writes\n"); goto done; }

    /* 1. Write /setting/fx30_suited & run --self-check BEFORE touching /usr */
    uint8_t *raw = (uint8_t *)mmap(NULL, (SUITED_LEN + 4095u) & ~4095u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (raw == MAP_FAILED) { out_s("!! mmap failed\n"); goto done; }
    uint32_t got = lzss_decompress(SUITED_LZSS, SUITED_LZSS_LEN, raw, SUITED_LEN);
    int write_ok = 0;
    if (got == SUITED_LEN) {
        (void)sc6(35, -100, (int64_t)DAEMON_PATH, 0, 0, 0, 0);
        int dfd = open(DAEMON_PATH, F_OVER, 0755);
        if (dfd >= 0) {
            uint32_t wt = 0;
            while (wt < got) { int64_t w = write(dfd, raw + wt, got - wt); if (w <= 0) break; wt += (uint32_t)w; }
            fsync(dfd); close(dfd);
            (void)sc6(53, -100, (int64_t)DAEMON_PATH, 0755, 0, 0, 0);
            write_ok = (wt == got);
        }
    }
    munmap(raw, (SUITED_LEN + 4095u) & ~4095u);
    if (!write_ok) { out_s("!! failed to write /setting/fx30_suited\n"); goto done; }

    (void)sc6(35, -100, (int64_t)SC_PATH, 0, 0, 0, 0);
    int64_t p = sc6(220, 17, 0, 0, 0, 0, 0);
    int sc_st = -1;
    if (p == 0) {
        const char *argv[3] = { DAEMON_PATH, "--self-check", NULL };
        const char *envp[2] = { "LD_LIBRARY_PATH=/usr/lib:/lib", NULL };
        sc6(221, (int64_t)DAEMON_PATH, (int64_t)argv, (int64_t)envp, 0, 0, 0);
        sc6(94, 127, 0, 0, 0, 0, 0);
    } else if (p > 0) {
        sc6(260, p, (int64_t)&sc_st, 0, 0, 0, 0);
    }
    out_s("selfcheck_status: "); out_dec(sc_st); out_s("\n");
    if (sc_st != 0) { out_s("!! selfcheck FAILED - aborting with 0 /usr writes\n"); goto done; }

    /* 2. Save factory backup in /setting/startBTCore.sh.stock */
    int bfd = open(BT_BAK_PATH, F_OVER, 0644);
    if (bfd >= 0) { (void)write(bfd, BT_STOCK, BT_LEN); fsync(bfd); close(bfd); }

    /* 3. Write 503B hooked script in-place (if not already hooked) */
    if (is_stock) {
        int wr = write_bt_inplace(BT_HOOKED);
        out_s("bt_inplace_write_rc: "); out_dec(wr); out_s("\n");
        if (wr != 0) { out_s("!! in-place write failed\n"); goto done; }
    }
    if (read_bt_sha(dig, &bt_len) == 0 && eq32(dig, SHA_BT_HOOKED)) {
        out_s("bt_after: "); out_hex(dig, 32u); out_s(" (HOOKED_VERIFIED)\n");
        out_s("OUTCOME: SUITE_INSTALL_DONE\n");
    } else {
        out_s("!! post-write SHA mismatch\n");
    }
#else
    out_s("readcheck 1 level 98\neuid 0\n== FX30 6.01 Permanent Suite UNINSTALL (restore 503B stock) ==\n");
    uint8_t dig[32]; int64_t bt_len = 0;
    if (read_bt_sha(dig, &bt_len) != 0) { out_s("!! startBTCore.sh read failed\n"); goto done; }
    int is_stock = eq32(dig, SHA_BT_STOCK), is_hooked = eq32(dig, SHA_BT_HOOKED);
    out_s("bt_before: "); out_hex(dig, 32u); out_s(is_stock ? " (ALREADY_STOCK)\n" : is_hooked ? " (HOOKED)\n" : " (FOREIGN)\n");
    if (!is_stock && !is_hooked) { out_s("!! FOREIGN startBTCore.sh - aborting\n"); goto done; }
    if (is_hooked) {
        int wr = write_bt_inplace(BT_STOCK);
        out_s("bt_restore_rc: "); out_dec(wr); out_s("\n");
        if (wr != 0) { out_s("!! restore failed\n"); goto done; }
    }
    (void)sc6(35, -100, (int64_t)DAEMON_PATH, 0, 0, 0, 0);
    (void)sc6(35, -100, (int64_t)BT_BAK_PATH, 0, 0, 0, 0);
    sys_sync();
    if (read_bt_sha(dig, &bt_len) == 0 && eq32(dig, SHA_BT_STOCK)) {
        out_s("bt_after: "); out_hex(dig, 32u); out_s(" (STOCK_VERIFIED)\n");
        out_s("OUTCOME: SUITE_UNINSTALL_DONE\n");
    } else {
        out_s("!! post-restore SHA mismatch\n");
    }
#endif

done:
    out_s("== done, bytes written before this line: "); out_dec((int64_t)g_tot); out_s("\n");
    close(g_fd); g_fd = -1;
}

__attribute__((constructor))
static void suite_op_ctor(void) { run_op(); }
