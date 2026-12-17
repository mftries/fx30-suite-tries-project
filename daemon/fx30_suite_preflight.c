/* FX30 6.01 Permanent Suite — Etapa 1 Pre-Flight Gate (ZERO writes to /usr!)
 *
 * 1. Decompresses & writes /setting/fx30_suited (outside /usr, on /dev/nflasha2 vfat RW).
 * 2. Reads /usr/bin/startBTCore.sh (READ-ONLY) and verifies exact 503-byte factory SHA-256.
 * 3. Runs `/setting/fx30_suited --self-check` live and returns the full report.
 *    Touches ZERO bytes of /usr!
 */
#include <stdint.h>
#include <stddef.h>
#include "suited_payload.h"

#define RESULT_PATH "/tmp_wbshd/readcheck_result.txt"
#define DAEMON_PATH "/setting/fx30_suited"
#define SC_PATH     "/tmp_wbshd/fx30_suite_selfcheck.txt"
#define BT_PATH     "/usr/bin/startBTCore.sh"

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

extern int     open(const char *path, int flags, ...);
extern int     close(int fd);
extern int64_t read(int fd, void *buf, uint64_t count);
extern int64_t write(int fd, const void *buf, uint64_t count);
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

/* Minimal SHA-256 to verify /usr/bin/startBTCore.sh read-only */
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
            if (idx < len) blk[i] = data[idx];
            else if (idx == len) blk[i] = 0x80u;
            else blk[i] = 0u;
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

