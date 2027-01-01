/* DOOM dentro da FX30 Suite (FX30 6.01), so na RAM. Motor: ozkl/doomgeneric (GPL-2.0).
 * - Chamado pela suite (fx30_game.h), que o copia do cartao para /tmp_wbshd. Nada e gravado em /setting nem no cartao.
 * - Botoes: mesmo bloqueio do menu (fx30_navkeys.h): a camera nao recebe as teclas do jogo. REC e Energia ficam livres.
 * - Tela: mesma trava do menu (fx30_freeze.h): a camera desenha no quadro escondido e o jogo so no visivel;
 *   so as linhas que mudaram sao regravadas, um quadro pronto de cada vez.
 * - As duas travas ficam em /tmp_wbshd/doom.lock: se o jogo cair de qualquer jeito, a suite desfaz. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#ifdef DOOM_PC_TEST
#include "doom_shim.h"
#else
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/resource.h>
#endif
#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "i_system.h"

#define OSD_W 640u
#define OSD_H 480u
#define OSD_BYTES (OSD_W * OSD_H * 2u)
#ifndef DOOM_PC_TEST
#define FX30_LIBOBJ_INFRA_PTR_OFF 0x002cde48ULL
#define FX30_LIBOBJ_GRM_PTR_OFF   0x002ce528ULL
#define LOCK_PATH "/tmp_wbshd/doom.lock"
#define SAVE_DIR  "/tmp_wbshd/doom_save"
#endif

enum { K_UP, K_DN, K_LT, K_RT, K_MENU, K_OK, K_DEL, K_WIDE, K_TELE, K_PLAY, K_C1, K_C2, K_C3, K_FN, K_C5, K_AFON, K_N };
#define NAV_KEYS 16
#define NAV_MAX  48
static const uint32_t kNavEv[NAV_KEYS] = { 0x3, 0x30, 0x15, 0x1af, 0x1ab, 0x1ac, 0x1f8, 0x1f3, 0x1f5, 0x1f7,
                                           0x66, 0x70e7, 0x70ec, 0x7095, 0x7049, 0x0f000004 };
struct im_t {
    int fd_mem, fd_mem_rw;
    uint64_t libobj_base, ui_node;
    uint64_t up_va, dn_va, lt_va, rt_va, mn_va, ok_va, dl_va;
};
static struct im_t g_im = { .fd_mem = -1, .fd_mem_rw = -1 };
static uint8_t *g_lock; /* 4 KB divididos com a suite: nav em 0, frz em 2048 */
#define g_nav (*(struct nav_state *)g_lock)
#define g_frz (*(struct frz_state *)(g_lock + 2048))

