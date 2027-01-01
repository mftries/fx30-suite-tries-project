/* Menu sem disputa de tela: segura a troca dos dois quadros do OSD enquanto ele esta aberto.
 * libObj.so 6.01, objeto scr = [grm+8]: quadros em scr+0x18 e scr+0x38 (endereco fisico em +0x18 de cada um),
 * scr+0x60 = quadro visivel, scr+0x68 = quadro em que a camera desenha, scr+0x70 = "nao trocar" (byte).
 * A rotina de troca (0xf33d8) pula a troca com o byte em 1, sem esperar nada; as transicoes da Sony fazem o mesmo (0x1004e0).
 * A camera segue desenhando no quadro escondido; o menu pinta so o visivel.
 * Exige im_r64, im_r32, struct im_t, OSD_BYTES, dcache_clean_range e fx30_navkeys.h. */
#pragma once
struct frz_state {
    volatile int mine;              /* 1 = o byte em 1 foi posto por nos */
    int fd, n, cur, redo;           /* cur = quadro visivel; redo = o visivel mudou, pintar inteiro */
    unsigned painted;               /* quadros em que o menu ja pintou */
    uint64_t scr, ent[2];
    uint16_t *fb[2];
};
#ifndef g_frz
static struct frz_state g_frz;
#endif

static int frz_set(uint8_t v) { return pwrite(g_frz.fd, &v, 1, (off_t)(g_frz.scr + 0x70ULL)) == 1 ? 0 : -1; }

/* Le visivel/escondido/byte; refaz o byte se uma transicao da camera o apagar. */
static void frz_tick(struct im_t *im) {
    uint64_t w[3] = { 0, 0, 0 };
    if (!g_frz.mine || pread(im->fd_mem, w, 0x18, (off_t)(g_frz.scr + 0x60ULL)) != 0x18) return;
    int cur = (w[0] == g_frz.ent[0]) ? 0 : (w[0] == g_frz.ent[1]) ? 1 : -1;
    if ((w[2] & 0xffu) == 0u) (void)frz_set(1);
    if (cur >= 0 && cur != g_frz.cur) { g_frz.cur = cur; g_frz.redo = 1; }
}

/* fb[] na ordem de phys[]. Retorna 1 se segurou; 0 = jeito antigo (pinta todos os quadros). */
static int frz_open(struct im_t *im, const uint64_t *phys, uint16_t *const *fb, int n) {
    uint64_t grm = 0, w[4] = { 0, 0, 0, 0 }, p[2] = { 0, 0 };
    memset(&g_frz, 0, sizeof(g_frz));
    g_frz.fd = im->fd_mem_rw;
    if (n != 2 || !fb[0] || !fb[1] || im->fd_mem_rw < 0 ||
        im_r64(im, im->libobj_base + FX30_LIBOBJ_GRM_PTR_OFF, &grm) != 0 || grm < 0x10000ULL ||
        im_r64(im, grm + 8ULL, &g_frz.scr) != 0 || g_frz.scr < 0x10000ULL ||
        pread(im->fd_mem, w, sizeof(w), (off_t)(g_frz.scr + 0x58ULL)) != (ssize_t)sizeof(w)) return 0;
    const uint64_t a = g_frz.scr + 0x18ULL, b = g_frz.scr + 0x38ULL;
    if (!((w[1] == a && w[2] == b) || (w[1] == b && w[2] == a)) || (w[0] & 0xffu) > 1u || (w[3] & 0xffu) != 0u) return 0;
    if (im_r64(im, a + 0x18ULL, &p[0]) != 0 || im_r64(im, b + 0x18ULL, &p[1]) != 0) return 0;
    int i0 = (p[0] == phys[0] && p[1] == phys[1]) ? 0 : (p[0] == phys[1] && p[1] == phys[0]) ? 1 : -1;
    if (i0 < 0) return 0;
    g_frz.ent[0] = i0 ? b : a; g_frz.ent[1] = i0 ? a : b;
    g_frz.fb[0] = fb[0]; g_frz.fb[1] = fb[1];
    g_frz.cur = -1;
    g_frz.mine = 1; /* marca antes: se cair no meio, o aviso de erro desfaz */
    if (frz_set(1) != 0) { g_frz.mine = 0; return 0; }
    usleep(40000u); /* dois quadros: termina uma troca que ja estava no meio */
    frz_tick(im);
    if (g_frz.cur < 0) { (void)frz_set(0); g_frz.mine = 0; return 0; }
    return 1;
}
/* 1 = pode pintar neste quadro */
static int frz_may(const uint16_t *fb) {
    if (!g_frz.mine) return 1;
    if (fb != g_frz.fb[g_frz.cur]) return 0;
    g_frz.painted |= 1u << g_frz.cur;
    return 1;
}
/* Copia o quadro que a camera manteve em dia para o visivel e solta. 0 = quem chama restaura as copias antigas. */
static int frz_close(struct im_t *im, uint16_t *const *fbnc) {
    if (!g_frz.mine) return 0;
    frz_tick(im);
    int o = g_frz.cur, ok = (g_frz.painted & ~(1u << o)) == 0u && fbnc[!o] != NULL;
    if (ok) {
        memcpy(g_frz.fb[o], fbnc[!o], OSD_BYTES);
        dcache_clean_range(g_frz.fb[o], OSD_BYTES);
    }
    return ok;
}
static void frz_release(void) { if (g_frz.mine) { (void)frz_set(0); g_frz.mine = 0; } }
