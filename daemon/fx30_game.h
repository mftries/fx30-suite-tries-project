/* Item DOOM do menu. O jogo (DOOM.BIN) e a fase (DOOM1.WAD, DOOM.WAD ou DOOM2.WAD) ficam na raiz do cartao exFAT ou do SSD;
 * a suite so le, copia para a RAM (/tmp_wbshd), confere e abre como processo separado. Nada vai para /setting.
 * Enquanto o jogo roda, a suite nao le teclas nem desenha avisos (g_game > 0).
 * O jogo marca em doom.lock o que travou (teclas e tela); se ele cair, game_rescue() desfaz. */
#pragma once
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include "fx30_doom_hash.h"
#define GAME_BIN  "/tmp_wbshd/doom.bin"
#define GAME_WAD  "/tmp_wbshd/doom.wad"
#define GAME_LOCK "/tmp_wbshd/doom.lock"
#define GAME_LOG  "/tmp_wbshd/fx30_doom.log"
static int g_game, g_game_go; /* pid do jogo; pedido para abrir quando o menu fechar */

/* Copia um arquivo da raiz do cartao para a RAM. 0 = ok */
static int game_copy(struct exbk_vol *v, const struct exbk_dirent *de, const char *to, int is_bin, uint8_t *buf) {
    uint32_t clu = de->first_clu;
    uint64_t off = 0, left = 0, rem = de->data_len, fnv = 0xcbf29ce484222325ULL;
    if (is_bin ? rem != DOOM_LEN : (rem < 4096u || rem > 24u * 1024u * 1024u)) return -1;
    int fd = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700), bad = fd < 0, first = 1;
    while (rem && !bad) {
        uint32_t n = rem < 262144u ? (uint32_t)rem : 262144u;
        bad = exbk_xfer(v, 0, &clu, de->no_fat_chain, &off, &left, buf, n) != 0 || write(fd, buf, n) != (ssize_t)n;
        if (is_bin) for (uint32_t i = 0; i < n; i++) fnv = (fnv ^ buf[i]) * 0x100000001b3ULL;
        else if (first) bad |= memcmp(buf, "IWAD", 4) != 0 || (uint64_t)rd32(buf + 8) + 16ULL * rd32(buf + 4) > de->data_len;
        first = 0;
        rem -= n;
    }
    if (fd >= 0 && close(fd) != 0) bad = 1;
    if (!bad && is_bin && fnv != DOOM_FNV) bad = 1;
    if (bad) (void)unlink(to);
    return bad ? -1 : 0;
}

/* 0 = pronto na RAM; 1 = arquivos nao achados; 2 = versao errada ou copia ruim; 3 = pouca RAM */
static int game_load(void) {
    static const char *const devs[] = { "/dev/nvme0n1", "/dev/sxs_blk0", "/dev/mmca", "/dev/mmcb", "/dev/sda" };
    static const char *const wads[] = { "DOOM1.WAD", "DOOM.WAD", "DOOM2.WAD" };
    int rc = 1;
    uint8_t *buf = NULL;
    if (posix_memalign((void **)&buf, 4096, 262144u) != 0) return 3;
    for (size_t i = 0; i < sizeof(devs) / sizeof(devs[0]) && rc != 0; i++) {
        struct exbk_vol v;
        struct exbk_dirent b, w;
        struct statvfs s;
        if (exbk_vol_open(devs[i], 0, &v) != 0) continue;
        int has = 0;
        if (exbk_find(&v, v.root_clu, 0, "DOOM.BIN", &b) == 0 && !b.is_dir)
            for (size_t k = 0; k < 3 && !has; k++) has = exbk_find(&v, v.root_clu, 0, wads[k], &w) == 0 && !w.is_dir;
        if (has) {
            if (statvfs("/tmp_wbshd", &s) == 0 && s.f_blocks &&
                (uint64_t)s.f_bavail * s.f_frsize < w.data_len + DOOM_LEN + (4u << 20)) rc = 3;
            else rc = (game_copy(&v, &b, GAME_BIN, 1, buf) == 0 && game_copy(&v, &w, GAME_WAD, 0, buf) == 0) ? 0 : 2;
        }
        exbk_vol_close(&v);
    }
    free(buf);
    if (rc) { (void)unlink(GAME_BIN); (void)unlink(GAME_WAD); }
    return rc;
}

