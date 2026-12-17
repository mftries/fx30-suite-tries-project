/* Sony ILME-FX30 (Ver. 6.01) — 100% RAM-Only Open Gate 3:2 3.8K (L5 + L16 + S16 + L19)
 * Zero writes to /usr, /setting, or NVRAM. Cold boot restores 100% factory stock.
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
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/ioctl.h>

#include "fx30_og38_tables.h"

#define RESULT_PATH        "/tmp_wbshd/readcheck_result.txt"
#define FX30_AVCAM_PHYS    0x401000000ULL
#define FX30_IMAGER_ADDR   0x013bd0d8u
#define FX30_CTRL_DRVPARAM 0x690u
#define FX30_REC_SZ        0x160u
#define CP_LO              0x00108000u
#define CP_HI              0x10000000u

static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline int bad_cp_ptr(uint32_t v) { return (v & 3u) || v < CP_LO || v >= CP_HI; }

typedef int (*osal_valloc_fn)(uint32_t qid, void **msg, uint32_t sz, uint32_t flag);
typedef int (*osal_snd_fn)(uint32_t qid, void *msg);
typedef int (*osal_snd_sync_fn)(uint32_t qid, void *msg);
typedef int (*osal_rcv_fn)(uint32_t qid, void **msg, uint32_t tmo);
typedef int (*osal_free_fn)(uint32_t qid, void *msg);
typedef int (*osal_set_src_fn)(void *msg, uint32_t src_qid);
typedef int (*osal_dyn_id_fn)(uint32_t cmd, uint32_t arg1, uintptr_t arg2);

struct uipc_t {
    void *h;
    osal_valloc_fn valloc; osal_snd_fn snd; osal_snd_sync_fn snd_sync; osal_rcv_fn rcv;
    osal_free_fn free_msg; osal_set_src_fn set_src; osal_dyn_id_fn dyn_id;
};

static int uipc_init(struct uipc_t *u) {
    memset(u, 0, sizeof(*u));
    u->h = dlopen("/usr/lib/libosal_uipc.so", RTLD_NOW | RTLD_GLOBAL);
    if (!u->h) return -1;
    u->valloc   = (osal_valloc_fn)dlsym(u->h, "osal_valloc_msg_wait");
    u->set_src  = (osal_set_src_fn)dlsym(u->h, "osal_set_msg_src");
    u->snd      = (osal_snd_fn)dlsym(u->h, "osal_snd_msg");
    u->snd_sync = (osal_snd_sync_fn)dlsym(u->h, "osal_snd_sync_msg");
    u->rcv      = (osal_rcv_fn)dlsym(u->h, "osal_rcv_msg_tmo");
    u->free_msg = (osal_free_fn)dlsym(u->h, "osal_free_msg");
    u->dyn_id   = (osal_dyn_id_fn)dlsym(u->h, "osal_dynamic_id");
    return (u->valloc && u->set_src && u->snd && u->snd_sync && u->rcv && u->free_msg && u->dyn_id) ? 0 : -2;
}

static uint64_t uipc_dmm_alloc(struct uipc_t *u, uint32_t sz, uint32_t *out_id) {
    uint32_t qid = 0;
    if (u->dyn_id(42u, 0x3du, (uintptr_t)&qid) != 0) return 0;
    void *msg = NULL;
    if (u->valloc(0x0061003cu, &msg, 40u, 1u) != 0 || !msg) { u->dyn_id(74u, 0u, (uintptr_t)qid); return 0; }
    u->set_src(msg, qid);
    uint8_t *m = (uint8_t *)msg; memset(m, 0, 40u);
    *(uint16_t *)(m + 0x00) = 0x20u; *(uint32_t *)(m + 0x04) = 0x192u;
    *(uint32_t *)(m + 0x0c) = 4000u; *(uint16_t *)(m + 0x14) = (uint16_t)sz; *(uint16_t *)(m + 0x16) = 1u;
    if (u->snd(0x0061003cu, msg) != 0) { u->free_msg(0x0061003cu, msg); u->dyn_id(74u, 0u, (uintptr_t)qid); return 0; }
    void *rep = NULL; uint64_t phys = 0;
    if (u->rcv(qid, &rep, 4000u) == 0 && rep) {
        uint8_t *r = (uint8_t *)rep;
        if (*(int16_t *)(r + 0x02) == 0 && sz <= *(uint32_t *)(r + 0x20)) {
            if (out_id) *out_id = *(uint32_t *)(r + 0x0c);
            phys = *(uint64_t *)(r + 0x18);
        }
        u->free_msg(qid, rep);
    }
    u->dyn_id(74u, 0u, (uintptr_t)qid);
    return phys;
}

static void uipc_dmm_free(struct uipc_t *u, uint32_t id) {
    if (!id) return;
    uint32_t qid = 0;
    if (u->dyn_id(42u, 0x3du, (uintptr_t)&qid) != 0) return;
    void *msg = NULL;
    if (u->valloc(0x0061003cu, &msg, 40u, 1u) != 0 || !msg) { u->dyn_id(74u, 0u, (uintptr_t)qid); return; }
    u->set_src(msg, qid);
    uint8_t *m = (uint8_t *)msg; memset(m, 0, 40u);
    *(uint16_t *)(m + 0x00) = 0x23u; *(uint32_t *)(m + 0x08) = id; *(uint16_t *)(m + 0x16) = 2u;
    if (u->snd(0x0061003cu, msg) == 0) {
        void *rep = NULL;
        if (u->rcv(qid, &rep, 4000u) == 0 && rep) u->free_msg(qid, rep);
    } else u->free_msg(0x0061003cu, msg);
    u->dyn_id(74u, 0u, (uintptr_t)qid);
}

static int sen_control_cache_cp(struct uipc_t *u, uint32_t dir, uint64_t cp_addr, uint32_t size) {
    void *msg = NULL;
    if (u->valloc(0x928a0770u, &msg, 0x150u, 1u) != 0 || !msg) return -1;
    uint8_t *m = (uint8_t *)msg;
    *(uint64_t *)(m + 0x18) = cp_addr;
    *(uint32_t *)(m + 0x20) = size;
    *(uint16_t *)(m + 0x26) = (dir != 0u) ? 1u : 0u;
    int rc = u->snd_sync(0x928a0770u, msg);
    int ok = (rc == 0 && m[1] == 1u);
    (void)u->free_msg(0x928a0770u, msg);
    return ok ? 0 : -1;
}

static int pcidma_xfer(struct uipc_t *u, int fd_dma, uint8_t dir, uint32_t cp_addr, uint64_t dmm_phys, uint32_t sz) {
    if (dir != 0u || cp_addr < 0x12000000u) {
        if (sen_control_cache_cp(u, dir, (uint64_t)cp_addr, sz) != 0) return -2;
    }
    struct { uint8_t b0, b1, dir, b3; uint32_t size; uint64_t src, dst; } req = {
        0, 5, dir, 0, sz,
        (dir == 0u) ? (uint64_t)cp_addr : dmm_phys,
        (dir == 0u) ? dmm_phys : (uint64_t)cp_addr
    };
    return ioctl(fd_dma, 0x40185001UL, &req);
}

static int cp_read(struct uipc_t *u, int fd_dma, uint64_t dmm_phys, uint8_t *dmm_va, uint32_t cp_addr, void *out, uint32_t len) {
    uint32_t done = 0;
    while (done < len) {
        uint32_t cur = cp_addr + done, base = cur & ~63u, off = cur - base;
        uint32_t chunk = len - done, max_c = 0x1000u - off;
        if (chunk > max_c) chunk = max_c;
        uint32_t xfer = (off + chunk + 63u) & ~63u;
        if (pcidma_xfer(u, fd_dma, 0u, base, dmm_phys, xfer) != 0) return -2;
        __asm__ volatile("dsb sy" ::: "memory");
        memcpy((uint8_t *)out + done, dmm_va + off, chunk);
        done += chunk;
    }
    return 0;
}

static int cp_write(struct uipc_t *u, int fd_dma, uint64_t dmm_phys, uint8_t *dmm_va, uint32_t cp_addr, const void *in, uint32_t len) {
    uint32_t done = 0;
    while (done < len) {
        uint32_t cur = cp_addr + done, base = cur & ~63u, off = cur - base;
        uint32_t chunk = len - done, max_c = 0x1000u - off;
        if (chunk > max_c) chunk = max_c;
        uint32_t xfer = (off + chunk + 63u) & ~63u;
        if (off != 0u || chunk != xfer) {
            if (pcidma_xfer(u, fd_dma, 0u, base, dmm_phys, xfer) != 0) return -1;
            __asm__ volatile("dsb sy" ::: "memory");
        }
        memcpy(dmm_va + off, (const uint8_t *)in + done, chunk);
        __asm__ volatile("dsb sy" ::: "memory");
        if (pcidma_xfer(u, fd_dma, 1u, base, dmm_phys, xfer) != 0) return -2;
        done += chunk;
    }
    return 0;
}

static int apply_og38_cp(struct uipc_t *u, int fd_dma, uint64_t dmm_phys, uint8_t *dmm_va, char *diag, size_t dcap) {
    uint8_t b24[24];
    if (cp_read(u, fd_dma, dmm_phys, dmm_va, FX30_IMAGER_ADDR, b24, 4u) != 0) { snprintf(diag, dcap, "L5:rd_imager"); return -1; }
    uint32_t ctrl = rd32(b24);
    if (bad_cp_ptr(ctrl) || cp_read(u, fd_dma, dmm_phys, dmm_va, ctrl + FX30_CTRL_DRVPARAM, b24, 4u) != 0) { snprintf(diag, dcap, "L5:bad_ctrl"); return -2; }
    uint32_t obj = rd32(b24);
    if (bad_cp_ptr(obj) || cp_read(u, fd_dma, dmm_phys, dmm_va, obj, b24, 24u) != 0) { snprintf(diag, dcap, "L5:bad_obj"); return -3; }
    uint32_t count = rd32(b24 + 4), ids = rd32(b24 + 8), base = rd32(b24 + 16);
    if (count == 0 || count > 64 || bad_cp_ptr(ids) || bad_cp_ptr(base)) { snprintf(diag, dcap, "L5:bad_hdr"); return -4; }
    uint8_t idbuf[64 * 4];
    if (cp_read(u, fd_dma, dmm_phys, dmm_va, ids, idbuf, count * 4u) != 0) { snprintf(diag, dcap, "L5:rd_ids"); return -5; }
    uint32_t rec_addrs[N_RECS];
    for (uint32_t r = 0; r < N_RECS; r++) {
        uint32_t idx = 0xff;
        for (uint32_t i = 0; i < count; i++) if (rd32(idbuf + i * 4u) == rec_modes[r] && idx == 0xff) idx = i;
        if (idx == 0xff) { snprintf(diag, dcap, "L5:mode_missing"); return -6; }
        rec_addrs[r] = base + idx * FX30_REC_SZ;
    }
    uint8_t rbuf[N_RECS][FX30_REC_SZ];
    for (uint32_t r = 0; r < N_RECS; r++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, rec_addrs[r], rbuf[r], FX30_REC_SZ) != 0) { snprintf(diag, dcap, "L5:rd_rec"); return -7; }
    int fits = 0, variant = -1;
    for (int v = 0; v < REC_VARIANTS; v++) {
        int all_ok = 1;
        for (uint32_t r = 0; r < N_RECS && all_ok; r++) {
            int st = 1, ch = 1;
            for (uint32_t k = 0; k < REC_BYTES; k++) {
                uint8_t b = rbuf[r][rec_offs[k]];
                if (b != rec_stock[r][v][k]) st = 0;
                if (b != rec_new[r][v][k]) ch = 0;
            }
            if (!st && !ch) all_ok = 0;
        }
        if (all_ok) { fits++; variant = v; }
    }
    if (fits != 1) { snprintf(diag, dcap, "L5:fits=%d", fits); return -8; }

    uint8_t *tmp = (uint8_t *)malloc(4096);
    if (!tmp) return -9;
    size_t n_l5 = sizeof(l5_cp_sites) / sizeof(l5_cp_sites[0]);
    for (size_t i = 0; i < n_l5; i++) {
        const struct og_cp_site *s = &l5_cp_sites[i];
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, (uint32_t)s->address, tmp, s->length) != 0 ||
            (memcmp(tmp, s->stock, s->length) != 0 && memcmp(tmp, s->changed, s->length) != 0)) { free(tmp); snprintf(diag, dcap, "L5:site%zu", i); return -10; }
    }
    size_t n_l16g = sizeof(l16_guards) / sizeof(l16_guards[0]);
    for (size_t i = 0; i < n_l16g; i++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, l16_guards[i].address, tmp, l16_guards[i].len) != 0 ||
            memcmp(tmp, l16_guards[i].bytes, l16_guards[i].len) != 0) { free(tmp); snprintf(diag, dcap, "L16:guard%zu", i); return -12; }
    size_t n_l16w = sizeof(l16_words) / sizeof(l16_words[0]);
    for (size_t i = 0; i < n_l16w; i++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, l16_words[i].address, tmp, 4u) != 0 ||
            (memcmp(tmp, l16_words[i].stock, 4u) != 0 && memcmp(tmp, l16_words[i].changed, 4u) != 0)) { free(tmp); snprintf(diag, dcap, "L16:word%zu", i); return -13; }
    size_t n_s16g = sizeof(s16_guards) / sizeof(s16_guards[0]);
    for (size_t i = 0; i < n_s16g; i++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, s16_guards[i].address, tmp, s16_guards[i].len) != 0 ||
            memcmp(tmp, s16_guards[i].bytes, s16_guards[i].len) != 0) { free(tmp); snprintf(diag, dcap, "S16:guard%zu", i); return -14; }
    size_t n_s16w = sizeof(s16_words) / sizeof(s16_words[0]);
    for (size_t i = 0; i < n_s16w; i++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, s16_words[i].address, tmp, 4u) != 0 ||
            (memcmp(tmp, s16_words[i].stock, 4u) != 0 && memcmp(tmp, s16_words[i].changed, 4u) != 0)) { free(tmp); snprintf(diag, dcap, "S16:word%zu", i); return -15; }

    for (size_t i = 0; i < n_l5; i++)
        if (cp_write(u, fd_dma, dmm_phys, dmm_va, (uint32_t)l5_cp_sites[i].address, l5_cp_sites[i].changed, l5_cp_sites[i].length) != 0) { free(tmp); snprintf(diag, dcap, "L5:wr%zu", i); return -16; }
    for (uint32_t r = 0; r < N_RECS; r++) {
        for (uint32_t k = 0; k < REC_BYTES; k++) rbuf[r][rec_offs[k]] = rec_new[r][variant][k];
        if (cp_write(u, fd_dma, dmm_phys, dmm_va, rec_addrs[r], rbuf[r], FX30_REC_SZ) != 0) { free(tmp); snprintf(diag, dcap, "L5:wrec%u", r); return -17; }
    }
    for (size_t i = 0; i < n_l16w; i++)
        if (cp_write(u, fd_dma, dmm_phys, dmm_va, l16_words[i].address, l16_words[i].changed, 4u) != 0) { free(tmp); snprintf(diag, dcap, "L16:wr%zu", i); return -18; }
    for (size_t i = 0; i < n_s16w; i++)
        if (cp_write(u, fd_dma, dmm_phys, dmm_va, s16_words[i].address, s16_words[i].changed, 4u) != 0) { free(tmp); snprintf(diag, dcap, "S16:wr%zu", i); return -19; }

    free(tmp);
    snprintf(diag, dcap, "CP_OK(var=%s,L5=%zu+5,L16=%zu,S16=%zu)", rec_variant_name[variant], n_l5, n_l16w, n_s16w);
    return 0;
}

static int apply_og38_mp(int fd_devmem, char *diag, size_t dcap) {
    DIR *d = opendir("/proc");
    if (!d) { snprintf(diag, dcap, "L19:proc_err"); return -1; }
    int pid = -1; struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char p[64], cmd[128]; snprintf(p, sizeof(p), "/proc/%s/cmdline", de->d_name);
        int fd = open(p, O_RDONLY); if (fd < 0) continue;
        ssize_t n = read(fd, cmd, sizeof(cmd) - 1); close(fd);
        if (n > 0) { cmd[n] = 0; if (strstr(cmd, "im.elf")) { pid = atoi(de->d_name); break; } }
    }
    closedir(d);
    if (pid < 0) { snprintf(diag, dcap, "L19:no_im"); return -2; }

    uint64_t libmpr = 0;
    char mp[64], line[512]; snprintf(mp, sizeof(mp), "/proc/%d/maps", pid);
    FILE *fp = fopen(mp, "r"); if (!fp) { snprintf(diag, dcap, "L19:maps_err"); return -3; }
    while (fgets(line, sizeof(line), fp)) {
        unsigned long long st = 0;
        if (sscanf(line, "%llx-", &st) == 1 && !libmpr && strstr(line, "libmpr.so")) { libmpr = (uint64_t)st; break; }
    }
    fclose(fp);
    if (!libmpr) { snprintf(diag, dcap, "L19:no_libmpr"); return -4; }

    snprintf(mp, sizeof(mp), "/proc/%d/mem", pid);
    int fd_mem = open(mp, O_RDWR);
    if (fd_mem < 0) { snprintf(diag, dcap, "L19:mem_err"); return -5; }

    void *avm = mmap(NULL, MP_AV_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd_devmem, (off_t)(FX30_AVCAM_PHYS + MP_AV_FIRST));
    if (avm == MAP_FAILED) { close(fd_mem); snprintf(diag, dcap, "L19:av_mmap"); return -6; }
    uint8_t *av = (uint8_t *)avm;
    size_t n_av = sizeof(l19_av) / sizeof(l19_av[0]);
    for (size_t i = 0; i < n_av; i++) {
        const struct og_mp_site *s = &l19_av[i]; uint32_t o = s->off - (uint32_t)MP_AV_FIRST;
        if (s->kind == 0) {
            if (memcmp(av + o, s->stock, s->len) != 0) { munmap(avm, MP_AV_BYTES); close(fd_mem); snprintf(diag, dcap, "L19:av_g%zu", i); return -7; }
        } else {
            if (memcmp(av + o, s->stock, s->len) != 0 && memcmp(av + o, s->changed, s->len) != 0) { munmap(avm, MP_AV_BYTES); close(fd_mem); snprintf(diag, dcap, "L19:av_s%zu", i); return -8; }
        }
    }
    size_t n_lm = sizeof(l19_lm) / sizeof(l19_lm[0]); uint8_t b16[16];
    for (size_t i = 0; i < n_lm; i++) {
        const struct og_mp_site *s = &l19_lm[i];
        if (pread(fd_mem, b16, s->len, (off_t)(libmpr + s->off)) != (ssize_t)s->len) { munmap(avm, MP_AV_BYTES); close(fd_mem); snprintf(diag, dcap, "L19:lm_rd%zu", i); return -9; }
        if (s->kind == 0) {
            if (memcmp(b16, s->stock, s->len) != 0) { munmap(avm, MP_AV_BYTES); close(fd_mem); snprintf(diag, dcap, "L19:lm_g%zu", i); return -10; }
        } else {
            if (memcmp(b16, s->stock, s->len) != 0 && memcmp(b16, s->changed, s->len) != 0) { munmap(avm, MP_AV_BYTES); close(fd_mem); snprintf(diag, dcap, "L19:lm_s%zu", i); return -11; }
        }
    }
    for (size_t i = 0; i < n_av; i++) if (l19_av[i].kind == 1) memcpy(av + (l19_av[i].off - (uint32_t)MP_AV_FIRST), l19_av[i].changed, l19_av[i].len);
    __asm__ volatile("dsb sy" ::: "memory");
    for (size_t i = 0; i < n_lm; i++) if (l19_lm[i].kind == 1) (void)pwrite(fd_mem, l19_lm[i].changed, l19_lm[i].len, (off_t)(libmpr + l19_lm[i].off));

    munmap(avm, MP_AV_BYTES);
    close(fd_mem);
    snprintf(diag, dcap, "MP_OK(av=%zu,lm=%zu)", n_av, n_lm);
    return 0;
}

__attribute__((constructor))
static void ram_og38_init(void) {
    int fd = open(RESULT_PATH, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return;

    char d_cp[128] = "skip", d_mp[128] = "skip";
    int rc_cp = -99, rc_mp = -99;

    struct uipc_t u;
    int fd_devmem = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd_devmem >= 0 && uipc_init(&u) == 0) {
        uint32_t did = 0; uint64_t dp = uipc_dmm_alloc(&u, 0x1000u, &did);
        int fd_dma = (dp && did) ? open("/dev/pcidma", O_RDWR) : -1;
        void *dm = MAP_FAILED; uint8_t *dva = NULL; size_t dlen = 0;
        if (fd_dma >= 0) {
            uint64_t pg = dp & ~0xFFFULL, po = dp - pg;
            dlen = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
            dm = mmap(NULL, dlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_devmem, (off_t)pg);
            if (dm != MAP_FAILED) dva = (uint8_t *)dm + po;
        }
        if (dva) {
            rc_cp = apply_og38_cp(&u, fd_dma, dp, dva, d_cp, sizeof(d_cp));
            if (rc_cp == 0) rc_mp = apply_og38_mp(fd_devmem, d_mp, sizeof(d_mp));
        } else {
            snprintf(d_cp, sizeof(d_cp), "dmm_alloc_fail");
        }
        if (dm != MAP_FAILED) munmap(dm, dlen);
        if (fd_dma >= 0) close(fd_dma);
        if (did) uipc_dmm_free(&u, did);
    }
    if (fd_devmem >= 0) close(fd_devmem);

    char out[768];
    int ok = (rc_cp == 0 && rc_mp == 0);
    int n = snprintf(
        out, sizeof(out),
        "readcheck 1 level 1930\neuid %d\n"
        "== FX30 6.01 RAM-Only Open Gate 3:2 3.8K (ZERO flash writes) ==\n"
        "OG38_CP: rc=%d (%s)\n"
        "OG38_MP: rc=%d (%s)\n"
        "OUTCOME: %s\n"
        "== done, bytes written before this line: 260\n",
        (int)geteuid(), rc_cp, d_cp, rc_mp, d_mp, ok ? "RAM_OG38_OK" : "RAM_OG38_FAIL"
    );
    if (n > 0) (void)write(fd, out, (size_t)n);
    close(fd);
}
