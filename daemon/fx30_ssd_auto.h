/* AUTO SSD: espera o SSD na USB-C e pede a escolha (gravar / backup / agora nao).
 * Desligado a cada boot. So logica: quem chama informa presenca do SSD e setores ja gravados nos cartoes. */
#pragma once
#include <stdint.h>

#define SSD_AUTO_QUIET 3 /* leituras seguidas (2 s cada) sem gravacao nos cartoes */

struct ssd_auto {
    int      on;      /* item AUTO SSD ligado */
    int      asked;   /* ja perguntou por este encaixe */
    int      miss;    /* leituras seguidas sem o SSD */
    int      quiet;   /* leituras seguidas sem gravacao */
    uint64_t sectors; /* ultimo total lido */
};

static void ssd_auto_set(struct ssd_auto *a, int on) {
    memset(a, 0, sizeof(*a));
    a->on = on;
}

/* rd_ok=0 (contador ilegivel) conta como cartao ocupado. Retorna 1 quando deve abrir a janela. */
static int ssd_auto_step(struct ssd_auto *a, int present, int rd_ok, uint64_t sectors) {
    if (!a->on) return 0;
    a->quiet = (rd_ok && sectors == a->sectors) ? a->quiet + 1 : 0;
    a->sectors = sectors;
    if (!present) {
        if (++a->miss >= 3) a->asked = 0; /* saiu de verdade: o proximo encaixe pergunta de novo */
        return 0;
    }
    a->miss = 0;
    if (a->asked || a->quiet < SSD_AUTO_QUIET) return 0;
    a->asked = 1;
    return 1;
}

/* Soma os setores gravados em /proc/diskstats, fora SSD (sd*), memoria interna (*nflash*), ram e loop.
 * Nome desconhecido entra na soma: na duvida, trata como cartao. Retorna quantos discos somou. */
static int ssd_auto_parse(const char *p, uint64_t *out) {
    int n = 0;
    *out = 0;
    while (*p) {
        char nm[32];
        unsigned long long wr = 0;
        if (sscanf(p, "%*u %*u %31s %*u %*u %*u %*u %*u %*u %llu", nm, &wr) == 2 &&
            strncmp(nm, "sd", 2) != 0 && strncmp(nm, "ram", 3) != 0 && strncmp(nm, "loop", 4) != 0 && !strstr(nm, "nflash")) {
            *out += wr;
            n++;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return n;
}