static void run_preflight(void) {
    g_fd = open(RESULT_PATH, F_NEW, 0600);
    if (g_fd < 0) return;
    g_tot = 0;
    out_s("readcheck 1 level 96\neuid 0\n== FX30 6.01 Permanent Suite PRE-FLIGHT (ZERO /usr writes) ==\n");

    /* 1. Read-only SHA-256 check of /usr/bin/startBTCore.sh (accepts STOCK or our HOOKED 503 B) */
    static const uint8_t SHA_BT_STOCK[32] = {
        0xe3,0xfa,0xbc,0x3c,0x31,0xba,0xfb,0x47,0x2b,0x5f,0x3e,0x83,0xd3,0x6c,0x2e,0x0c,
        0x0f,0xa5,0xd1,0xc7,0x17,0xe7,0xde,0x64,0xca,0x75,0xb9,0xab,0x0f,0x91,0x17,0xb1
    };
    static const uint8_t SHA_BT_HOOKED[32] = {
        0xe0,0x3b,0x15,0x41,0xad,0xd0,0x94,0x15,0x43,0x8b,0x3f,0xa6,0x66,0x0f,0x59,0xca,
        0x88,0xe0,0x98,0x8b,0x91,0xb7,0xbd,0x42,0x0f,0x80,0xf3,0x08,0x4e,0xe6,0xf3,0x44
    };
    uint8_t bt_buf[1024]; int bfd = open(BT_PATH, O_RDONLY); int bt_stock = 0, bt_hooked = 0;
    if (bfd >= 0) {
        int64_t n = read(bfd, bt_buf, sizeof(bt_buf)); close(bfd);
        out_s("startBTCore.sh bytes: "); out_dec(n); out_s("\n");
        if (n == 503) {
            uint8_t dig[32]; sha256_buf(bt_buf, 503u, dig);
            out_s("startBTCore.sh sha256: "); out_hex(dig, 32u); out_s("\n");
            bt_stock = 1; bt_hooked = 1;
            for (int i = 0; i < 32; i++) {
                if (dig[i] != SHA_BT_STOCK[i]) bt_stock = 0;
                if (dig[i] != SHA_BT_HOOKED[i]) bt_hooked = 0;
            }
        }
    }
    int bt_ok = (bt_stock || bt_hooked);
    out_s("BT_STATUS: "); out_s(bt_stock ? "STOCK\n" : (bt_hooked ? "ALREADY_HOOKED\n" : "UNKNOWN\n"));

    /* 1b. Read-only diagnostic: did fx30_suited run on last boot? */
    static const char *const diag_paths[3] = {
        "/setting/fx30_boot.log", "/tmp_wbshd/fx30_suited.pid", "/tmp_wbshd/fx30_suited.log"
    };
    for (int di = 0; di < 3; di++) {
        int df = open(diag_paths[di], O_RDONLY);
        out_s("DIAG "); out_s(diag_paths[di]); out_s(": ");
        if (df >= 0) {
            char db[512]; int64_t dn = read(df, db, sizeof(db) - 1); close(df);
            if (dn > 0) out_raw(db, (uint64_t)dn); else out_s("(empty)\n");
            if (dn > 0 && db[dn - 1] != '\n') out_s("\n");
        } else {
            out_s("(not found)\n");
        }
    }

    /* 2. Decompress & write /setting/fx30_suited (outside /usr!) */
    uint8_t *raw = (uint8_t *)mmap(NULL, (SUITED_LEN + 4095u) & ~4095u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (raw == MAP_FAILED) { out_s("!! mmap failed\n"); goto done; }
    uint32_t got = lzss_decompress(SUITED_LZSS, SUITED_LZSS_LEN, raw, SUITED_LEN);
    out_s("decompressed fx30_suited: "); out_dec(got); out_s(" / "); out_dec(SUITED_LEN); out_s(" B\n");
    if (got == SUITED_LEN) {
        (void)sc6(35, -100, (int64_t)DAEMON_PATH, 0, 0, 0, 0);
        int dfd = open(DAEMON_PATH, F_OVER, 0755);
        if (dfd >= 0) {
            uint32_t wt = 0;
            while (wt < got) { int64_t w = write(dfd, raw + wt, got - wt); if (w <= 0) break; wt += (uint32_t)w; }
            fsync(dfd); close(dfd);
            (void)sc6(53, -100, (int64_t)DAEMON_PATH, 0755, 0, 0, 0);
            out_s("wrote /setting/fx30_suited: "); out_dec(wt); out_s(" B\n");
            if (wt == got) {
                (void)sc6(35, -100, (int64_t)SC_PATH, 0, 0, 0, 0);
                int64_t p = sc6(220, 17, 0, 0, 0, 0, 0);
                if (p == 0) {
                    const char *argv[3] = { DAEMON_PATH, "--self-check", NULL };
                    const char *envp[2] = { "LD_LIBRARY_PATH=/usr/lib:/lib", NULL };
                    sc6(221, (int64_t)DAEMON_PATH, (int64_t)argv, (int64_t)envp, 0, 0, 0);
                    sc6(94, 127, 0, 0, 0, 0, 0);
                } else if (p > 0) {
                    int st = 0; sc6(260, p, (int64_t)&st, 0, 0, 0, 0);
                    out_s("setting_exec_status: "); out_dec(st); out_s("\n");
                    int sfd = open(SC_PATH, O_RDONLY);
                    if (sfd >= 0) {
                        char sb[1024]; int64_t sn;
                        while ((sn = read(sfd, sb, sizeof(sb))) > 0) out_raw(sb, (uint64_t)sn);
                        close(sfd);
                    } else out_s("!! selfcheck output missing\n");
                    if (st == 0 && bt_ok) out_s("OUTCOME: PREFLIGHT_ALL_PASS\n");
                    else out_s("OUTCOME: PREFLIGHT_FAILED\n");
                }
            }
        } else out_s("!! open /setting/fx30_suited failed\n");
    }
    munmap(raw, (SUITED_LEN + 4095u) & ~4095u);
done:
    out_s("== done, bytes written before this line: "); out_dec((int64_t)g_tot); out_s("\n");
    close(g_fd); g_fd = -1;
}

__attribute__((constructor))
static void suite_preflight_ctor(void) { run_preflight(); }