static int im_r32(struct im_t *im, uint64_t a, uint32_t *o) { return pread(im->fd_mem, o, 4, (off_t)a) == 4 ? 0 : -1; }
static int im_r64(struct im_t *im, uint64_t a, uint64_t *o) { return pread(im->fd_mem, o, 8, (off_t)a) == 8 ? 0 : -1; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
#ifndef DOOM_PC_TEST
static void dcache_clean_range(const void *ptr, size_t len) {
    uintptr_t p = (uintptr_t)ptr & ~63UL, end = (uintptr_t)ptr + len;
    while (p < end) { __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory"); p += 64UL; }
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint64_t clk_ms(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (uint64_t)t.tv_sec * 1000ULL + (uint64_t)t.tv_nsec / 1000000ULL; }
#endif
static uint32_t mono_ms(void) { return (uint32_t)clk_ms(CLOCK_MONOTONIC); }
static uint32_t slept_ms(void) { return (uint32_t)(clk_ms(CLOCK_BOOTTIME) - clk_ms(CLOCK_MONOTONIC)); }
#include "fx30_navkeys.h"
#include "fx30_freeze.h"
_Static_assert(sizeof(struct nav_state) <= 2048 && sizeof(struct frz_state) <= 2048, "doom.lock");

/* ---- estado ---- */
extern int messageToPrint, saveStringEnter, key_nextweapon, joybspeed;
extern boolean menuactive;
static uint16_t g_buf[2][OSD_W * OSD_H], g_last[OSD_W * OSD_H];
static int g_front, g_en, g_fps, g_hold, g_run = 1;
static volatile uint32_t g_seq, g_alive;
static volatile int g_painting, g_stop, g_lost;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_th;
static uint32_t g_t0, g_keyms, g_slept0;
static uint64_t g_phys[2];
static uint16_t *g_fbc[2], *g_fbnc[2], *g_sv[2];
static int g_dn[K_N]; static unsigned char g_sent[K_N][2];

/* ---- desenho ---- */
#define C_BLK 0x000f
#define C_BAR 0x111f
#define C_RED 0xe22f
#define C_DIM 0x711f
#define C_AMB 0xfb2f
#define C_WHT 0xffff
#define C_GRY 0xaabf
static const char kCh[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-./%+ ";
static const uint8_t kFont[][7] = {
    {0x0e,0x11,0x11,0x1f,0x11,0x11,0x11},{0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e},{0x0e,0x11,0x10,0x10,0x10,0x11,0x0e},
    {0x1e,0x11,0x11,0x11,0x11,0x11,0x1e},{0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f},{0x1f,0x10,0x10,0x1e,0x10,0x10,0x10},
    {0x0e,0x11,0x10,0x17,0x11,0x11,0x0f},{0x11,0x11,0x11,0x1f,0x11,0x11,0x11},{0x0e,0x04,0x04,0x04,0x04,0x04,0x0e},
    {0x07,0x02,0x02,0x02,0x12,0x12,0x0c},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1f},
    {0x11,0x1b,0x15,0x15,0x11,0x11,0x11},{0x11,0x19,0x15,0x13,0x11,0x11,0x11},{0x0e,0x11,0x11,0x11,0x11,0x11,0x0e},
    {0x1e,0x11,0x11,0x1e,0x10,0x10,0x10},{0x0e,0x11,0x11,0x11,0x15,0x12,0x0d},{0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},
    {0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e},{0x1f,0x04,0x04,0x04,0x04,0x04,0x04},{0x11,0x11,0x11,0x11,0x11,0x11,0x0e},
    {0x11,0x11,0x11,0x11,0x11,0x0a,0x04},{0x11,0x11,0x11,0x15,0x15,0x1b,0x11},{0x11,0x11,0x0a,0x04,0x0a,0x11,0x11},
    {0x11,0x11,0x0a,0x04,0x04,0x04,0x04},{0x1f,0x01,0x02,0x04,0x08,0x10,0x1f},{0x0e,0x11,0x13,0x15,0x19,0x11,0x0e},
    {0x04,0x0c,0x04,0x04,0x04,0x04,0x0e},{0x0e,0x11,0x01,0x06,0x08,0x10,0x1f},{0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e},
    {0x02,0x06,0x0a,0x12,0x1f,0x02,0x02},{0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e},{0x06,0x08,0x10,0x1e,0x11,0x11,0x0e},
    {0x1f,0x01,0x02,0x04,0x08,0x08,0x08},{0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e},{0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c},
    {0x00,0x0c,0x0c,0x00,0x0c,0x0c,0x00},{0x00,0x00,0x00,0x1f,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x0c,0x0c},
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10},{0x18,0x19,0x02,0x04,0x08,0x13,0x03},{0x00,0x04,0x04,0x1f,0x04,0x04,0x00},
    {0,0,0,0,0,0,0} };
static void rect(uint16_t *d, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) {
    for (uint32_t j = y; j < y + h; j++) for (uint32_t i = x; i < x + w; i++) d[j * OSD_W + i] = c;
}
static void text(uint16_t *d, uint32_t x, uint32_t y, const char *s, uint16_t c, uint32_t z) {
    for (; *s && x + 5u * z <= OSD_W; s++, x += 6u * z) {
        const char *p = strchr(kCh, *s);
        const uint8_t *g = kFont[p ? p - kCh : (int)sizeof(kCh) - 2];
        for (uint32_t r = 0; r < 7u; r++) for (uint32_t k = 0; k < 5u; k++) if (g[r] & (0x10u >> k)) rect(d, x + k * z, y + r * z, z, z, c);
    }
}
static void chrome(uint16_t *d) {
    char b[32];
    rect(d, 0, 0, OSD_W, 38, C_BAR); rect(d, 0, 38, OSD_W, 2, C_DIM);
    rect(d, 0, 440, OSD_W, 2, C_DIM); rect(d, 0, 442, OSD_W, 38, C_BAR);
    text(d, 10, 9, "DOOM", C_RED, 3);
    snprintf(b, sizeof(b), "%d FPS", g_fps);
    text(d, 100, 13, b, C_GRY, 2);
    if (g_hold) {
        text(d, 330, 4, g_en ? "LEAVING..." : "SAINDO...", C_RED, 2);
        rect(d, 330, 24, 300, 8, C_BLK); rect(d, 330, 24, 3u * (uint32_t)g_hold, 8, C_RED);
    } else text(d, g_en ? 404 : 320, 13, g_en ? "HOLD TRASH: EXIT" : "SEGURE A LIXEIRA: SAIR", C_AMB, 2);
    text(d, 10, 449, g_en ? "WHEEL: WALK/TURN  C1 OR AF-ON: FIRE  OK OR FN: USE  ZOOM: STRAFE"
                          : "DIRECIONAL: ANDAR/VIRAR  C1 OU AF-ON: TIRO  OK OU FN: ABRIR  ZOOM: LADO", C_WHT, 1);
    text(d, 10, 464, g_en ? (g_run ? "C2: WEAPON  C3: RUN ON   C5: MAP  MENU: GAME MENU  PLAY: YES" : "C2: WEAPON  C3: RUN OFF  C5: MAP  MENU: GAME MENU  PLAY: YES")
                          : (g_run ? "C2: ARMA  C3: CORRER ON   C5: MAPA  MENU: MENU DO JOGO  PLAY: SIM" : "C2: ARMA  C3: CORRER OFF  C5: MAPA  MENU: MENU DO JOGO  PLAY: SIM"), C_GRY, 1);
}
static void compose(uint16_t *d) {
    const uint32_t *s = (const uint32_t *)DG_ScreenBuffer;
    chrome(d);
    for (uint32_t y = 0; y < 200u; y++, s += 320) {
        uint16_t *r = d + (40u + y * 2u) * OSD_W;
        for (uint32_t x = 0; x < 320u; x++) {
            uint32_t p = s[x];
            r[2 * x] = r[2 * x + 1] = (uint16_t)(((p >> 8) & 0xf000u) | ((p >> 4) & 0xf00u) | (p & 0xf0u) | 0xfu);
        }
        memcpy(r + OSD_W, r, OSD_W * 2u);
    }
}
static void present(void) { /* so o ponteiro troca com a trava: nunca aparece quadro pela metade */
    pthread_mutex_lock(&g_mu);
    g_front ^= 1; g_seq++;
    pthread_mutex_unlock(&g_mu);
}

/* ---- tela ---- */
static int grm_read(uint64_t p[2]) {
    uint64_t grm = 0, scr = 0, s[2] = { 0, 0 };
    if (im_r64(&g_im, g_im.libobj_base + FX30_LIBOBJ_GRM_PTR_OFF, &grm) != 0 || grm < 0x10000ULL ||
        im_r64(&g_im, grm + 8ULL, &scr) != 0 || scr < 0x10000ULL ||
        im_r64(&g_im, scr + 0x60ULL, &s[0]) != 0 || s[0] < 0x10000ULL || im_r64(&g_im, scr + 0x68ULL, &s[1]) != 0 || s[1] < 0x10000ULL ||
        im_r64(&g_im, s[0] + 0x18ULL, &p[0]) != 0 || im_r64(&g_im, s[1] + 0x18ULL, &p[1]) != 0) return -1;
    return (p[0] != p[1] && p[0] >= 0x400000000ULL && p[0] < 0x500000000ULL && p[1] >= 0x400000000ULL && p[1] < 0x500000000ULL) ? 0 : -1;
}
static void release_locks(void) { if (g_lock) { frz_release(); nav_release_all(); } }

static void paint_step(uint32_t *done, uint32_t *tick) {
    static uint32_t gone;
    if (gone || (*tick % 50u) == 49u) { /* quadros em outro lugar: nao pinta; volta sozinho se for passageiro, sai apos 3 s */
        uint64_t p[2] = { 0, 0 };
        if (grm_read(p) != 0 || !((p[0] == g_phys[0] && p[1] == g_phys[1]) || (p[0] == g_phys[1] && p[1] == g_phys[0]))) {
            if (++gone > 700u) { g_lost = 1; g_painting = 0; }
            return;
        }
        gone = 0;
    }
    pthread_mutex_lock(&g_mu);
    frz_tick(&g_im);
    const uint16_t *src = g_buf[g_front];
    if (g_frz.mine) {
        uint16_t *fb = g_frz.fb[g_frz.cur];
        int full = g_frz.redo || (*tick & 127u) == 0u; /* tudo de novo a cada ~0,5 s, igual ao que ja esta na tela */
        g_frz.redo = 0;
        if ((full || *done != g_seq) && frz_may(fb)) {
            for (uint32_t y = 0; y < OSD_H; y++) {
                const uint16_t *r = src + y * OSD_W;
                if (!full && memcmp(r, g_last + y * OSD_W, OSD_W * 2u) == 0) continue;
                memcpy(g_last + y * OSD_W, r, OSD_W * 2u);
                memcpy(fb + y * OSD_W, r, OSD_W * 2u);
                dcache_clean_range(fb + y * OSD_W, OSD_W * 2u);
            }
            *done = g_seq;
        }
    } else for (int k = 0; k < 2; k++) { memcpy(g_fbc[k], src, OSD_BYTES); dcache_clean_range(g_fbc[k], OSD_BYTES); }
    pthread_mutex_unlock(&g_mu);
    ++*tick;
}
static void *painter(void *a) {
    uint32_t done = 0, tick = 0, stuck = 0;
    (void)a; (void)setpriority(PRIO_PROCESS, 0, -15);
    while (g_painting) {
        paint_step(&done, &tick);
        stuck = (int32_t)(mono_ms() - g_alive) > 15000 ? stuck + 1u : 0u;
        if (stuck > 25u) { release_locks(); _exit(45); } /* jogo travado: devolve tudo */
        usleep(4000u);
    }
    return NULL;
}

/* ---- saida ---- */
static void cleanup(void) {
    static int once;
    if (once) return;
    once = 1;
    if (g_th) { g_painting = 0; pthread_join(g_th, NULL); }
    if (g_lock) {
        if (!g_lost && g_fbc[0]) {
            int kept = frz_close(&g_im, g_fbnc);
            for (int k = 0; k < 2 && !kept; k++) if (g_sv[k]) { memcpy(g_fbc[k], g_sv[k], OSD_BYTES); dcache_clean_range(g_fbc[k], OSD_BYTES); }
        }
        frz_release();
        nav_close(&g_im);
    }
}
static void finish(int rc, const char *why) {
    fprintf(stderr, "[doom] fim rc=%d (%s)\n", rc, why);
    cleanup();
    _exit(rc);
}
static void on_quit(void) { finish(0, "sair do jogo"); }
static void on_crash(int s) { release_locks(); _exit(128 + s); }
static void on_term(int s) { (void)s; g_stop = 1; alarm(6); }

/* ---- teclas ---- */
static uint16_t g_q[64]; static unsigned g_qw, g_qr;
static void push(int dn, unsigned char k) { if (k && g_qw - g_qr < 64u) g_q[g_qw++ & 63u] = (uint16_t)((dn << 8) | k); }
int DG_GetKey(int *dn, unsigned char *k) {
    if (g_qw == g_qr) return 0;
    uint16_t v = g_q[g_qr++ & 63u];
    *dn = v >> 8; *k = (unsigned char)v;
    return 1;
}
static int key_down(int k) { int d = 0; for (int i = 0; i < g_nav.n; i++) if (g_nav.r[i].key == k) d |= nav_row_down(&g_im, i); return d; }

static void press(int k) {
    unsigned char a = 0, b = 0;
    switch (k) {
    case K_UP: a = KEY_UPARROW; break;       case K_DN: a = KEY_DOWNARROW; break;
    case K_LT: a = KEY_LEFTARROW; break;     case K_RT: a = KEY_RIGHTARROW; break;
    case K_WIDE: a = KEY_STRAFE_L; break;    case K_TELE: a = KEY_STRAFE_R; break;
    case K_MENU: a = KEY_ESCAPE; break;      case K_C5: a = KEY_TAB; break;
    case K_C1: case K_AFON: a = KEY_FIRE; break;
    case K_FN: a = KEY_USE; break;
    case K_PLAY: a = 'y'; break;
    case K_C2: a = (unsigned char)key_nextweapon; break;
    case K_C3: g_run = !g_run; joybspeed = g_run ? 99 : 2; break;
    case K_OK: /* pergunta do jogo = sim; menu = escolher; jogando = abrir porta */
        if (messageToPrint) a = 'y';
        else if (menuactive) { if (saveStringEnter) { a = 'x'; b = KEY_ENTER; } else a = KEY_ENTER; } /* jogo salvo precisa de nome */
        else a = KEY_USE;
        break;
    }
    push(1, a); push(1, b);
    g_sent[k][0] = a; g_sent[k][1] = b;
}
static void poll_keys(void) {
    static uint32_t last, hold0;
    uint32_t now = mono_ms();
    g_alive = now;
    if (g_lost) finish(43, "tela mudou de lugar");
    if (g_stop) finish(47, "recebeu pedido para fechar");
    if (now - last < 20u) return;
    last = now;
    /* com sinal: os dois relogios sao lidos em instantes diferentes e a conta oscila 1 ms para baixo */
    if ((int32_t)(slept_ms() - g_slept0) > 1500) finish(46, "a camera dormiu");
    nav_tick(&g_im);
    for (int k = 0; k < K_N; k++) {
        int d = key_down(k);
        if (d) g_keyms = now;
        if (d == g_dn[k]) continue;
        g_dn[k] = d;
        if (d) press(k); else { push(0, g_sent[k][0]); push(0, g_sent[k][1]); }
    }
    if (!g_dn[K_DEL]) { hold0 = 0; g_hold = 0; }
    else {
        if (!hold0) hold0 = now ? now : 1u;
        g_hold = (int)((now - hold0) / 10u);
        if (g_hold >= 100) finish(0, "lixeira");
    }
    if (now - g_keyms > 300000u) finish(0, "5 min sem tocar"); /* nao deixa a camera presa no jogo */
}

/* ---- camera ---- */
#ifndef DOOM_PC_TEST
static int cam_attach(void) {
    DIR *d = opendir("/proc");
    struct dirent *de;
    int pid = 0;
    char p[64], l[512];
    while (d && !pid && (de = readdir(d)) != NULL) {
        int q = atoi(de->d_name);
        if (q <= 1) continue;
        snprintf(p, sizeof(p), "/proc/%d/cmdline", q);
        int fd = open(p, O_RDONLY);
        if (fd < 0) continue;
        ssize_t n = read(fd, l, 127); close(fd);
        if (n > 0) { l[n] = 0; if (strstr(l, "im.elf")) pid = q; }
    }
    if (d) closedir(d);
    if (!pid) return -1;
    snprintf(p, sizeof(p), "/proc/%d/maps", pid);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    while (!g_im.libobj_base && fgets(l, sizeof(l), f)) {
        unsigned long long a = 0;
        if (strstr(l, "libObj.so") && sscanf(l, "%llx-", &a) == 1) g_im.libobj_base = a;
    }
    fclose(f);
    snprintf(p, sizeof(p), "/proc/%d/mem", pid);
    g_im.fd_mem = open(p, O_RDONLY | O_CLOEXEC);
    g_im.fd_mem_rw = open(p, O_RDWR | O_CLOEXEC);
    return (g_im.libobj_base && g_im.fd_mem >= 0 && g_im.fd_mem_rw >= 0) ? 0 : -1;
}
static int cam_map(void) {
    int c = open("/dev/mem", O_RDWR | O_CLOEXEC), nc = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC), ok = c >= 0 && nc >= 0;
    for (int k = 0; k < 2 && ok; k++) {
        uint64_t pb = g_phys[k] & ~0xfffULL, po = g_phys[k] - pb;
        size_t n = (size_t)((po + OSD_BYTES + 0xfffULL) & ~0xfffULL);
        uint8_t *a = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, c, (off_t)pb);
        uint8_t *b = mmap(NULL, n, PROT_READ, MAP_SHARED, nc, (off_t)pb);
        if (a == MAP_FAILED || b == MAP_FAILED) ok = 0;
        else { g_fbc[k] = (uint16_t *)(a + po); g_fbnc[k] = (uint16_t *)(b + po); }
    }
    if (c >= 0) close(c);
    if (nc >= 0) close(nc);
    return ok ? 0 : -1;
}
static int lock_map(void) {
    int fd = open(LOCK_PATH, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || ftruncate(fd, 4096) != 0) return -1;
    void *m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return -1;
    g_lock = m;
    return 0;
}
#endif
/* Lista de teclas da tela (a mesma que a suite usa), so leitura */
static int find_nodes(void) {
    uint64_t infra = 0, node = 0;
    if (im_r64(&g_im, g_im.libobj_base + FX30_LIBOBJ_INFRA_PTR_OFF, &infra) != 0 || infra < 0x10000ULL ||
        im_r64(&g_im, infra + 0xf0ULL, &node) != 0) return -1;
    for (int hop = 0; hop < 64 && node >= 0x10000ULL; hop++) {
        uint64_t next = 0, arr = 0; uint32_t cnt = 0;
        if (im_r64(&g_im, node, &next) != 0 || im_r32(&g_im, node + 0x40ULL, &cnt) != 0 || im_r64(&g_im, node + 0x48ULL, &arr) != 0) break;
        for (uint32_t i = 0; cnt <= 4096u && arr >= 0x10000ULL && i < cnt && cnt >= 100u; i++) {
            uint32_t ev = 0;
            uint64_t e = arr + (uint64_t)i * 0x50ULL;
            if (im_r32(&g_im, e + 4ULL, &ev) != 0) break;
            if (ev == 0x1f7u && !g_im.ui_node) g_im.ui_node = node;
        }
        node = next;
    }
    return g_im.ui_node ? 0 : -1;
}

