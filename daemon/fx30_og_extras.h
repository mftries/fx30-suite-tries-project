/* SPDX-License-Identifier: GPL-3.0-only
 * Extras do Open Gate na FX30 6.01, so em RAM do coprocessador:
 *   DDX    = correcao de pixels quentes/mortos (ddxbase, Maximapple)
 *   HDMI32 = saida HDMI em 3:2 + quadros de AF no HDMI (hdmi32, gudelgado1)
 * Baseado no trabalho de Arcane Lantern, https://github.com/ArcaneLantern
 * Exige cp_read/cp_write definidos antes do include.
 *
 * Regras: um grupo so escreve se TODOS os seus bytes forem de fabrica ou nossos;
 * DDX grava e rele a rotina antes de ligar os desvios, e desliga os desvios antes de apagar a rotina. */
#pragma once
#include "fx30_og_extras_tables.h"

#define EX_N(a) (sizeof(a) / sizeof((a)[0]))

static int ex_guards_ok(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, const struct ex_guard *g, size_t n) {
    uint8_t b[16];
    for (size_t i = 0; i < n; i++)
        if (cp_read(u, fd, dp, dva, g[i].address, b, g[i].len) != 0 || memcmp(b, g[i].bytes, g[i].len) != 0) return 0;
    return 1;
}

/* Conta sites ja alterados; -1 = leitura falhou ou byte desconhecido. */
static int ex_sites_state(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, const struct ex_site *s, size_t n) {
    uint8_t b[44]; int on = 0;
    for (size_t i = 0; i < n; i++) {
        if (cp_read(u, fd, dp, dva, s[i].address, b, s[i].len) != 0) return -1;
        if (memcmp(b, s[i].changed, s[i].len) == 0) on++;
        else if (memcmp(b, s[i].stock, s[i].len) != 0) return -1;
    }
    return on;
}

/* Grava (ordem direta ao ligar, inversa ao desligar) e confere relendo. */
static int ex_sites_write(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, const struct ex_site *s, size_t n, int on) {
    for (size_t k = 0; k < n; k++) {
        const struct ex_site *p = &s[on ? k : n - 1u - k];
        if (cp_write(u, fd, dp, dva, p->address, on ? p->changed : p->stock, p->len) != 0) return -1;
    }
    return ex_sites_state(u, fd, dp, dva, s, n) == (on ? (int)n : 0) ? 0 : -1;
}

/* 0 = apagada, 1 = completa, 2 = parcial, -1 = desconhecida */
static int ex_cave_state(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva) {
    uint8_t b[DDX_CAVE_LEN]; uint32_t zero = 0, full = 0;
    if (cp_read(u, fd, dp, dva, DDX_CAVE_ADDR, b, DDX_CAVE_LEN) != 0) return -1;
    for (uint32_t i = 0; i < DDX_CAVE_LEN; i++) {
        if (b[i] != 0 && b[i] != ddx_cave[i]) return -1;
        zero += (b[i] == 0); full += (b[i] == ddx_cave[i]);
    }
    return full == DDX_CAVE_LEN ? 1 : (zero == DDX_CAVE_LEN ? 0 : 2);
}

static int ddx_off(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva) {
    static const uint8_t z[DDX_CAVE_LEN];
    if (ex_sites_write(u, fd, dp, dva, ddx_commit, EX_N(ddx_commit), 0) != 0) return -1; /* desvio ligado: nao apagar */
    usleep(100000u); /* deixa terminar quem ja entrou na rotina */
    if (cp_write(u, fd, dp, dva, DDX_CAVE_ADDR, z, DDX_CAVE_LEN) != 0) return -1;
    return ex_cave_state(u, fd, dp, dva) == 0 ? 0 : -1;
}

/* mode: 0 = so conferir, 1 = ligar, 2 = desligar. Retorno: 0 = ok, <0 = recusado/erro. */
static int ddx_check_or_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode, char *d, size_t cap) {
    int cs = ex_cave_state(u, fd, dp, dva), ks = ex_sites_state(u, fd, dp, dva, ddx_commit, EX_N(ddx_commit));
    if (cs < 0 || ks < 0 || !ex_guards_ok(u, fd, dp, dva, ddx_guards, EX_N(ddx_guards))) { snprintf(d, cap, "DDX:guard c=%d k=%d", cs, ks); return -1; }
    if (mode == 0) {
        /* desvio ligado com rotina incompleta = estado perigoso */
        if (ks > 0 && cs != 1) { snprintf(d, cap, "DDX:mixed c=%d k=%d", cs, ks); return -2; }
        snprintf(d, cap, "DDX_OK(c=%d,k=%d)", cs, ks); return 0;
    }
    if (mode == 2) {
        if (cs == 0 && ks == 0) { snprintf(d, cap, "DDX_OFF"); return 0; }
        int rc = ddx_off(u, fd, dp, dva);
        snprintf(d, cap, rc == 0 ? "DDX_OFF" : "DDX:off_err"); return rc == 0 ? 0 : -3;
    }
    if (cs == 1 && ks == (int)EX_N(ddx_commit)) { snprintf(d, cap, "DDX_ON"); return 0; }
    /* parte ligada: volta ao estado de fabrica antes de regravar a rotina */
    if (ks > 0 && ddx_off(u, fd, dp, dva) != 0) { snprintf(d, cap, "DDX:pre_off"); return -4; }
    if (cp_write(u, fd, dp, dva, DDX_CAVE_ADDR, ddx_cave, DDX_CAVE_LEN) != 0 || ex_cave_state(u, fd, dp, dva) != 1 ||
        ex_sites_write(u, fd, dp, dva, ddx_commit, EX_N(ddx_commit), 1) != 0) {
        int rb = ddx_off(u, fd, dp, dva);
        snprintf(d, cap, "DDX:wr_err rb=%d", rb); return -5;
    }
    snprintf(d, cap, "DDX_ON"); return 0;
}

static int hdmi32_check_or_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode, char *d, size_t cap) {
    int on = ex_sites_state(u, fd, dp, dva, hdmi32_sites, EX_N(hdmi32_sites));
    if (on < 0 || !ex_guards_ok(u, fd, dp, dva, hdmi32_guards, EX_N(hdmi32_guards))) { snprintf(d, cap, "HDMI32:guard"); return -1; }
    if (mode == 0) { snprintf(d, cap, "HDMI32_OK(on=%d)", on); return 0; }
    int want = (mode == 1);
    if (on != (want ? (int)EX_N(hdmi32_sites) : 0) &&
        ex_sites_write(u, fd, dp, dva, hdmi32_sites, EX_N(hdmi32_sites), want) != 0) {
        int rb = want ? ex_sites_write(u, fd, dp, dva, hdmi32_sites, EX_N(hdmi32_sites), 0) : -1;
        snprintf(d, cap, "HDMI32:wr_err rb=%d", rb); return -2;
    }
    snprintf(d, cap, want ? "HDMI32_ON" : "HDMI32_OFF"); return 0;
}