static void game_start(int lang_en) {
    g_game_go = 0;
    (void)unlink(GAME_LOCK);
    int me = (int)getpid(), pid = (int)fork();
    if (pid == 0) {
        (void)prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != me) _exit(0);
        int fd = open("/proc/self/oom_score_adj", O_WRONLY); /* se faltar memoria, cai o jogo e nunca a camera */
        if (fd >= 0) { (void)!write(fd, "1000", 4); close(fd); }
        fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) (void)dup2(fd, 0);
        fd = open(GAME_LOG, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) { (void)dup2(fd, 1); (void)dup2(fd, 2); }
        for (int i = 3; i < 256; i++) close(i);
        execl(GAME_BIN, "doom", GAME_WAD, lang_en ? "en" : NULL, (char *)NULL);
        _exit(40);
    }
    g_game = pid > 0 ? pid : 0;
    log_msg(pid > 0 ? "DOOM aberto" : "DOOM: fork falhou");
}

/* Desfaz o que o jogo deixou travado. Saida normal: nada marcado, nada gravado. */
static int game_rescue(struct im_t *im) {
    uint8_t l[4096];
    int fd = open(GAME_LOCK, O_RDONLY | O_CLOEXEC), fixed = 0;
    ssize_t got = fd >= 0 ? read(fd, l, sizeof(l)) : 0;
    if (fd >= 0) close(fd);
    (void)unlink(GAME_LOCK);
    if (got != (ssize_t)sizeof(l) || im->fd_mem_rw < 0) return 0;
    const struct nav_state *nv = (const struct nav_state *)(const void *)l;
    const struct frz_state *fz = (const struct frz_state *)(const void *)(l + 2048);
    const uint8_t zero = 0;
    for (int i = -1; i < nv->n && i < 48; i++) {
        const uint8_t *r = l + offsetof(struct nav_state, r) + (size_t)(i < 0 ? 0 : i) * sizeof(nv->r[0]);
        uint64_t a = 0;
        uint8_t v = 0;
        if (i < 0) { if (fz->mine) a = fz->scr + 0x70ULL; }
        else if (r[offsetof(struct nav_state, r[0].mine) - offsetof(struct nav_state, r)]) { memcpy(&a, r, 8); a += 0x24ULL; }
        if (a >= 0x10000ULL && pread(im->fd_mem, &v, 1, (off_t)a) == 1 && v == 1u && pwrite(im->fd_mem_rw, &zero, 1, (off_t)a) == 1) fixed++;
    }
    return fixed;
}

/* Ultima linha do registro do jogo (RAM): o motivo de ele ter fechado */
static void game_why(char *out, size_t cap) {
    char b[600];
    int fd = open(GAME_LOG, O_RDONLY | O_CLOEXEC);
    ssize_t n = 0;
    *out = 0;
    if (fd < 0) return;
    off_t z = lseek(fd, 0, SEEK_END);
    (void)lseek(fd, z > 599 ? z - 599 : 0, SEEK_SET);
    n = read(fd, b, 599);
    close(fd);
    while (n > 0 && (uint8_t)b[n - 1] <= ' ') n--;
    if (n <= 0) return;
    b[n] = 0;
    char *l = strrchr(b, '\n'), *p = strrchr(b, '(');
    l = l ? l + 1 : b;
    if (strncmp(l, "[doom] fim", 10) == 0 && p > l) { l = p + 1; b[n - 1] = 0; }
    snprintf(out, cap, "%s", l);
}

/* Chamada a cada volta do laco; stop = a suite esta saindo. Retorna 1 enquanto o jogo roda. */
static int game_poll(struct im_t *im, int stop) {
    int st = 0, r = 0;
    char b[80], why[34];
    if (g_game <= 0) return 0;
    if (stop) (void)kill(g_game, SIGTERM);
    for (int t = 0; t < (stop ? 70 : 1); t++) {
        r = (int)waitpid(g_game, &st, WNOHANG);
        if (r != 0) break;
        if (stop) usleep(100000u);
    }
    if (r == 0) {
        if (!stop) return 1;
        (void)kill(g_game, SIGKILL);
        (void)waitpid(g_game, &st, 0);
    }
    g_game = 0;
    int fixed = game_rescue(im), rc = r < 0 ? 99 : WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    (void)unlink(GAME_BIN); (void)unlink(GAME_WAD);
    game_why(why, sizeof(why));
    snprintf(b, sizeof(b), "DOOM fechou rc=%d travas_desfeitas=%d %s", rc, fixed, why);
    log_msg(b);
    if (rc && !stop) { snprintf(b, sizeof(b), "DOOM %d: %s", rc, why); show_osd_toast(im, b, 0xF54Fu, 6000); }
    return 0;
}
