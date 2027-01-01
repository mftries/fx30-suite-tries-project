/* SPDX-License-Identifier: GPL-3.0-only
 * Foco certo em 3:2 (junto do Open Gate) e aba QUALIDADE: Full HD do 6K, reducao de ruido, 200/300 Mbps. So em RAM.
 * Baseado no trabalho de Arcane Lantern, https://github.com/ArcaneLantern (creditos em fx30_q_tables.h).
 * Exige cp_read/cp_write e fx30_og_extras.h antes do include. mode: 0 = conferir, 1 = ligar, 2 = desligar. */
#pragma once
#include "fx30_q_tables.h"

/* Grupo sem rotina: tudo ou nada. ng0 = guardas exigidas so para ligar. */
static int q_group(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode,
                   const struct ex_guard *g, size_t ng0, size_t ng, const struct ex_site *s, size_t n, int *on) {
    int st = ex_sites_state(u, fd, dp, dva, s, n), want = (mode == 1) ? (int)n : 0;
    if (on) *on = (st == (int)n);
    if (st < 0 || !ex_guards_ok(u, fd, dp, dva, g + ng0, ng - ng0)) return -1;
    if (mode == 0 || st == want) return 0;
    if (mode == 1 && !ex_guards_ok(u, fd, dp, dva, g, ng0)) return -2;
    if (ex_sites_write(u, fd, dp, dva, s, n, mode == 1) != 0) {
        if (mode == 1) (void)ex_sites_write(u, fd, dp, dva, s, n, 0);
        return -3;
    }
    if (on) *on = (mode == 1);
    return 0;
}
static int zaf_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode) {
    return q_group(u, fd, dp, dva, mode, zaf_guards, 0, EX_N(zaf_guards), zaf_sites, EX_N(zaf_sites), NULL);
}
static int hd6_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode, int *on) {
    return q_group(u, fd, dp, dva, mode, hd6_guards, 1, EX_N(hd6_guards), hd6_sites, EX_N(hd6_sites), on);
}
static int nrd_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode, int *on) {
    return q_group(u, fd, dp, dva, mode, nr_guards, 0, EX_N(nr_guards), nr_sites, EX_N(nr_sites), on);
}

/* Rotina no espaco livre + desvios. 0 = apagada, 1 = completa, 2 = parcial, -1 = desconhecida */
static int foc_cave_state(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva) {
    uint8_t b[FOC_CAVE_LEN]; uint32_t zero = 0, full = 0;
    if (cp_read(u, fd, dp, dva, FOC_CAVE_ADDR, b, FOC_CAVE_LEN) != 0) return -1;
    for (uint32_t i = 0; i < FOC_CAVE_LEN; i++) {
        if (b[i] != 0 && b[i] != foc_cave[i]) return -1;
        zero += (b[i] == 0); full += (b[i] == foc_cave[i]);
    }
    return full == FOC_CAVE_LEN ? 1 : zero == FOC_CAVE_LEN ? 0 : 2;
}
static int foc_off(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva) {
    static const uint8_t z[FOC_CAVE_LEN];
    if (ex_sites_write(u, fd, dp, dva, foc_commit, EX_N(foc_commit), 0) != 0) return -1; /* desvio ligado: nao apagar */
    usleep(100000u);
    if (cp_write(u, fd, dp, dva, FOC_CAVE_ADDR, z, FOC_CAVE_LEN) != 0) return -1;
    return foc_cave_state(u, fd, dp, dva) == 0 ? 0 : -1;
}
static int foc_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode) {
    int cs = foc_cave_state(u, fd, dp, dva), ks = ex_sites_state(u, fd, dp, dva, foc_commit, EX_N(foc_commit));
    if (cs < 0 || ks < 0 || !ex_guards_ok(u, fd, dp, dva, foc_guards, EX_N(foc_guards))) return -1;
    if (mode == 0) return (ks > 0 && cs != 1) ? -2 : 0;
    if (mode == 2) return (cs == 0 && ks == 0) ? 0 : foc_off(u, fd, dp, dva) == 0 ? 0 : -3;
    if (cs == 1 && ks == (int)EX_N(foc_commit)) return 0;
    if (ks > 0 && foc_off(u, fd, dp, dva) != 0) return -4;
    if (cp_write(u, fd, dp, dva, FOC_CAVE_ADDR, foc_cave, FOC_CAVE_LEN) != 0 || foc_cave_state(u, fd, dp, dva) != 1 ||
        ex_sites_write(u, fd, dp, dva, foc_commit, EX_N(foc_commit), 1) != 0) {
        (void)foc_off(u, fd, dp, dva);
        return -5;
    }
    return 0;
}
/* As duas partes do foco andam juntas: se uma falhar ao ligar, a outra volta. */
static int focus_apply(struct uipc_t *u, int fd, uint64_t dp, uint8_t *dva, int mode) {
    int a = zaf_apply(u, fd, dp, dva, mode);
    if (mode == 1 && a != 0) { (void)foc_apply(u, fd, dp, dva, 2); return a; }
    int b = foc_apply(u, fd, dp, dva, mode);
    if (mode == 1 && b != 0) (void)zaf_apply(u, fd, dp, dva, 2);
    return a ? a : b ? b - 10 : 0;
}

/* Bitrate: av aponta para o byte MP_AV_FIRST de av-cam.bin na RAM. Confere tudo antes de escrever. */
static int hbr_mem(volatile uint8_t *av, int mode, int *on) {
    size_t ns = 0, nc = 0;
    for (size_t i = 0; i < EX_N(hbr_sites); i++) {
        const struct hbr_val *v = &hbr_vals[hbr_sites[i].v];
        volatile uint8_t *p = av + (hbr_sites[i].off - 0x390000u);
        int st = 1, ch = 1, gd = 1;
        for (uint32_t k = 0; k < v->len; k++) {
            uint8_t b = p[k];
            st &= (b == v->stock[k]); ch &= (b == v->changed[k]); gd &= (v->stock[k] == v->changed[k]);
        }
        if (!st && !ch) return -1;
        if (!gd) { ns++; nc += (size_t)ch; }
    }
    if (on) *on = (nc == ns);
    if (mode == 0) return 0;
    for (size_t i = 0; i < EX_N(hbr_sites); i++) {
        const struct hbr_val *v = &hbr_vals[hbr_sites[i].v];
        const uint8_t *src = (mode == 1) ? v->changed : v->stock;
        volatile uint8_t *p = av + (hbr_sites[i].off - 0x390000u);
        for (uint32_t k = 0; k < v->len; k++) if (p[k] != src[k]) p[k] = src[k];
    }
    __asm__ volatile("" ::: "memory");
    for (size_t i = 0; i < EX_N(hbr_sites); i++) {
        const struct hbr_val *v = &hbr_vals[hbr_sites[i].v];
        const uint8_t *src = (mode == 1) ? v->changed : v->stock;
        for (uint32_t k = 0; k < v->len; k++) if (av[hbr_sites[i].off - 0x390000u + k] != src[k]) return -2;
    }
    if (on) *on = (mode == 1);
    return 0;
}