void DG_SetWindowTitle(const char *t) { (void)t; }
uint32_t DG_GetTicksMs(void) { return mono_ms() - g_t0; }
void DG_SleepMs(uint32_t ms) { poll_keys(); usleep((ms > 10u ? 10u : ms) * 1000u); }
void DG_DrawFrame(void) {
    static uint32_t t, n;
    poll_keys();
    uint32_t now = mono_ms();
    n++;
    if (now - t >= 1000u) { g_fps = (int)((n * 1000u + 500u) / (now - t)); n = 0; t = now; }
    compose(g_buf[g_front ^ 1]);
    present();
}
void DG_Init(void) {
    uint64_t a[2] = { 0, 0 };
    int same = 0;
    g_t0 = g_alive = g_keyms = mono_ms(); g_slept0 = slept_ms();
    if (lock_map() != 0) _exit(42);
    atexit(cleanup);
    I_AtExit(on_quit, false);
    {
        static const int sg[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGALRM };
        for (size_t i = 0; i < sizeof(sg) / sizeof(sg[0]); i++) signal(sg[i], on_crash);
        signal(SIGTERM, on_term); signal(SIGINT, on_term);
    }
    if (cam_attach() != 0 || find_nodes() != 0) finish(42, "camera nao encontrada");
    for (int t = 0; t < 40 && same < 3; t++) { /* a camera volta do menu: espera a tela assentar */
        if (grm_read(a) == 0 && ((a[0] == g_phys[0] && a[1] == g_phys[1]) || (a[0] == g_phys[1] && a[1] == g_phys[0]))) same++;
        else { same = 0; g_phys[0] = a[0]; g_phys[1] = a[1]; }
        usleep(100000u);
    }
    if (same < 3 || cam_map() != 0) { g_fbc[0] = NULL; finish(43, "tela nao encontrada"); }
    for (int k = 0; k < 2; k++) if ((g_sv[k] = malloc(OSD_BYTES)) != NULL) memcpy(g_sv[k], g_fbnc[k], OSD_BYTES);
    int n = nav_open(&g_im);
    { /* nav_open instala o aviso dele, que nao solta a tela */
        static const int sg[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
        for (size_t i = 0; i < sizeof(sg) / sizeof(sg[0]); i++) signal(sg[i], on_crash);
    }
    if (n == 0) finish(41, "botoes nao conferem");
    int held = frz_open(&g_im, g_phys, g_fbc, 2);
    fprintf(stderr, "[doom] teclas=%d tela_segura=%d\n", n, held);
    for (int k = 0; k < K_N; k++) { g_dn[k] = key_down(k); fprintf(stderr, "[doom] tecla %d: %d fonte(s)\n", k, ({ int c = 0; for (int i = 0; i < n; i++) c += g_nav.r[i].key == k; c; })); }
    key_nextweapon = ']'; joybspeed = 99;
    rect(g_buf[1], 0, 0, OSD_W, OSD_H, C_BLK);
    text(g_buf[1], 224, 220, g_en ? "LOADING DOOM" : "CARREGANDO DOOM", C_RED, 2);
    present();
    g_painting = 1;
    if (pthread_create(&g_th, NULL, painter, NULL) != 0) { g_th = 0; finish(44, "tarefa da tela"); }
}

#ifndef DOOM_PC_TEST
int main(int argc, char **argv) { /* uso: doom <wad> [en] */
    char *v[] = { argv[0], "-iwad", argc > 1 ? argv[1] : "", "-config", "doom.cfg", "-nosound", "-nogui", NULL };
    g_en = argc > 2;
    (void)mkdir(SAVE_DIR, 0700);
    if (argc < 2 || chdir(SAVE_DIR) != 0) return 42;
    doomgeneric_Create(7, v);
    for (;;) doomgeneric_Tick();
}
#endif
