/* Enquanto o menu da suite esta aberto, a camera nao recebe as 7 teclas dele.
 * Usa o byte "inh" por tecla do InfraInput (libObj.so 6.01, o mesmo que InfraInput::SetKeyInh grava):
 *   infra+0x20 config (0x30 B, keycode em +8) | +0x2c quantidade | +0x38 estado fisico (0x2c B: status +8, inh +0x24, flags +0x28)
 *   entrada do assinante: keycode +0, evento +4, indice na config +0x2c
 * Com inh=1 o MainThread continua gravando o estado fisico, mas nao repassa a tecla. Nenhuma fila/callback e alterada
 * (zerar ui_node+0x30/+0x38 trava a FX30). Energia e REC nunca entram na lista.
 * Exige im_r32/im_r64, struct im_t com ui_node, fd_mem e fd_mem_rw. */
#pragma once
#include <signal.h>
#ifndef NAV_KEYS /* o DOOM define uma lista maior; as 7 primeiras sao sempre as do menu e obrigatorias */
#define NAV_KEYS 7
#define NAV_MAX  24
static const uint32_t kNavEv[NAV_KEYS] = { FX30_KEY_UP, FX30_KEY_DOWN, FX30_KEY_LEFT, FX30_KEY_RIGHT,
                                           FX30_KEY_MENU, FX30_KEY_ENTER, FX30_KEY_DELETE };
#endif
#ifndef g_nav /* o DOOM guarda isto na RAM dividida com a suite, para ela devolver as teclas se ele cair */
#define NAV_LOCAL
#endif
struct nav_state {
    int n, fd;                        /* n = 0: leitura antiga, sem bloqueio */
    struct { uint64_t st; uint8_t key, quiet; volatile uint8_t mine; } r[NAV_MAX];
    uint64_t va[NAV_KEYS];            /* endereco antigo de cada tecla, usado pelo menu como nome */
};
#ifdef NAV_LOCAL
static struct nav_state g_nav;
#endif

static int nav_inh(int i, uint8_t v) { return pwrite(g_nav.fd, &v, 1, (off_t)(g_nav.r[i].st + 0x24ULL)) == 1 ? 0 : -1; }

/* So leitura. Retorna quantas teclas fisicas achou; 0 = algo nao confere, fica no modo antigo. */
static int nav_resolve(struct im_t *im) {
    uint64_t infra = 0, cfg = 0, st = 0, arr = 0;
    uint32_t nc = 0, cnt = 0, seen = 0;
    int n = 0;
#if NAV_KEYS > 7
    uint32_t no[16]; int nno = 0; /* REC e Energia: nunca, nem se outra tecla apontar para a mesma fonte */
#endif
    memset(&g_nav, 0, sizeof(g_nav));
    g_nav.fd = im->fd_mem_rw;
    if (!im->ui_node || im->fd_mem_rw < 0 ||
        im_r64(im, im->libobj_base + FX30_LIBOBJ_INFRA_PTR_OFF, &infra) != 0 || infra < 0x10000ULL ||
        im_r64(im, infra + 0x20ULL, &cfg) != 0 || cfg < 0x10000ULL || im_r32(im, infra + 0x2cULL, &nc) != 0 || nc == 0 || nc > 4096u ||
        im_r64(im, infra + 0x38ULL, &st) != 0 || st < 0x10000ULL ||
        im_r32(im, im->ui_node + 0x40ULL, &cnt) != 0 || cnt == 0 || cnt > 4096u ||
        im_r64(im, im->ui_node + 0x48ULL, &arr) != 0 || arr < 0x10000ULL) return 0;
#if NAV_KEYS > 7
    for (uint32_t i = 0; i < cnt; i++) {
        uint8_t e[0x30];
        if (pread(im->fd_mem, e, sizeof(e), (off_t)(arr + (uint64_t)i * 0x50ULL)) != (ssize_t)sizeof(e)) return 0;
        if (rd32(e + 4) != 0x1f0u && rd32(e + 4) != 1u) continue;
        if (nno == 16) return 0;
        no[nno++] = rd32(e + 0x2c);
    }
#endif
    for (uint32_t i = 0; i < cnt; i++) {
        uint8_t e[0x30];
        if (pread(im->fd_mem, e, sizeof(e), (off_t)(arr + (uint64_t)i * 0x50ULL)) != (ssize_t)sizeof(e)) return 0;
        uint32_t ev = rd32(e + 4), pos = rd32(e + 0x2c), kc = 0;
        int k = 0;
        while (k < NAV_KEYS && kNavEv[k] != ev) k++;
        if (k == NAV_KEYS || (pos >> 31)) continue;
#if NAV_KEYS > 7
        int never = 0;
        for (int j = 0; j < nno; j++) never |= (no[j] == pos);
        if (never) { if (k < 7) return 0; continue; }
        if (k >= 7 && (pos >= nc || im_r32(im, cfg + (uint64_t)pos * 0x30ULL + 8ULL, &kc) != 0 || kc != rd32(e))) continue;
#endif
        if (pos >= nc || im_r32(im, cfg + (uint64_t)pos * 0x30ULL + 8ULL, &kc) != 0 || kc != rd32(e)) return 0;
        uint64_t row = st + (uint64_t)pos * 0x2cULL;
        uint8_t inh = 0xff;
        if (pread(im->fd_mem, &inh, 1, (off_t)(row + 0x24ULL)) != 1 || inh > 1) return 0;
        int dup = 0;
        for (int j = 0; j < n; j++) dup |= (g_nav.r[j].st == row && g_nav.r[j].key == k);
        if (dup) continue;
        if (n == NAV_MAX) return 0;
        g_nav.r[n].st = row; g_nav.r[n].key = (uint8_t)k; n++;
        seen |= 1u << k;
    }
    if ((seen & 0x7fu) != 0x7fu) return 0;
    const uint64_t va[7] = { im->up_va, im->dn_va, im->lt_va, im->rt_va, im->mn_va, im->ok_va, im->dl_va };
    memcpy(g_nav.va, va, sizeof(va));
    return n;
}

static int nav_row_down(struct im_t *im, int i) {
    uint32_t v = 0;
    return im_r32(im, g_nav.r[i].st + 8ULL, &v) == 0 && (v == 1u || v == 2u);
}
/* -1 = nao e tecla do menu ou bloqueio indisponivel: quem chama usa a leitura antiga */
static int nav_down(struct im_t *im, uint64_t va) {
    int k = 0, d = 0;
    if (g_nav.n == 0) return -1;
    while (k < NAV_KEYS && g_nav.va[k] != va) k++;
    if (k == NAV_KEYS) return -1;
    for (int i = 0; i < g_nav.n; i++) if (g_nav.r[i].key == k) d |= nav_row_down(im, i);
    return d;
}

static void nav_release_all(void) {
    for (int i = 0; i < g_nav.n; i++) if (g_nav.r[i].mine) { (void)nav_inh(i, 0); g_nav.r[i].mine = 0; }
}
static void nav_panic(int s) { (void)s; nav_release_all(); } /* SA_RESETHAND: o erro se repete com a acao padrao */

/* A cada leitura: bloqueia quem ja foi solto (2 leituras) e refaz o bloqueio se a camera o tirar. */
static void nav_tick(struct im_t *im) {
    for (int i = 0; i < g_nav.n; i++) {
        uint8_t inh = 1; uint32_t fl = 1;
        if (nav_row_down(im, i)) { if (!g_nav.r[i].mine) g_nav.r[i].quiet = 0; continue; }
        if (!g_nav.r[i].mine && g_nav.r[i].quiet < 2) { g_nav.r[i].quiet++; continue; }
        if (pread(im->fd_mem, &inh, 1, (off_t)(g_nav.r[i].st + 0x24ULL)) != 1 || inh != 0 ||
            im_r32(im, g_nav.r[i].st + 0x28ULL, &fl) != 0 || (fl & 1u)) continue;
        g_nav.r[i].mine = 1; /* marca antes: se cair no meio, o aviso de erro desfaz */
        if (nav_inh(i, 1) != 0) g_nav.r[i].mine = 0;
    }
}
static int nav_open(struct im_t *im) {
    struct sigaction sa;
    g_nav.n = nav_resolve(im);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = nav_panic; sa.sa_flags = (int)SA_RESETHAND;
    static const int sg[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    for (size_t i = 0; i < sizeof(sg) / sizeof(sg[0]); i++) (void)sigaction(sg[i], &sa, NULL);
    for (int i = 0; i < 3; i++) { nav_tick(im); usleep(20000u); }
    return g_nav.n;
}
/* Espera soltar (ate 5 s) para a camera nao receber so a soltura, e devolve as teclas. */
static void nav_close(struct im_t *im) {
    for (int t = 0, calm = 0; g_nav.n && t < 200 && calm < 3; t++) {
        int any = 0;
        for (int i = 0; i < g_nav.n; i++) any |= nav_row_down(im, i);
        calm = any ? 0 : calm + 1;
        usleep(25000u);
    }
    nav_release_all();
    g_nav.n = 0;
}
