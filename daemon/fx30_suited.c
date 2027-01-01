/* Sony ILME-FX30 (Ver. 6.01) Permanent Suite Daemon (/setting/fx30_suited)
 * Lean build: Open Gate 3:2 3.8K (3840x2560) + USB-C 3.0 SSD (Slot 2) ONLY (no Scopes!)
 *
 * Modules (100% RAM patches at runtime; zero Sony ELF binaries modified on flash):
 *   1. Open Gate 3:2 3.8K (3840x2560): L5 (ogsq_fx30_v2) + L16 + L19 + S16 (ZERO NVRAM writes!)
 *      - Live ON/OFF toggle via 1.2s Focus Mag (button 5 / C5, key 0x7049) hold; saved in /setting/fx30_og_mode.dat
 *      - Live-view refresh via 1.0s Center (ENTER, key 0x1ac) hold (synthesizes PLAY -> live-view reload)
 *   2. USB-C 3.0 SSD (Slot 2): on-demand arm via 1.5s Trash/C4 hold (key 0x1f8) + auto-detect toast (/dev/sda)
 *
 * SD card overrides (checked on startup):
 *   - FX30_SUITE.OFF -> exits immediately (100% factory stock)
 *   - FX30_OG.OFF    -> skips Open Gate 3.8K (keeps USB-C SSD active)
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
#include <signal.h>
#include <time.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/resource.h>

#include "og_usb_ssd.h"
#include "fx30_og38_tables.h"
#include "fx30_og57_tables.h"
#include "fx30_pb32_p29.h"
#include "fx30_p29_hash.h"
#include "fx30_raw_mod.h"
#include "fx30_exfat_backup.h"
#include "fx30_ssd_auto.h"

/* Verified FX30 6.01 addresses */
#define FX30_LIBOBJ_INFRA_PTR_OFF  0x002cde48ULL
#define FX30_LIBOBJ_GRM_PTR_OFF    0x002ce528ULL
#define FX30_AVCAM_PHYS            0x401000000ULL
#define FX30_IMAGER_ADDR           0x013bd0d8u
#define FX30_CTRL_DRVPARAM         0x690u
#define FX30_REC_SZ                0x160u
#define FX30_KEY_UP                0x00000003u
#define FX30_KEY_LEFT              0x00000015u
#define FX30_KEY_DOWN              0x00000030u
#define FX30_KEY_MENU              0x000001abu
#define FX30_KEY_ENTER             0x000001acu
#define FX30_KEY_RIGHT             0x000001afu
#define FX30_KEY_PLAY              0x000001f7u
#define FX30_KEY_DELETE            0x000001f8u
#define FX30_KEY_C5                0x00007049u

#define CP_LO          0x00108000u
#define CP_HI          0x10000000u
#define OSD_W          640u
#define OSD_H          480u
#define OSD_BYTES      (OSD_W * OSD_H * 2u)

#define PID_PATH       "/tmp_wbshd/fx30_suited.pid"
#define LOG_PATH       "/tmp_wbshd/fx30_suited.log"
#define BOOT_LOG_PATH  "/setting/fx30_boot.log"
#define OG_MODE_PATH   "/setting/fx30_og_mode.dat"
#define LANG_PATH      "/setting/fx30_lang.dat"
#define SC_PATH        "/tmp_wbshd/fx30_suite_selfcheck.txt"

static volatile sig_atomic_t g_quit = 0;
static void on_sig(int s) { (void)s; g_quit = 1; }

static uint64_t mono_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void dcache_clean_range(const void *ptr, size_t len) {
    uintptr_t p = (uintptr_t)ptr & ~63UL, end = (uintptr_t)ptr + len;
    while (p < end) { __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory"); p += 64UL; }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void log_msg(const char *s) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    fprintf(f, "[%llu ms] %s\n", (unsigned long long)(mono_us() / 1000ULL), s);
    fclose(f);
}
static void write_boot_status(const char *s) {
    FILE *f = fopen(BOOT_LOG_PATH, "w");
    if (!f) return;
    fprintf(f, "[%llu ms] %s\n", (unsigned long long)(mono_us() / 1000ULL), s);
    fclose(f);
}

static int og_mode_load(void) {
    FILE *f = fopen(OG_MODE_PATH, "r");
    if (!f) return 1; /* default ON */
    int v = 1;
    if (fscanf(f, "%d", &v) != 1) v = 1;
    fclose(f);
    return (v != 0) ? 1 : 0;
}
static void og_mode_save(int on) {
    int fd = open(OG_MODE_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    const char *s = on ? "1\n" : "0\n";
    (void)write(fd, s, 2);
    (void)fsync(fd);
    close(fd);
}
/* 0 = PT-BR, 1 = EN */
static int lang_load(void) {
    FILE *f = fopen(LANG_PATH, "r");
    if (!f) return 0;
    int v = 0;
    if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return (v != 0) ? 1 : 0;
}
static void lang_save(int en) {
    int fd = open(LANG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    const char *s = en ? "1\n" : "0\n";
    (void)write(fd, s, 2);
    (void)fsync(fd);
    close(fd);
}

static int file_exists(const char *p) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) return 0;
    close(fd);
    return 1;
}
static int sd_override_present(const char *fname) {
    static const char *const dirs[] = { "/image_msa", "/image_msb", "/mnt/sd0", "/mnt/sd1", "/setting" };
    char p[256];
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        snprintf(p, sizeof(p), "%s/%s", dirs[i], fname);
        if (file_exists(p)) return 1;
    }
    return 0;
}

/* ---- Sony UIPC + CP-B DMA ---- */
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

static int pcidma_xfer_fd(struct uipc_t *u, int fd_dma, uint8_t dir, uint32_t cp_addr, uint64_t dmm_phys, uint32_t sz) {
    if (fd_dma < 0) return -1;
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
        if (pcidma_xfer_fd(u, fd_dma, 0u, base, dmm_phys, xfer) != 0) return -2;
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
            if (pcidma_xfer_fd(u, fd_dma, 0u, base, dmm_phys, xfer) != 0) return -1;
            __asm__ volatile("dsb sy" ::: "memory");
        }
        memcpy(dmm_va + off, (const uint8_t *)in + done, chunk);
        __asm__ volatile("dsb sy" ::: "memory");
        if (pcidma_xfer_fd(u, fd_dma, 1u, base, dmm_phys, xfer) != 0) return -2;
        done += chunk;
    }
    return 0;
}

/* ---- im.elf attach + Trash (C4), Focus Mag (C5), Center (ENTER) + One-Shot OSD Toast Pill ---- */
struct im_t {
    int pid, fd_mem, fd_mem_rw, fd_devmem;
    uint64_t libobj_base, libmpr_base;
    uint64_t del_addrs[8]; int del_cnt;
    uint64_t c5_addrs[8];  int c5_cnt;
    uint64_t ent_addrs[8]; int ent_cnt;
    uint64_t up_va, dn_va, lt_va, rt_va, mn_va, ok_va, dl_va;
    uint64_t ui_node, play_entry;
    uint32_t ui_qid28, ui_qid38;
};
static int im_r32(struct im_t *im, uint64_t a, uint32_t *o) { return pread(im->fd_mem, o, 4, (off_t)a) == 4 ? 0 : -1; }
static int im_r64(struct im_t *im, uint64_t a, uint64_t *o) { return pread(im->fd_mem, o, 8, (off_t)a) == 8 ? 0 : -1; }

static int im_attach(struct im_t *im) {
    DIR *d = opendir("/proc");
    if (!d) return -1;
    int pid = -1; struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char p[64], cmd[128]; snprintf(p, sizeof(p), "/proc/%s/cmdline", de->d_name);
        int fd = open(p, O_RDONLY); if (fd < 0) continue;
        ssize_t n = read(fd, cmd, sizeof(cmd) - 1); close(fd);
        if (n > 0) { cmd[n] = 0; if (strstr(cmd, "im.elf")) { pid = atoi(de->d_name); break; } }
    }
    closedir(d);
    if (pid < 0) return -2;
    im->pid = pid;
    char mp[64], line[512];
    snprintf(mp, sizeof(mp), "/proc/%d/maps", pid);
    FILE *fp = fopen(mp, "r");
    if (!fp) return -3;
    while (fgets(line, sizeof(line), fp)) {
        unsigned long long st = 0;
        if (sscanf(line, "%llx-", &st) == 1) {
            if (!im->libobj_base && strstr(line, "libObj.so")) im->libobj_base = (uint64_t)st;
            if (!im->libmpr_base && strstr(line, "libmpr.so")) im->libmpr_base = (uint64_t)st;
        }
    }
    fclose(fp);
    snprintf(mp, sizeof(mp), "/proc/%d/mem", pid);
    im->fd_mem = open(mp, O_RDONLY);
    im->fd_mem_rw = open(mp, O_RDWR);
    im->fd_devmem = open("/dev/mem", O_RDWR | O_SYNC);
    return (im->fd_mem >= 0 && im->fd_devmem >= 0 && im->libobj_base && im->libmpr_base) ? 0 : -4;
}

static void im_find_keys(struct im_t *im) {
    im->del_cnt = 0; im->c5_cnt = 0; im->ent_cnt = 0;
    im->up_va = im->dn_va = im->lt_va = im->rt_va = im->mn_va = im->ok_va = im->dl_va = 0;
    im->ui_node = 0; im->play_entry = 0; im->ui_qid28 = 0; im->ui_qid38 = 0;
    uint64_t infra = 0, node = 0;
    if (im_r64(im, im->libobj_base + FX30_LIBOBJ_INFRA_PTR_OFF, &infra) != 0 || infra < 0x10000ULL) return;
    if (im_r64(im, infra + 0xf0ULL, &node) != 0) return;
    for (int hop = 0; hop < 64 && node >= 0x10000ULL; hop++) {
        uint32_t cnt = 0; uint64_t arr = 0, next = 0;
        if (im_r64(im, node, &next) != 0 || im_r32(im, node + 0x40ULL, &cnt) != 0 ||
            im_r64(im, node + 0x48ULL, &arr) != 0) break;
        if (cnt > 0 && cnt <= 4096 && arr >= 0x10000ULL) {
            uint8_t chunk[32 * 0x50];
            uint64_t node_play = 0;
            uint64_t u_up = 0, u_dn = 0, u_lt = 0, u_rt = 0, u_mn = 0, u_ok = 0, u_dl = 0;
            for (uint32_t i = 0; i < cnt; ) {
                uint32_t take = (cnt - i > 32u) ? 32u : (cnt - i);
                if (pread(im->fd_mem, chunk, take * 0x50u, (off_t)(arr + (uint64_t)i * 0x50ULL)) != (ssize_t)(take * 0x50u)) break;
                for (uint32_t j = 0; j < take; j++) {
                    uint32_t kc = rd32(chunk + j * 0x50u + 0x04u);
                    uint64_t ent = arr + (uint64_t)(i + j) * 0x50ULL;
                    uint64_t va = ent + 0x14ULL;
                    if (kc == FX30_KEY_DELETE && im->del_cnt < 8) im->del_addrs[im->del_cnt++] = va;
                    if (kc == FX30_KEY_C5     && im->c5_cnt  < 8) im->c5_addrs[im->c5_cnt++]   = va;
                    if (kc == FX30_KEY_ENTER  && im->ent_cnt < 8) im->ent_addrs[im->ent_cnt++] = va;
                    if (kc == FX30_KEY_PLAY && !node_play) node_play = ent;
                    if (cnt >= 100) {
                        if (kc == FX30_KEY_UP     && !u_up) u_up = va;
                        if (kc == FX30_KEY_DOWN   && !u_dn) u_dn = va;
                        if (kc == FX30_KEY_LEFT   && !u_lt) u_lt = va;
                        if (kc == FX30_KEY_RIGHT  && !u_rt) u_rt = va;
                        if (kc == FX30_KEY_MENU   && !u_mn) u_mn = va;
                        if (kc == FX30_KEY_ENTER  && !u_ok) u_ok = va;
                        if (kc == FX30_KEY_DELETE && !u_dl) u_dl = va;
                    }
                }
                i += take;
            }
            if (cnt >= 100 && node_play && !im->ui_node) {
                im->ui_node = node;
                im->play_entry = node_play;
                im->up_va = u_up; im->dn_va = u_dn; im->lt_va = u_lt; im->rt_va = u_rt;
                im->mn_va = u_mn; im->ok_va = u_ok; im->dl_va = u_dl;
                (void)im_r32(im, node + 0x28ULL, &im->ui_qid28);
                (void)im_r32(im, node + 0x38ULL, &im->ui_qid38);
            }
        }
        node = next;
    }
}

static int send_uipc_key(struct uipc_t *u, uint32_t key_code, uint32_t status) {
    const uint32_t dst_qid = 0x807a0020u; /* libObj.so INFRA_INPUT_TEST_CMD_CB_SEND_EVENT @ 0xd05e4 */
    const uint32_t src_qid = 0x807a018cu;
    void *msg = NULL;
    if (u->valloc(dst_qid, &msg, 0x14u, 1u) != 0 || !msg) return -2;
    u->set_src(msg, src_qid);
    uint32_t *p = (uint32_t *)msg;
    p[0] = key_code; /* key_code */
    p[1] = 0u;       /* sub_key_code */
    p[2] = status;   /* status: 1=down, 0=up */
    p[3] = 0u;       /* ex_info */
    p[4] = 0u;       /* from_type */
    if (u->snd(dst_qid, msg) != 0) { u->free_msg(dst_qid, msg); return -3; }
    return 0;
}

static int refresh_liveview_play_cycle(struct uipc_t *u, struct im_t *im) {
    (void)im;
    /* Tap 1: enter Playback (exits Movie pipeline) */
    int rc = send_uipc_key(u, FX30_KEY_PLAY, 1u);
    if (rc != 0) return rc;
    usleep(90000u);
    (void)send_uipc_key(u, FX30_KEY_PLAY, 0u);
    usleep(600000u);
    /* Tap 2: return to Live View (reloads sensor/recorder mode registers) */
    rc = send_uipc_key(u, FX30_KEY_PLAY, 1u);
    if (rc != 0) return rc - 10;
    usleep(90000u);
    (void)send_uipc_key(u, FX30_KEY_PLAY, 0u);
    return 0;
}

static int im_key_pressed(struct im_t *im, const uint64_t *addrs, int cnt) {
    for (int i = 0; i < cnt; i++) {
        uint32_t v = 0;
        if (im_r32(im, addrs[i], &v) == 0 && (v == 1u || v == 2u)) return 1;
    }
    return 0;
}

#include "fx30_navkeys.h"
#include "fx30_freeze.h"
static struct im_t *g_menu_im; /* menu aberto */
static void menu_panic(int s) { frz_release(); nav_panic(s); }
static int im_read_grm(struct im_t *im, uint64_t *op0, uint64_t *op1) {
    uint64_t grm = 0, scr = 0, s0 = 0, s1 = 0, p0 = 0, p1 = 0;
    if (im_r64(im, im->libobj_base + FX30_LIBOBJ_GRM_PTR_OFF, &grm) != 0 || grm < 0x10000ULL) return -1;
    if (im_r64(im, grm + 0x08ULL, &scr) != 0 || scr < 0x10000ULL) return -2;
    if (im_r64(im, scr + 0x60ULL, &s0) == 0 && s0 >= 0x10000ULL) (void)im_r64(im, s0 + 0x18ULL, &p0);
    if (im_r64(im, scr + 0x68ULL, &s1) == 0 && s1 >= 0x10000ULL) (void)im_r64(im, s1 + 0x18ULL, &p1);
    *op0 = p0; *op1 = p1;
    return (p0 >= 0x400000000ULL && p0 < 0x500000000ULL) ? 0 : -3;
}

/* Compact 5x7 font for clean 1-second OSD toast pill */
static const uint8_t *font5x7(char c) {
    static const struct { char ch; uint8_t r[7]; } t[] = {
        {'A',{0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}}, {'B',{0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e}},
        {'C',{0x0e,0x11,0x10,0x10,0x10,0x11,0x0e}}, {'D',{0x1c,0x12,0x11,0x11,0x11,0x12,0x1c}},
        {'E',{0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f}}, {'F',{0x1f,0x10,0x10,0x1e,0x10,0x10,0x10}},
        {'G',{0x0e,0x11,0x10,0x17,0x11,0x11,0x0f}}, {'H',{0x11,0x11,0x11,0x1f,0x11,0x11,0x11}},
        {'I',{0x0e,0x04,0x04,0x04,0x04,0x04,0x0e}}, {'J',{0x01,0x01,0x01,0x01,0x11,0x11,0x0e}},
        {'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}, {'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1f}},
        {'M',{0x11,0x1b,0x15,0x15,0x11,0x11,0x11}}, {'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
        {'O',{0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}}, {'P',{0x1e,0x11,0x11,0x1e,0x10,0x10,0x10}},
        {'Q',{0x0e,0x11,0x11,0x11,0x15,0x12,0x0d}}, {'R',{0x1e,0x11,0x11,0x1e,0x14,0x12,0x11}},
        {'S',{0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e}}, {'T',{0x1f,0x04,0x04,0x04,0x04,0x04,0x04}},
        {'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0e}}, {'V',{0x11,0x11,0x11,0x11,0x11,0x0a,0x04}},
        {'W',{0x11,0x11,0x11,0x15,0x15,0x1b,0x11}}, {'X',{0x11,0x11,0x0a,0x04,0x0a,0x11,0x11}},
        {'Y',{0x11,0x11,0x0a,0x04,0x04,0x04,0x04}}, {'Z',{0x1f,0x01,0x02,0x04,0x08,0x10,0x1f}},
        {'0',{0x0e,0x11,0x13,0x15,0x19,0x11,0x0e}}, {'1',{0x04,0x0c,0x04,0x04,0x04,0x04,0x0e}},
        {'2',{0x0e,0x11,0x01,0x06,0x08,0x10,0x1f}}, {'3',{0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e}},
        {'4',{0x02,0x06,0x0a,0x12,0x1f,0x02,0x02}}, {'5',{0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e}},
        {'6',{0x06,0x08,0x10,0x1e,0x11,0x11,0x0e}}, {'7',{0x1f,0x01,0x02,0x04,0x08,0x08,0x08}},
        {'8',{0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e}}, {'9',{0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c}},
        {':',{0x00,0x0c,0x0c,0x00,0x0c,0x0c,0x00}}, {'-',{0x00,0x00,0x00,0x1f,0x00,0x00,0x00}},
        {'.',{0x00,0x00,0x00,0x00,0x00,0x0c,0x0c}}, {'/',{0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
        {'[',{0x0e,0x08,0x08,0x08,0x08,0x08,0x0e}}, {']',{0x0e,0x02,0x02,0x02,0x02,0x02,0x0e}},
        {'(',{0x02,0x04,0x08,0x08,0x08,0x04,0x02}}, {')',{0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
        {'%',{0x18,0x19,0x02,0x04,0x08,0x13,0x03}}, {'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
        {'>',{0x10,0x08,0x04,0x02,0x04,0x08,0x10}}, {' ',{0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    };
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (t[i].ch == c) return t[i].r;
    return t[sizeof(t) / sizeof(t[0]) - 1].r;
}

static void show_osd_toast(struct im_t *im, const char *text, uint16_t border_px, int ms) {
    uint64_t p0 = 0, p1 = 0;
    if (im_read_grm(im, &p0, &p1) != 0) return;
    int mfd = open("/dev/mem", O_RDWR); if (mfd < 0) return;
    uint64_t pb0 = p0 & ~0xFFFULL, po0 = p0 - pb0;
    size_t l0 = (size_t)((po0 + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
    void *m0 = mmap(NULL, l0, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb0);
    void *m1 = MAP_FAILED; size_t l1 = 0; uint16_t *fb0 = NULL, *fb1 = NULL;
    if (m0 != MAP_FAILED) fb0 = (uint16_t *)((uintptr_t)m0 + (uintptr_t)po0);
    if (p1 && p1 != p0 && p1 >= 0x400000000ULL && p1 < 0x500000000ULL) {
        uint64_t pb1 = p1 & ~0xFFFULL, po1 = p1 - pb1;
        l1 = (size_t)((po1 + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
        m1 = mmap(NULL, l1, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb1);
        if (m1 != MAP_FAILED) fb1 = (uint16_t *)((uintptr_t)m1 + (uintptr_t)po1);
    }
    if (!fb0 && !fb1) { close(mfd); return; }

    const uint32_t by = 208u, bh = 56u, px0 = 80u, pw = 480u;
    const size_t bbytes = (size_t)bh * OSD_W * 2u;
    uint16_t *sv0 = (uint16_t *)malloc(bbytes), *sv1 = (uint16_t *)malloc(bbytes), *band = (uint16_t *)malloc(bbytes);
    if (sv0 && sv1 && band) {
        if (fb0) memcpy(sv0, fb0 + by * OSD_W, bbytes);
        if (fb1) memcpy(sv1, fb1 + by * OSD_W, bbytes);
        memcpy(band, fb0 ? sv0 : sv1, bbytes);
        for (uint32_t y = 0; y < bh; y++)
            for (uint32_t x = px0; x < px0 + pw; x++)
                band[y * OSD_W + x] = (y < 3u || y >= bh - 3u || x < px0 + 3u || x >= px0 + pw - 3u) ? border_px : 0x111eu;
        uint32_t tlen = (uint32_t)strlen(text), sc = 3u, adv = 18u;
        uint32_t tw = tlen ? (tlen * adv - sc) : 0u;
        uint32_t tx0 = (tw < pw) ? (px0 + (pw - tw) / 2u) : (px0 + 8u), ty0 = (bh - 21u) / 2u;
        for (uint32_t i = 0; i < tlen; i++) {
            const uint8_t *g = font5x7(text[i]); uint32_t cx = tx0 + i * adv;
            if (cx + 15u >= px0 + pw - 4u) break;
            for (uint32_t ry = 0; ry < 7u; ry++)
                for (uint32_t rx = 0; rx < 5u; rx++)
                    if (g[ry] & (0x10u >> rx))
                        for (uint32_t sy = 0; sy < sc; sy++)
                            for (uint32_t sx = 0; sx < sc; sx++)
                                band[(ty0 + ry * sc + sy) * OSD_W + (cx + rx * sc + sx)] = 0xffffu;
        }
        int iters = ms / 8; if (iters < 10) iters = 10;
        for (int t = 0; t < iters; t++) {
            if (fb0) { memcpy(fb0 + by * OSD_W, band, bbytes); dcache_clean_range(fb0 + by * OSD_W, bbytes); }
            if (fb1) { memcpy(fb1 + by * OSD_W, band, bbytes); dcache_clean_range(fb1 + by * OSD_W, bbytes); }
            usleep(8000u);
        }
        if (fb0) { memcpy(fb0 + by * OSD_W, sv0, bbytes); dcache_clean_range(fb0 + by * OSD_W, bbytes); }
        if (fb1) { memcpy(fb1 + by * OSD_W, sv1, bbytes); dcache_clean_range(fb1 + by * OSD_W, bbytes); }
    }
    free(sv0); free(sv1); free(band);
    if (m0 != MAP_FAILED) munmap(m0, l0);
    if (m1 != MAP_FAILED) munmap(m1, l1);
    close(mfd);
}

#include "fx30_og_extras.h"
#include "fx30_quality.h"

/* Extras do Open Gate (pixels quentes + HDMI 3:2). Falha aqui nao derruba o Open Gate; so fica no log.
 * FX30_DDX.OFF / FX30_HDMI32.OFF / FX30_FOCO.OFF no cartao desligam cada um. */
static void og_extras(struct uipc_t *u, int fd_dma, uint64_t dp, uint8_t *dva, int on) {
    char dd[48] = "", dh[48] = "", lb[128];
    int foc = focus_apply(u, fd_dma, dp, dva, (on && !sd_override_present("FX30_FOCO.OFF")) ? 1 : 2);
    (void)ddx_check_or_apply(u, fd_dma, dp, dva, (on && !sd_override_present("FX30_DDX.OFF")) ? 1 : 2, dd, sizeof(dd));
    (void)hdmi32_check_or_apply(u, fd_dma, dp, dva, (on && !sd_override_present("FX30_HDMI32.OFF")) ? 1 : 2, dh, sizeof(dh));
    snprintf(lb, sizeof(lb), "OG_EXTRAS on=%d %s %s FOCO=%d", on, dd, dh, foc);
    log_msg(lb);
}

/* ---- FX30 6.01 Open Gate 3.8K (L5 + L16 + S16 + L19) verifier & applier (RAM-only, 0 NVRAM) ---- */
static inline int bad_cp_ptr(uint32_t v) { return (v & 3u) || v < CP_LO || v >= CP_HI; }

static int og38_check_or_apply_cp(struct uipc_t *u, int fd_dma, uint64_t dmm_phys, uint8_t *dmm_va,
                                  int do_write, char *diag, size_t dcap) {
    uint8_t b24[24];
    if (cp_read(u, fd_dma, dmm_phys, dmm_va, FX30_IMAGER_ADDR, b24, 4u) != 0) { snprintf(diag, dcap, "L5:read_imager_err"); return -1; }
    uint32_t ctrl = rd32(b24);
    if (bad_cp_ptr(ctrl) || cp_read(u, fd_dma, dmm_phys, dmm_va, ctrl + FX30_CTRL_DRVPARAM, b24, 4u) != 0) { snprintf(diag, dcap, "L5:bad_ctrl=0x%x", ctrl); return -2; }
    uint32_t obj = rd32(b24);
    if (bad_cp_ptr(obj) || cp_read(u, fd_dma, dmm_phys, dmm_va, obj, b24, 24u) != 0) { snprintf(diag, dcap, "L5:bad_obj=0x%x", obj); return -3; }
    uint32_t count = rd32(b24 + 4), ids = rd32(b24 + 8), base = rd32(b24 + 16);
    if (count == 0 || count > 64 || bad_cp_ptr(ids) || bad_cp_ptr(base)) { snprintf(diag, dcap, "L5:bad_hdr cnt=%u", count); return -4; }
    uint8_t idbuf[64 * 4];
    if (cp_read(u, fd_dma, dmm_phys, dmm_va, ids, idbuf, count * 4u) != 0) { snprintf(diag, dcap, "L5:read_ids_err"); return -5; }
    uint32_t rec_addrs[N_RECS];
    for (uint32_t r = 0; r < N_RECS; r++) {
        uint32_t idx = 0xff;
        for (uint32_t i = 0; i < count; i++) if (rd32(idbuf + i * 4u) == rec_modes[r] && idx == 0xff) idx = i;
        if (idx == 0xff) { snprintf(diag, dcap, "L5:mode_missing_0x%x", rec_modes[r]); return -6; }
        rec_addrs[r] = base + idx * FX30_REC_SZ;
    }
    uint8_t rbuf[N_RECS][FX30_REC_SZ];
    for (uint32_t r = 0; r < N_RECS; r++)
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, rec_addrs[r], rbuf[r], FX30_REC_SZ) != 0) { snprintf(diag, dcap, "L5:read_rec_err"); return -7; }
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
    if (fits != 1) { snprintf(diag, dcap, "L5:variant_fits=%d", fits); return -8; }

    uint8_t *tmp = (uint8_t *)malloc(4096);
    if (!tmp) return -9;
    size_t n_l5 = sizeof(l5_cp_sites) / sizeof(l5_cp_sites[0]);
    for (size_t i = 0; i < n_l5; i++) {
        const struct og_cp_site *s = &l5_cp_sites[i];
        if (cp_read(u, fd_dma, dmm_phys, dmm_va, (uint32_t)s->address, tmp, s->length) != 0) { free(tmp); snprintf(diag, dcap, "L5:site%zu_rd", i); return -10; }
        if (memcmp(tmp, s->stock, s->length) != 0 && memcmp(tmp, s->changed, s->length) != 0) { free(tmp); snprintf(diag, dcap, "L5:site%zu_foreign", i); return -11; }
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

    if (do_write) {
        int to_og = (do_write == 1);
        for (size_t i = 0; i < n_l5; i++) {
            const uint8_t *src = to_og ? l5_cp_sites[i].changed : l5_cp_sites[i].stock;
            if (cp_write(u, fd_dma, dmm_phys, dmm_va, (uint32_t)l5_cp_sites[i].address, src, l5_cp_sites[i].length) != 0) { free(tmp); snprintf(diag, dcap, "L5:wr%zu", i); return -16; }
        }
        for (uint32_t r = 0; r < N_RECS; r++) {
            for (uint32_t k = 0; k < REC_BYTES; k++) rbuf[r][rec_offs[k]] = to_og ? rec_new[r][variant][k] : rec_stock[r][variant][k];
            if (cp_write(u, fd_dma, dmm_phys, dmm_va, rec_addrs[r], rbuf[r], FX30_REC_SZ) != 0) { free(tmp); snprintf(diag, dcap, "L5:wrec%u", r); return -17; }
        }
        for (size_t i = 0; i < n_l16w; i++) {
            const uint8_t *src = to_og ? l16_words[i].changed : l16_words[i].stock;
            if (cp_write(u, fd_dma, dmm_phys, dmm_va, l16_words[i].address, src, 4u) != 0) { free(tmp); snprintf(diag, dcap, "L16:wr%zu", i); return -18; }
        }
        for (size_t i = 0; i < n_s16w; i++) {
            const uint8_t *src = to_og ? s16_words[i].changed : s16_words[i].stock;
            if (cp_write(u, fd_dma, dmm_phys, dmm_va, s16_words[i].address, src, 4u) != 0) { free(tmp); snprintf(diag, dcap, "S16:wr%zu", i); return -19; }
        }
    }
    free(tmp);
    snprintf(diag, dcap, "CP_OK(var=%s,L5=%zu+5,L16=%zu,S16=%zu)", rec_variant_name[variant], n_l5, n_l16w, n_s16w);
    return 0;
}

static int og38_check_or_apply_mp(struct im_t *im, int do_write, char *diag, size_t dcap) {
    void *avm = mmap(NULL, MP_AV_BYTES, PROT_READ | (do_write ? PROT_WRITE : 0), MAP_SHARED,
                     im->fd_devmem, (off_t)(FX30_AVCAM_PHYS + MP_AV_FIRST));
    if (avm == MAP_FAILED) { snprintf(diag, dcap, "L19:av_mmap_err"); return -1; }
    uint8_t *av = (uint8_t *)avm;
    size_t n_av = sizeof(l19_av) / sizeof(l19_av[0]);
    for (size_t i = 0; i < n_av; i++) {
        const struct og_mp_site *s = &l19_av[i]; uint32_t o = s->off - (uint32_t)MP_AV_FIRST;
        if (s->kind == 0) {
            if (memcmp(av + o, s->stock, s->len) != 0) { munmap(avm, MP_AV_BYTES); snprintf(diag, dcap, "L19:av_guard%zu", i); return -2; }
        } else {
            if (memcmp(av + o, s->stock, s->len) != 0 && memcmp(av + o, s->changed, s->len) != 0) { munmap(avm, MP_AV_BYTES); snprintf(diag, dcap, "L19:av_site%zu", i); return -3; }
        }
    }
    size_t n_lm = sizeof(l19_lm) / sizeof(l19_lm[0]); uint8_t b16[16];
    for (size_t i = 0; i < n_lm; i++) {
        const struct og_mp_site *s = &l19_lm[i];
        if (pread(im->fd_mem, b16, s->len, (off_t)(im->libmpr_base + s->off)) != (ssize_t)s->len) { munmap(avm, MP_AV_BYTES); snprintf(diag, dcap, "L19:lm_rd%zu", i); return -4; }
        if (s->kind == 0) {
            if (memcmp(b16, s->stock, s->len) != 0) { munmap(avm, MP_AV_BYTES); snprintf(diag, dcap, "L19:lm_guard%zu", i); return -5; }
        } else {
            if (memcmp(b16, s->stock, s->len) != 0 && memcmp(b16, s->changed, s->len) != 0) { munmap(avm, MP_AV_BYTES); snprintf(diag, dcap, "L19:lm_site%zu", i); return -6; }
        }
    }
    if (do_write) {
        int to_og = (do_write == 1);
        for (size_t i = 0; i < n_av; i++) if (l19_av[i].kind == 1)
            memcpy(av + (l19_av[i].off - (uint32_t)MP_AV_FIRST), to_og ? l19_av[i].changed : l19_av[i].stock, l19_av[i].len);
        __asm__ volatile("dsb sy" ::: "memory");
        for (size_t i = 0; i < n_lm; i++) if (l19_lm[i].kind == 1 && im->fd_mem_rw >= 0)
            (void)pwrite(im->fd_mem_rw, to_og ? l19_lm[i].changed : l19_lm[i].stock, l19_lm[i].len, (off_t)(im->libmpr_base + l19_lm[i].off));
    }
    munmap(avm, MP_AV_BYTES);
    snprintf(diag, dcap, "MP_OK(av=%zu,lm=%zu)", n_av, n_lm);
    return 0;
}

/* ---- FX30 6.01 In-Camera 3:2 Playback (P29 / avdec8k_fx30_v1, 4 code words + 1 data word in av-cam.bin RAM) ---- */
static int pb32_p29_check_or_apply(int do_write, char *diag, size_t dcap) {
    int mfd = open("/dev/mem", do_write ? O_RDWR : O_RDONLY);
    if (mfd < 0) { snprintf(diag, dcap, "P29:devmem_err"); return -1; }
    int prot = PROT_READ | (do_write ? PROT_WRITE : 0);

    void *res = mmap(NULL, AD_ALIGN + 0x1000UL, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (res == MAP_FAILED) { close(mfd); snprintf(diag, dcap, "P29:res_err"); return -2; }
    uintptr_t base = ((uintptr_t)res + AD_ALIGN - 1UL) & ~(uintptr_t)(AD_ALIGN - 1UL);
    uintptr_t cva  = base + (uintptr_t)(AD_CODE_PAGE & (AD_ALIGN - 1UL));
    void *cm = mmap((void *)cva, 0x1000UL, prot, MAP_SHARED | MAP_FIXED, mfd, (off_t)(FX30_AVCAM_PHYS + AD_CODE_PAGE));
    if (cm == MAP_FAILED) { munmap(res, AD_ALIGN + 0x1000UL); close(mfd); snprintf(diag, dcap, "P29:code_mmap_err"); return -3; }
    void *dm = mmap(NULL, 0x1000UL, prot, MAP_SHARED, mfd, (off_t)(FX30_AVCAM_PHYS + AD_DATA_PAGE));
    if (dm == MAP_FAILED) { munmap(res, AD_ALIGN + 0x1000UL); close(mfd); snprintf(diag, dcap, "P29:data_mmap_err"); return -4; }

    uint8_t *code = (uint8_t *)cm, *data = (uint8_t *)dm;
    size_t nc = sizeof(ad_code) / sizeof(ad_code[0]);
    size_t nd = sizeof(ad_data) / sizeof(ad_data[0]);

    /* Verify entire 4 KB code page: FNV-1a 64 with the site bytes taken as stock (sites are checked right below) */
    uint64_t fnv = 0xcbf29ce484222325ULL;
    for (size_t k = 0; k < 0x1000UL; k++) {
        uint8_t v = code[k];
        for (size_t i = 0; i < nc; i++) {
            size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
            if (k >= so && k < so + 4u) { v = ad_code[i].stock[k - so]; break; }
        }
        fnv = (fnv ^ v) * 0x100000001b3ULL;
    }
    if (fnv != AD_CODE_PAGE_FNV) {
        munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
        snprintf(diag, dcap, "P29:code_guard"); return -5;
    }
    for (size_t i = 0; i < nc; i++) {
        size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
        if (memcmp(code + so, ad_code[i].stock, 4u) != 0 && memcmp(code + so, ad_code[i].changed, 4u) != 0) {
            munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
            snprintf(diag, dcap, "P29:code_site%zu", i); return -6;
        }
    }
    /* Verify data page guards and site */
    for (size_t i = 0; i < nd; i++) {
        size_t so = ad_data[i].off - (size_t)AD_DATA_PAGE;
        if (ad_data[i].kind == 0) {
            if (memcmp(data + so, ad_data[i].stock, ad_data[i].len) != 0) {
                munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
                snprintf(diag, dcap, "P29:data_guard%zu", i); return -7;
            }
        } else {
            if (memcmp(data + so, ad_data[i].stock, 4u) != 0 && memcmp(data + so, ad_data[i].changed, 4u) != 0) {
                munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
                snprintf(diag, dcap, "P29:data_site%zu", i); return -8;
            }
        }
    }

    if (do_write) {
        /* Code first: 4 aligned 32-bit stores + DC CVAU / IC IVAU */
        for (size_t i = 0; i < nc; i++) {
            size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
            uint32_t w = rd32(ad_code[i].changed);
            *(volatile uint32_t *)(code + so) = w;
        }
        __asm__ volatile("dsb ish" ::: "memory");
        for (size_t i = 0; i < nc; i++) {
            uintptr_t p = (uintptr_t)(code + (ad_code[i].off - (size_t)AD_CODE_PAGE));
            __asm__ volatile("dc cvau, %0" :: "r"(p) : "memory");
        }
        __asm__ volatile("dsb ish" ::: "memory");
        for (size_t i = 0; i < nc; i++) {
            uintptr_t p = (uintptr_t)(code + (ad_code[i].off - (size_t)AD_CODE_PAGE));
            __asm__ volatile("ic ivau, %0" :: "r"(p) : "memory");
        }
        __asm__ volatile("dsb ish\nisb" ::: "memory");

        /* Data last: 1 aligned 32-bit store + DC CVAU */
        for (size_t i = 0; i < nd; i++) {
            if (ad_data[i].kind != 1) continue;
            size_t so = ad_data[i].off - (size_t)AD_DATA_PAGE;
            uint32_t w = rd32(ad_data[i].changed);
            *(volatile uint32_t *)(data + so) = w;
            uintptr_t p = (uintptr_t)(data + so);
            __asm__ volatile("dc cvau, %0" :: "r"(p) : "memory");
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }

    munmap(dm, 0x1000UL);
    munmap(res, AD_ALIGN + 0x1000UL);
    close(mfd);
    snprintf(diag, dcap, "P29_OK(code=%zu,data=%zu)", nc, nd);
    return 0;
}

static int run_selfcheck(void) {
    FILE *f = fopen(SC_PATH, "w");
    int fail = 0;
    struct im_t im; memset(&im, 0, sizeof(im)); im.fd_mem = -1; im.fd_mem_rw = -1; im.fd_devmem = -1;
    int rc_im = im_attach(&im);
    if (rc_im == 0) im_find_keys(&im);
    if (f) fprintf(f, "1_IM_ATTACH: %s (pid=%d libObj=0x%llx libmpr=0x%llx del=%d c5=%d ent=%d q28=0x%x q38=0x%x)\n",
                   rc_im == 0 ? "PASS" : "FAIL", im.pid, (unsigned long long)im.libobj_base, (unsigned long long)im.libmpr_base,
                   im.del_cnt, im.c5_cnt, im.ent_cnt, im.ui_qid28, im.ui_qid38);
    if (rc_im != 0) fail++;

    struct uipc_t u; int rc_u = uipc_init(&u);
    uint32_t dmm_id = 0; uint64_t dmm_phys = (rc_u == 0) ? uipc_dmm_alloc(&u, 0x1000u, &dmm_id) : 0;
    int fd_dma = (dmm_phys && dmm_id) ? open("/dev/pcidma", O_RDWR) : -1;
    int fd_dmm = open("/dev/mem", O_RDWR | O_SYNC);
    void *dm = MAP_FAILED; uint8_t *dmm_va = NULL; size_t dm_len = 0;
    if (fd_dma >= 0 && fd_dmm >= 0) {
        uint64_t pg = dmm_phys & ~0xFFFULL, po = dmm_phys - pg;
        dm_len = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
        dm = mmap(NULL, dm_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)pg);
        if (dm != MAP_FAILED) dmm_va = (uint8_t *)dm + po;
    }
    if (f) fprintf(f, "2_UIPC_DMM_DMA: %s (dmm_phys=0x%llx id=0x%x)\n", dmm_va ? "PASS" : "FAIL", (unsigned long long)dmm_phys, dmm_id);
    if (!dmm_va) fail++;

    char d_cp[128] = "skip", d_mp[128] = "skip", d_ssd[160] = "skip";
    int rc_cp = dmm_va ? og38_check_or_apply_cp(&u, fd_dma, dmm_phys, dmm_va, 0, d_cp, sizeof(d_cp)) : -99;
    if (f) fprintf(f, "3_OG38_CP_GUARDS: %s (%s)\n", rc_cp == 0 ? "PASS" : "FAIL", d_cp);
    if (rc_cp != 0) fail++;

    int rc_mp = (rc_im == 0) ? og38_check_or_apply_mp(&im, 0, d_mp, sizeof(d_mp)) : -99;
    if (f) fprintf(f, "4_OG38_MP_GUARDS: %s (%s)\n", rc_mp == 0 ? "PASS" : "FAIL", d_mp);
    if (rc_mp != 0) fail++;

    int rc_ssd = (rc_im == 0) ? og_usb_ssd_selfcheck(im.pid, d_ssd, sizeof(d_ssd)) : -99;
    if (f) fprintf(f, "5_USB_SSD_CHECK: %s (%s)\n", rc_ssd == 0 ? "PASS" : "FAIL", d_ssd);
    if (rc_ssd != 0) fail++;

    char d_pb[128] = "skip";
    int rc_pb = pb32_p29_check_or_apply(0, d_pb, sizeof(d_pb));
    if (f) fprintf(f, "6_PB32_P29_GUARDS: %s (%s)\n", rc_pb == 0 ? "PASS" : "FAIL", d_pb);
    if (rc_pb != 0) fail++;

    char d_dx[48] = "skip", d_hd[48] = "skip";
    int rc_dx = dmm_va ? ddx_check_or_apply(&u, fd_dma, dmm_phys, dmm_va, 0, d_dx, sizeof(d_dx)) : -99;
    if (f) fprintf(f, "7_DDX_GUARDS: %s (%s)\n", rc_dx == 0 ? "PASS" : "FAIL", d_dx);
    if (rc_dx != 0) fail++;
    int rc_hd = dmm_va ? hdmi32_check_or_apply(&u, fd_dma, dmm_phys, dmm_va, 0, d_hd, sizeof(d_hd)) : -99;
    if (f) fprintf(f, "8_HDMI32_GUARDS: %s (%s)\n", rc_hd == 0 ? "PASS" : "FAIL", d_hd);
    if (rc_hd != 0) fail++;
    int rc_fo = dmm_va ? focus_apply(&u, fd_dma, dmm_phys, dmm_va, 0) : -99;
    if (f) fprintf(f, "9_FOCUS_3x2_GUARDS: %s (rc=%d)\n", rc_fo == 0 ? "PASS" : "FAIL", rc_fo);
    if (rc_fo != 0) fail++;
    int q6 = 0, qn = 0, qb = 0;
    int rc_6 = dmm_va ? hd6_apply(&u, fd_dma, dmm_phys, dmm_va, 0, &q6) : -99, rc_n = dmm_va ? nrd_apply(&u, fd_dma, dmm_phys, dmm_va, 0, &qn) : -99;
    void *qm = (rc_im == 0) ? mmap(NULL, MP_AV_BYTES, PROT_READ, MAP_SHARED, im.fd_devmem, (off_t)(FX30_AVCAM_PHYS + MP_AV_FIRST)) : MAP_FAILED;
    int rc_b = (qm != MAP_FAILED) ? hbr_mem((volatile uint8_t *)qm, 0, &qb) : -99;
    if (qm != MAP_FAILED) munmap(qm, MP_AV_BYTES);
    int q_ok = (rc_6 == 0 && rc_n == 0 && rc_b == 0);
    if (f) fprintf(f, "10_QUALITY_GUARDS: %s (HD6K rc=%d on=%d, NR rc=%d off=%d, BITRATE rc=%d on=%d)\n", q_ok ? "PASS" : "FAIL", rc_6, q6, rc_n, qn, rc_b, qb);
    if (!q_ok) fail++;
    /* So informa: sem isto o menu funciona como antes, com a camera vendo as teclas */
    im_find_keys(&im);
    int nv = (rc_im == 0) ? nav_resolve(&im) : 0;
    if (f) fprintf(f, "11_MENU_KEYS: %s (teclas=%d)\n", nv > 0 ? "PASS" : "INFO", nv);

    if (dm != MAP_FAILED) munmap(dm, dm_len);
    if (fd_dma >= 0) close(fd_dma);
    if (fd_dmm >= 0) close(fd_dmm);
    if (dmm_id) uipc_dmm_free(&u, dmm_id);
    if (im.fd_mem >= 0) close(im.fd_mem);
    if (im.fd_mem_rw >= 0) close(im.fd_mem_rw);
    if (im.fd_devmem >= 0) close(im.fd_devmem);

    if (f) { fprintf(f, "SELFCHECK_RESULT: %s (fails=%d)\n", fail == 0 ? "ALL_PASS" : "FAILED", fail); fclose(f); }
    return fail == 0 ? 0 : 1;
}

static void daemonize(void) {
    pid_t p = fork(); if (p > 0) _exit(0); if (p < 0) return;
    (void)setsid();
    p = fork(); if (p > 0) _exit(0);
    int nfd = open("/dev/null", O_RDWR);
    if (nfd >= 0) { dup2(nfd, 0); dup2(nfd, 1); dup2(nfd, 2); if (nfd > 2) close(nfd); }
}

/* ---- Aba QUALIDADE: Full HD do 6K, reducao de ruido, 200/300 Mbps (so RAM; some ao tirar a bateria) ---- */
#define Q_HD6 1
#define Q_NR  2
#define Q_HBR 4
static struct { int hd6, nr_off, hbr; } g_q;
/* mode: 0 = le o estado, 1 = liga (NR: desliga o ruido), 2 = volta ao de fabrica. 0 = ok, senao o bit que falhou. */
static int quality_set(struct uipc_t *u, struct im_t *im, int fd_dmm, int which, int mode) {
    int bad = 0;
    if (which & Q_HBR) {
        void *m = mmap(NULL, MP_AV_BYTES, PROT_READ | (mode ? PROT_WRITE : 0), MAP_SHARED,
                       im->fd_devmem, (off_t)(FX30_AVCAM_PHYS + MP_AV_FIRST));
        if (m == MAP_FAILED || hbr_mem((volatile uint8_t *)m, mode, &g_q.hbr) != 0) bad |= Q_HBR;
        if (m != MAP_FAILED) munmap(m, MP_AV_BYTES);
    }
    if (which & (Q_HD6 | Q_NR)) {
        uint32_t did = 0; uint64_t dp = uipc_dmm_alloc(u, 0x1000u, &did);
        int fd = (dp && did) ? open("/dev/pcidma", O_RDWR) : -1;
        void *dm = MAP_FAILED; size_t dlen = 0; uint64_t po = dp & 0xFFFULL;
        if (fd >= 0) {
            dlen = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
            dm = mmap(NULL, dlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)(dp - po));
        }
        if (dm != MAP_FAILED) {
            uint8_t *dva = (uint8_t *)dm + po;
            if ((which & Q_HD6) && hd6_apply(u, fd, dp, dva, mode, &g_q.hd6) != 0) bad |= Q_HD6;
            if ((which & Q_NR) && nrd_apply(u, fd, dp, dva, mode, &g_q.nr_off) != 0) bad |= Q_NR;
            munmap(dm, dlen);
        } else bad |= which & (Q_HD6 | Q_NR);
        if (fd >= 0) close(fd);
        if (did) uipc_dmm_free(u, did);
    }
    char lb[96]; snprintf(lb, sizeof(lb), "QUALIDADE which=%d mode=%d bad=%d hd6=%d nr_off=%d hbr=%d", which, mode, bad, g_q.hd6, g_q.nr_off, g_q.hbr);
    log_msg(lb);
    return bad;
}

static int apply_og_state(struct uipc_t *u, struct im_t *im, int fd_dmm, int write_mode,
                          char *d_cp, size_t ccap, char *d_mp, size_t mcap) {
    /* Full HD do 6K usa a leitura 16:9 do sensor: sai antes do Open Gate entrar */
    if (write_mode == 1 && g_q.hd6 && quality_set(u, im, fd_dmm, Q_HD6, 2) != 0) { snprintf(d_cp, ccap, "HD6K_OFF_ERR"); return 0; }
    uint32_t did = 0; uint64_t dp = uipc_dmm_alloc(u, 0x1000u, &did);
    int fd_dma = (dp && did) ? open("/dev/pcidma", O_RDWR) : -1;
    void *dm = MAP_FAILED; uint8_t *dva = NULL; size_t dlen = 0;
    if (fd_dma >= 0) {
        uint64_t pg = dp & ~0xFFFULL, po = dp - pg;
        dlen = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
        dm = mmap(NULL, dlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)pg);
        if (dm != MAP_FAILED) dva = (uint8_t *)dm + po;
    }
    int ok = 0;
    if (dva) {
        if (write_mode == 2) og_extras(u, fd_dma, dp, dva, 0);
        int rc_cp = og38_check_or_apply_cp(u, fd_dma, dp, dva, write_mode, d_cp, ccap);
        int rc_mp = og38_check_or_apply_mp(im, write_mode, d_mp, mcap);
        if (rc_cp == 0 && rc_mp == 0) ok = 1;
        if (ok && write_mode == 1) og_extras(u, fd_dma, dp, dva, 1);
    } else {
        snprintf(d_cp, ccap, "dmm_alloc_fail");
    }
    if (dm != MAP_FAILED) munmap(dm, dlen);
    if (fd_dma >= 0) close(fd_dma);
    if (did) uipc_dmm_free(u, did);
    return ok;
}

/* ---- 5.7K 3:2 (5760x3840) 100% VOLATILE RAM-ONLY (PR #48: ZERO writes to 0x0155d630 / NVRAM!) ---- */
static int og57_apply_mp(struct im_t *im, int enable, char *diag, size_t dcap) {
    int fd_av = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd_av < 0) { snprintf(diag, dcap, "av_open"); return -1; }
    size_t av_sz = 0x420000u;
    void *av_map = mmap(NULL, av_sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd_av, (off_t)FX30_AVCAM_PHYS);
    if (av_map == MAP_FAILED) { close(fd_av); snprintf(diag, dcap, "av_mmap"); return -2; }
    uint8_t *av = (uint8_t *)av_map;

    /* Verify all av-cam sites match stock (if enabling) or patched/stock (if disabling) */
    for (size_t i = 0; i < sizeof(og57_av) / sizeof(og57_av[0]); i++) {
        const struct og_mp_site *s = &og57_av[i];
        int is_old = (memcmp(av + s->off, s->stock, s->len) == 0);
        int is_new = (memcmp(av + s->off, s->changed, s->len) == 0);
        if (!is_old && !is_new) {
            munmap(av_map, av_sz); close(fd_av);
            snprintf(diag, dcap, "av57_mm_%zu", i); return -3;
        }
    }
    /* Verify all libmpr sites */
    uint8_t cur[16];
    for (size_t i = 0; i < sizeof(og57_lm) / sizeof(og57_lm[0]); i++) {
        const struct og_mp_site *s = &og57_lm[i];
        if (pread(im->fd_mem, cur, s->len, (off_t)(im->libmpr_base + s->off)) != (ssize_t)s->len) {
            munmap(av_map, av_sz); close(fd_av);
            snprintf(diag, dcap, "lm57_rd_%zu", i); return -4;
        }
        int is_old = (memcmp(cur, s->stock, s->len) == 0);
        int is_new = (memcmp(cur, s->changed, s->len) == 0);
        if (!is_old && !is_new) {
            munmap(av_map, av_sz); close(fd_av);
            snprintf(diag, dcap, "lm57_mm_%zu", i); return -5;
        }
    }
    /* Apply */
    for (size_t i = 0; i < sizeof(og57_av) / sizeof(og57_av[0]); i++) {
        const struct og_mp_site *s = &og57_av[i];
        memcpy(av + s->off, enable ? s->changed : s->stock, s->len);
    }
    msync(av_map, av_sz, MS_SYNC);
    munmap(av_map, av_sz); close(fd_av);

    for (size_t i = 0; i < sizeof(og57_lm) / sizeof(og57_lm[0]); i++) {
        const struct og_mp_site *s = &og57_lm[i];
        if (pwrite(im->fd_mem_rw, enable ? s->changed : s->stock, s->len, (off_t)(im->libmpr_base + s->off)) != (ssize_t)s->len) {
            snprintf(diag, dcap, "lm57_wr_%zu", i); return -6;
        }
    }
    snprintf(diag, dcap, "MP57_OK");
    return 0;
}

static int apply_og57_ram(struct uipc_t *u, struct im_t *im, int fd_dmm, int enable, char *diag, size_t dcap) {
    /* O 5.7K ja grava em 300 Mbps e mexe nos mesmos perfis: os dois ajustes saem antes */
    int q = enable ? (g_q.hd6 ? Q_HD6 : 0) | (g_q.hbr ? Q_HBR : 0) : 0;
    if (q && quality_set(u, im, fd_dmm, q, 2) != 0) { snprintf(diag, dcap, "57K_QUALITY_OFF_ERR"); return 0; }
    uint32_t did = 0; uint64_t dp = uipc_dmm_alloc(u, 0x1000u, &did);
    int fd_dma = (dp && did) ? open("/dev/pcidma", O_RDWR) : -1;
    void *dm = MAP_FAILED; uint8_t *dva = NULL; size_t dlen = 0;
    if (fd_dma >= 0) {
        uint64_t pg = dp & ~0xFFFULL, po = dp - pg;
        dlen = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
        dm = mmap(NULL, dlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)pg);
        if (dm != MAP_FAILED) dva = (uint8_t *)dm + po;
    }
    if (!dva) {
        if (fd_dma >= 0) close(fd_dma);
        if (did) uipc_dmm_free(u, did);
        snprintf(diag, dcap, "57K_DMA_ERR");
        return 0;
    }

    int ok = 0;
    uint8_t buf[16];
    /* 1. Verify ALL 11 guards of og57cp_volatile_fx30_v1 (MUST include 0x0155d630 == 00000000!) */
    int g_ok = 1;
    for (size_t i = 0; i < sizeof(og57cp_guards) / sizeof(og57cp_guards[0]); i++) {
        if (cp_read(u, fd_dma, dp, dva, og57cp_guards[i].address, buf, og57cp_guards[i].len) != 0 ||
            memcmp(buf, og57cp_guards[i].bytes, og57cp_guards[i].len) != 0) {
            snprintf(diag, dcap, "57K_GUARD_%zu_FAIL", i);
            g_ok = 0;
            break;
        }
    }
    if (g_ok) {
        /* 2. Verify all 8 volatile og57cp_words (0x0155d630 is NEVER in this list!) */
        for (size_t i = 0; i < sizeof(og57cp_words) / sizeof(og57cp_words[0]); i++) {
            if (cp_read(u, fd_dma, dp, dva, og57cp_words[i].address, buf, 4u) != 0 ||
                (memcmp(buf, og57cp_words[i].stock, 4u) != 0 && memcmp(buf, og57cp_words[i].changed, 4u) != 0)) {
                snprintf(diag, dcap, "57K_CPW_%zu_MM", i);
                g_ok = 0;
                break;
            }
        }
    }

    if (g_ok && enable) {
        char d_cp[96] = "", d_mp[64] = "";
        /* First apply L5 (ogsq_fx30_v2) + S16 via cp, then overwrite the 180 og57n_delta words + 8 og57cp_words */
        if (og38_check_or_apply_cp(u, fd_dma, dp, dva, 1, d_cp, sizeof(d_cp)) == 0) {
            int w_ok = 1;
            for (size_t i = 0; i < sizeof(og57n_delta) / sizeof(og57n_delta[0]); i++) {
                if (cp_write(u, fd_dma, dp, dva, og57n_delta[i].address, og57n_delta[i].changed, 4u) != 0) { w_ok = 0; break; }
            }
            for (size_t i = 0; w_ok && i < sizeof(og57cp_words) / sizeof(og57cp_words[0]); i++) {
                if (cp_write(u, fd_dma, dp, dva, og57cp_words[i].address, og57cp_words[i].changed, 4u) != 0) { w_ok = 0; break; }
            }
            if (w_ok && og57_apply_mp(im, 1, d_mp, sizeof(d_mp)) == 0) {
                og_extras(u, fd_dma, dp, dva, 1);
                snprintf(diag, dcap, "5.7K RAM ON (ZERO NVRAM)");
                ok = 1;
            } else {
                snprintf(diag, dcap, "57K_APPLY_ERR (%s)", d_mp);
            }
        } else {
            snprintf(diag, dcap, "57K_L5_ERR");
        }
    } else if (g_ok && !enable) {
        char d_cp[96] = "", d_mp[64] = "";
        og_extras(u, fd_dma, dp, dva, 0);
        (void)og57_apply_mp(im, 0, d_mp, sizeof(d_mp));
        for (size_t i = 0; i < sizeof(og57cp_words) / sizeof(og57cp_words[0]); i++) {
            (void)cp_write(u, fd_dma, dp, dva, og57cp_words[i].address, og57cp_words[i].stock, 4u);
        }
        for (size_t i = 0; i < sizeof(og57n_delta) / sizeof(og57n_delta[0]); i++) {
            (void)cp_write(u, fd_dma, dp, dva, og57n_delta[i].address, og57n_delta[i].stock, 4u);
        }
        (void)og38_check_or_apply_cp(u, fd_dma, dp, dva, 2, d_cp, sizeof(d_cp));
        snprintf(diag, dcap, "5.7K OFF (16:9 STOCK)");
        ok = 1;
    }

    if (dm != MAP_FAILED) munmap(dm, dlen);
    if (fd_dma >= 0) close(fd_dma);
    if (did) uipc_dmm_free(u, did);
    return ok;
}

/* ---- Clear 5.7K RAM residue + Verify/Reset NVRAM CamShadow 0x0155d630 -> 0 ---- */
static int clear_nvram_and_57k(struct uipc_t *u, struct im_t *im, int fd_dmm, int lang_en, char *diag, size_t dcap) {
    int q = (g_q.hd6 ? Q_HD6 : 0) | (g_q.nr_off ? Q_NR : 0) | (g_q.hbr ? Q_HBR : 0);
    if (q) (void)quality_set(u, im, fd_dmm, q, 2);
    uint32_t did = 0; uint64_t dp = uipc_dmm_alloc(u, 0x1000u, &did);
    int fd_dma = (dp && did) ? open("/dev/pcidma", O_RDWR) : -1;
    void *dm = MAP_FAILED; uint8_t *dva = NULL; size_t dlen = 0;
    if (fd_dma >= 0) {
        uint64_t pg = dp & ~0xFFFULL, po = dp - pg;
        dlen = (size_t)((po + 0x1000u + 0xFFFULL) & ~0xFFFULL);
        dm = mmap(NULL, dlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)pg);
        if (dm != MAP_FAILED) dva = (uint8_t *)dm + po;
    }
    if (!dva) {
        if (fd_dma >= 0) close(fd_dma);
        if (did) uipc_dmm_free(u, did);
        snprintf(diag, dcap, "DMA_ERR");
        return 0;
    }

    /* 1. Restore any 5.7K RAM residue in av-cam, libmpr, and cpapp-b back to 100% stock */
    char d_mp[64] = "", d_cp[96] = "";
    og_extras(u, fd_dma, dp, dva, 0);
    (void)og57_apply_mp(im, 0, d_mp, sizeof(d_mp));
    for (size_t i = 0; i < sizeof(og57cp_words) / sizeof(og57cp_words[0]); i++) {
        uint8_t cur4[4];
        if (cp_read(u, fd_dma, dp, dva, og57cp_words[i].address, cur4, 4u) == 0 &&
            memcmp(cur4, og57cp_words[i].changed, 4u) == 0) {
            (void)cp_write(u, fd_dma, dp, dva, og57cp_words[i].address, og57cp_words[i].stock, 4u);
        }
    }
    for (size_t i = 0; i < sizeof(og57n_delta) / sizeof(og57n_delta[0]); i++) {
        uint8_t cur4[4];
        if (cp_read(u, fd_dma, dp, dva, og57n_delta[i].address, cur4, 4u) == 0 &&
            memcmp(cur4, og57n_delta[i].changed, 4u) == 0) {
            (void)cp_write(u, fd_dma, dp, dva, og57n_delta[i].address, og57n_delta[i].stock, 4u);
        }
    }
    (void)og38_check_or_apply_cp(u, fd_dma, dp, dva, 2, d_cp, sizeof(d_cp));

    /* 2. Check & reset CamShadow NVRAM 0x0155d630 -> 0x00000000 (K17 recovery) */
    uint8_t nv[4] = { 0, 0, 0, 0 };
    uint8_t z4[4] = { 0, 0, 0, 0 };
    int was_dirty = 0;
    if (cp_read(u, fd_dma, dp, dva, 0x0155d630u, nv, 4u) == 0) {
        if (memcmp(nv, z4, 4u) != 0) {
            was_dirty = 1;
            (void)cp_write(u, fd_dma, dp, dva, 0x0155d630u, z4, 4u);
        }
    }

    if (dm != MAP_FAILED) munmap(dm, dlen);
    if (fd_dma >= 0) close(fd_dma);
    if (did) uipc_dmm_free(u, did);

    if (was_dirty) {
        snprintf(diag, dcap, "%s", lang_en ? "NVRAM RESET=0! POWER OFF" : "NVRAM ZERADA! DESLIGUE");
    } else {
        snprintf(diag, dcap, "%s", lang_en ? "5.7K+NVRAM CLEAN (0)!" : "5.7K+NVRAM LIMPOS (0)!");
    }
    return 1;
}

/* ---- TRIES PROJECT On-Camera Menu (100% read-only on im.elf, opened via Center OK >= 1.0s) ---- */
static void m_rect(uint16_t *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t col) {
    if (x >= OSD_W || y >= OSD_H) return;
    if (x + w > OSD_W) w = OSD_W - x;
    if (y + h > OSD_H) h = OSD_H - y;
    for (uint32_t r = 0; r < h; r++) {
        uint16_t *p = fb + (y + r) * OSD_W + x;
        for (uint32_t c = 0; c < w; c++) p[c] = col;
    }
}
static void m_text(uint16_t *fb, uint32_t x0, uint32_t y0, uint32_t sc, uint16_t col, const char *s) {
    uint32_t adv = 6u * sc;
    for (uint32_t i = 0; s[i]; i++) {
        const uint8_t *g = font5x7(s[i]);
        uint32_t cx = x0 + i * adv;
        if (cx + 5u * sc >= OSD_W) break;
        for (uint32_t ry = 0; ry < 7u; ry++)
            for (uint32_t rx = 0; rx < 5u; rx++)
                if (g[ry] & (0x10u >> rx))
                    for (uint32_t sy = 0; sy < sc; sy++)
                        for (uint32_t sx = 0; sx < sc; sx++)
                            if (y0 + ry * sc + sy < OSD_H)
                                fb[(y0 + ry * sc + sy) * OSD_W + (cx + rx * sc + sx)] = col;
    }
}
static int m_kdown(struct im_t *im, uint64_t va) {
    uint32_t v = 0;
    int nd = nav_down(im, va);
    if (nd >= 0) return nd;
    return (va && im_r32(im, va, &v) == 0 && (v == 1u || v == 2u)) ? 1 : 0;
}
static int m_kedge(struct im_t *im, uint64_t va, int *prev) {
    int now = m_kdown(im, va);
    int trig = (now && !*prev);
    *prev = now;
    return trig;
}

#define MENU_CX 60u
#define MENU_CY 48u
#define MENU_CW 520u
#define MENU_CH 384u
#define MENU_N  15
#define SUITE_VER "V1.3.18"
/* Ordem na tela (4 abas) -> numero da acao; kTab = primeira linha de cada aba */
#define MENU_TABS 4
static const uint8_t kTab[MENU_TABS + 1] = { 0, 4, 7, 10, MENU_N };
static const uint8_t kMenuOrder[MENU_N] = { 0, 1, 4, 5, 11, 12, 13, 2, 3, 9, 6, 8, 14, 7, 10 };

static struct ssd_auto g_auto;
static int cards_written(uint64_t *out) {
    char b[8192];
    *out = 0;
    int fd = open("/proc/diskstats", O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = 0, r;
    while (n < (ssize_t)sizeof(b) - 1 && (r = read(fd, b + n, sizeof(b) - 1 - (size_t)n)) > 0) n += r;
    close(fd);
    b[n] = 0;
    return ssd_auto_parse(b, out) > 0;
}

/* Setores gravados no SSD USB-C (campo 7 de stat); 0 sem SSD */
static uint64_t sda_written(void) {
    char b[256];
    unsigned long long w = 0;
    int fd = open("/sys/block/sda/stat", O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    return sscanf(b, "%*u %*u %*u %*u %*u %*u %llu", &w) == 1 ? w : 0;
}

struct raw_bridge {
    struct uipc_t *u;
    struct im_t   *im;
};
static int raw_cb_cp_read(void *ctx, int fd_dma, uint64_t dp, uint8_t *dva, uint32_t addr, void *out, uint32_t len) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    return cp_read(b->u, fd_dma, dp, dva, addr, out, len);
}
static int raw_cb_cp_write(void *ctx, int fd_dma, uint64_t dp, uint8_t *dva, uint32_t addr, const void *in, uint32_t len) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    return cp_write(b->u, fd_dma, dp, dva, addr, in, len);
}
static uint64_t raw_cb_dmm_alloc(void *ctx, uint32_t size, uint32_t *out_id) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    return uipc_dmm_alloc(b->u, size, out_id);
}
static void raw_cb_dmm_free(void *ctx, uint32_t id) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    uipc_dmm_free(b->u, id);
}
static int raw_cb_del_pressed(void *ctx) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    return im_key_pressed(b->im, b->im->del_addrs, b->im->del_cnt);
}
static void raw_cb_osd_bar(void *ctx, uint16_t rgba4444) {
    struct raw_bridge *b = (struct raw_bridge *)ctx;
    uint64_t p0 = 0, p1 = 0;
    if (im_read_grm(b->im, &p0, &p1) != 0) return;
    int mfd = open("/dev/mem", O_RDWR);
    if (mfd < 0) return;
    uint64_t ps[2] = { p0, (p1 != p0) ? p1 : 0 };
    for (int k = 0; k < 2; k++) {
        if (ps[k] < 0x400000000ULL || ps[k] >= 0x500000000ULL) continue;
        uint64_t pb = ps[k] & ~0xFFFULL, po = ps[k] - pb;
        size_t ml = (size_t)((po + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
        void *m = mmap(NULL, ml, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb);
        if (m == MAP_FAILED) continue;
        uint16_t *fb = (uint16_t *)((uintptr_t)m + (uintptr_t)po);
        for (uint32_t y = 14u; y < 30u; y++) {
            uint16_t *row = fb + y * OSD_W + 14u;
            for (uint32_t x = 0; x < 32u; x++) row[x] = rgba4444;
            dcache_clean_range(row, 64u);
        }
        munmap(m, ml);
    }
    close(mfd);
}

#define C_BG  0x112du /* fundo levemente translucido */
#define C_SEL 0x345fu
#define C_OFF 0x667fu
#define C_AMB 0xf92fu
#define C_GRN 0x4e8fu
#define C_CYN 0x3cffu
#define C_RED 0xf54fu
#define C_WHT 0xffffu
#define C_GRY 0xaabfu
#define C_INK 0x112fu

static void m_round(uint16_t *dst, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t r, uint16_t col) {
    for (uint32_t i = 0; i < h; i++) {
        uint32_t d = (i < r) ? r - i : (i + r >= h) ? i + r + 1u - h : 0u, n = 0;
        while (d && (r - n) * (r - n) + d * d > r * r + r) n++;
        m_rect(dst, x + n, y + i, w - 2u * n, 1u, col);
    }
}
static void m_right(uint16_t *dst, uint32_t xr, uint32_t y, uint16_t col, const char *s) {
    m_text(dst, xr - 12u * (uint32_t)strlen(s), y, 2u, col, s);
}
static void m_card(uint16_t *dst) {
    m_rect(dst, MENU_CX - 2u, MENU_CY - 2u, MENU_CW + 4u, MENU_CH + 4u, 0);
    m_round(dst, MENU_CX - 2u, MENU_CY - 2u, MENU_CW + 4u, MENU_CH + 4u, 12u, C_BG);
}

static void render_suite_menu(uint16_t *dst, const uint16_t *bg, int sel, int lang_en,
                              int og_on, int og57_on, int pb_on, int ssd_armed, uint32_t ssd_gb,
                              int raw_armed, const char *status) {
    (void)bg;
    /* Nome e explicacao de cada item, separados por \0, na ordem da tela */
    const char *lb = lang_en
        ? "OPEN GATE 3.8K\0" "RECORDS THE FULL SENSOR IN 3:2\0"
          "5.7K XAVC S 4K\0" "RECORDS 5.7K IN XAVC S 4K MODE\0"
          "RAW 4.7K\0" "TRASH BUTTON RECORDS A RAW CLIP\0"
          "PLAYBACK 3:2\0" "SHOWS 3:2 CLIPS IN PLAYBACK\0"
          "FULL HD FROM 6K\0" "SHARPER 1080P AT 60P AND 50P\0"
          "NOISE REDUCTION\0" "OFF: MORE DETAIL, MORE GRAIN\0"
          "4K 200/300 MBPS\0" "XAVC S/HS 24/25/30P. FAST CARD!\0"
          "RECORD TO SSD\0" "RECORDS TO THE SSD VIA SLOT 2\0"
          "CARD BACKUP\0" "COPIES VIDEOS AND PHOTOS TO THE SSD\0"
          "ASK WHEN SSD PLUGS\0" "SHOWS OPTIONS WHEN THE SSD PLUGS\0"
          "REFRESH VIEW\0" "RELOADS THE CAMERA IMAGE\0"
          "LANGUAGE\0" "PORTUGUES / ENGLISH\0"
          "DOOM\0" "RUNS FROM RAM. HOLD TRASH TO EXIT\0"
          "CLEAR NVRAM/5.7K\0" "OFF: OPEN GATE + 5.7K + QUALITY\0"
          "CLOSE\0" "BACK TO THE CAMERA"
        : "OPEN GATE 3.8K\0" "GRAVA O SENSOR INTEIRO EM 3:2\0"
          "5.7K XAVC S 4K\0" "GRAVA 5.7K NO MODO XAVC S 4K\0"
          "RAW 4.7K\0" "A LIXEIRA GRAVA UM CLIPE RAW\0"
          "PLAYBACK 3:2\0" "MOSTRA VIDEOS 3:2 NO PLAYBACK\0"
          "FULL HD DO 6K\0" "1080P MAIS NITIDO EM 60P E 50P\0"
          "REDUCAO DE RUIDO\0" "OFF: MAIS DETALHE E MAIS GRAO\0"
          "4K 200/300 MBPS\0" "XAVC S/HS 24/25/30P. CARTAO RAPIDO!\0"
          "GRAVAR NO SSD\0" "GRAVA NO SSD PELO SLOT 2\0"
          "BACKUP DO CARTAO\0" "COPIA VIDEOS E FOTOS PARA O SSD\0"
          "AUTO AO PLUGAR SSD\0" "MOSTRA OPCOES AO PLUGAR O SSD\0"
          "ATUALIZAR TELA\0" "RECARREGA A IMAGEM DA CAMERA\0"
          "IDIOMA\0" "PORTUGUES / ENGLISH\0"
          "DOOM\0" "RODA NA RAM. SEGURE A LIXEIRA: SAIR\0"
          "LIMPAR NVRAM/5.7K\0" "DESLIGA OPEN GATE + 5.7K + QUALIDADE\0"
          "FECHAR\0" "VOLTA PARA A CAMERA";
    static const char tabs[2][MENU_TABS][10] = { { "IMAGEM", "QUALIDADE", "SSD", "SISTEMA" }, { "IMAGE", "QUALITY", "SSD", "SYSTEM" } };
    const char *lock = lang_en ? "LOCK" : "BLOQ";
    int tab = 0, cur = 0;
    while (kMenuOrder[cur] != sel) cur++;
    while (cur >= kTab[tab + 1]) tab++;
    m_card(dst);
    m_text(dst, MENU_CX + 14u, MENU_CY + 8u, 2u, C_AMB, "TRIES PROJECT");
    m_right(dst, MENU_CX + MENU_CW - 12u, MENU_CY + 8u, C_GRY, SUITE_VER);
    m_rect(dst, MENU_CX + 10u, MENU_CY + 29u, MENU_CW - 20u, 2u, C_OFF);
    for (int k = 0; k < MENU_TABS; k++) {
        const char *n = tabs[lang_en ? 1 : 0][k];
        uint32_t x = MENU_CX + 10u + (uint32_t)k * 127u;
        m_text(dst, x + 60u - 6u * (uint32_t)strlen(n), MENU_CY + 42u, 2u, k == tab ? C_WHT : C_GRY, n);
        if (k == tab) m_round(dst, x, MENU_CY + 63u, 119u, 4u, 2u, C_AMB);
    }

    for (int p = 0; p < MENU_N; p++) {
        int i = kMenuOrder[p], s = (i == sel);
        const char *name = lb;
        lb += strlen(lb) + 1u;
        if (s && !status[0]) status = lb;
        lb += strlen(lb) + 1u;
        if (p < kTab[tab] || p >= kTab[tab + 1]) continue;
        const uint32_t rh = (kTab[tab + 1] - kTab[tab] > 4) ? 38u : 48u;
        uint32_t y = MENU_CY + 78u + (uint32_t)(p - kTab[tab]) * (rh + 6u);
        m_round(dst, MENU_CX + 10u, y, MENU_CW - 20u, rh, 8u, s ? C_SEL : C_INK);
        if (s) m_rect(dst, MENU_CX + 10u, y + 8u, 5u, rh - 16u, C_AMB);
        m_text(dst, MENU_CX + 28u, y + rh / 2u - 10u, 3u, s ? C_WHT : C_GRY, name);

        char gb[16];
        int on = (i == 0) ? og_on : (i == 1) ? og57_on : (i == 2) ? ssd_armed : (i == 5) ? pb_on : (i == 11) ? g_q.hd6 : (i == 12) ? !g_q.nr_off : (i == 13) ? g_q.hbr : g_auto.on;
        const char *v = on ? "ON" : "OFF";
        uint16_t pc = on ? C_GRN : C_OFF;
        if ((og57_on && (i == 0 || i == 4 || i == 11 || i == 13)) || (i == 11 && (og_on || raw_armed))) { v = lock; pc = C_OFF; }
        else if (i == 4) { v = raw_armed ? "ON" : "OFF"; pc = raw_armed ? C_RED : C_OFF; }
        else if (i == 3) {
            snprintf(gb, sizeof(gb), "%u GB", ssd_gb);
            v = ssd_gb ? gb : lang_en ? "NO SSD" : "SEM SSD";
            pc = ssd_gb ? C_CYN : C_OFF;
        } else if (i == 7) { v = "!"; pc = C_RED; }
        else if (i == 8) { v = lang_en ? "EN" : "PT"; pc = C_OFF; }
        if (i != 6 && i != 10 && i != 14) {
            uint32_t w = 12u * (uint32_t)strlen(v) + 18u, x = MENU_CX + MENU_CW - 22u - w;
            m_round(dst, x, y + rh / 2u - 12u, w, 24u, 8u, pc);
            m_text(dst, x + 10u, y + rh / 2u - 7u, 2u, (pc == C_OFF || pc == C_RED) ? C_WHT : C_INK, v);
        }
    }
    m_text(dst, MENU_CX + 14u, MENU_CY + MENU_CH - 72u, 2u, C_CYN, status);
    m_rect(dst, MENU_CX + 10u, MENU_CY + MENU_CH - 42u, MENU_CW - 20u, 1u, C_OFF);
    m_text(dst, MENU_CX + 14u, MENU_CY + MENU_CH - 26u, 2u, C_GRY,
           lang_en ? "OK: SELECT   SIDES: TAB   MENU: CLOSE" : "OK: ATIVA   LADOS: ABA   MENU: SAI");
}

static void render_ssd_prompt(uint16_t *dst, int sel, int lang_en, uint32_t gb) {
    static const char *const opt[2][3] = {
        { "GRAVAR NO SSD", "BACKUP DO CARTAO", "AGORA NAO" },
        { "RECORD TO SSD", "CARD BACKUP", "NOT NOW" }
    };
    char h[40];
    snprintf(h, sizeof(h), lang_en ? "SSD %uGB CONNECTED" : "SSD %uGB CONECTADO", gb);
    m_card(dst);
    m_text(dst, MENU_CX + 20u, MENU_CY + 40u, 3u, C_AMB, h);
    for (int i = 0; i < 3; i++) {
        uint32_t ry = MENU_CY + 104u + (uint32_t)i * 62u;
        m_round(dst, MENU_CX + 10u, ry, MENU_CW - 20u, 50u, 8u, i == sel ? C_SEL : C_INK);
        if (i == sel) m_rect(dst, MENU_CX + 10u, ry + 8u, 5u, 34u, C_AMB);
        m_text(dst, MENU_CX + 34u, ry + 15u, 3u, i == sel ? C_WHT : C_GRY, opt[lang_en ? 1 : 0][i]);
    }
    m_text(dst, MENU_CX + 20u, MENU_CY + MENU_CH - 40u, 2u, C_GRY,
           lang_en ? "OK: SELECT   MENU: CLOSE" : "OK: ATIVA   MENU: SAI");
}

static void render_backup(uint16_t *dst, int lang_en, const struct exbk_stats *st, uint32_t mbs) {
    char b[80];
    uint32_t pct = st->bytes_total ? (uint32_t)((st->bytes_done * 100ULL) / st->bytes_total) : 0u;
    if (pct > 100u) pct = 100u;
    uint32_t dn = (uint32_t)(st->bytes_done / 100000000ULL), tt = (uint32_t)(st->bytes_total / 100000000ULL);
    const uint32_t x = MENU_CX + 20u, bw = MENU_CW - 40u;
    m_card(dst);
    m_text(dst, x, MENU_CY + 28u, 3u, C_AMB, lang_en ? "CARD BACKUP" : "BACKUP DO CARTAO");
    snprintf(b, sizeof(b), "%u%%", pct);
    m_text(dst, x, MENU_CY + 84u, 8u, C_WHT, b);
    snprintf(b, sizeof(b), "%u.%u / %u.%u GB", dn / 10u, dn % 10u, tt / 10u, tt % 10u);
    m_text(dst, x + 210u, MENU_CY + 86u, 2u, C_WHT, b);
    snprintf(b, sizeof(b), "%u MB/S", mbs);
    m_text(dst, x + 210u, MENU_CY + 108u, 2u, C_CYN, b);
    if (mbs && st->bytes_total >= st->bytes_done) {
        snprintf(b, sizeof(b), lang_en ? "%u MIN LEFT" : "FALTAM %u MIN",
                 (uint32_t)((st->bytes_total - st->bytes_done) / (mbs * 60000000ULL)) + 1u);
        m_text(dst, x + 210u, MENU_CY + 130u, 2u, C_CYN, b);
    }
    m_round(dst, x, MENU_CY + 172u, bw, 28u, 8u, C_OFF);
    if (pct >= 4u) m_round(dst, x, MENU_CY + 172u, bw * pct / 100u, 28u, 8u, C_AMB);
    snprintf(b, sizeof(b), lang_en ? "FILE %u / %u" : "ARQUIVO %u / %u", st->files_done, st->files_total);
    m_text(dst, x, MENU_CY + 224u, 2u, C_WHT, b);
    snprintf(b, sizeof(b), "%.38s", st->cur_name);
    m_text(dst, x, MENU_CY + 250u, 2u, C_GRY, b);
    m_text(dst, x, MENU_CY + MENU_CH - 40u, 2u, C_GRY, lang_en ? "HOLD MENU TO CANCEL" : "SEGURE MENU PARA CANCELAR");
}

#include "fx30_game.h"

#define MENU_MAX_FB 4
#define MENU_BANDS  8u

static void blit_menu_band(uint16_t *fb, const uint16_t *canvas, uint32_t y_start, uint32_t y_end) {
    if (!fb || !frz_may(fb)) return;
    const uint32_t x0 = MENU_CX - 2u;
    const uint32_t w  = MENU_CW + 4u;
    const size_t row_bytes = (size_t)w * 2u;
    for (uint32_t y = y_start; y < y_end; y++) {
        uint16_t *dst = fb + (size_t)y * OSD_W + x0;
        const uint16_t *src = canvas + (size_t)y * OSD_W + x0;
        memcpy(dst, src, row_bytes);
        dcache_clean_range(dst, row_bytes);
    }
}

static void blit_menu_card(uint16_t *fb, const uint16_t *canvas) {
    if (g_menu_im) frz_tick(g_menu_im);
    blit_menu_band(fb, canvas, MENU_CY - 2u, MENU_CY - 2u + MENU_CH + 4u);
}

/* Discover s0 (scr+0x60), s1 (scr+0x68), plus any sibling OSD buffers in scr+0x50..0x98
 * sharing the exact same vtable and physical stride (proven v8 rule from fx30_scopes). */
static int im_read_grm_all(struct im_t *im, uint64_t out_phys[MENU_MAX_FB]) {
    uint64_t grm = 0, scr = 0;
    if (im_r64(im, im->libobj_base + FX30_LIBOBJ_GRM_PTR_OFF, &grm) != 0 || grm < 0x10000ULL) return 0;
    if (im_r64(im, grm + 0x08ULL, &scr) != 0 || scr < 0x10000ULL) return 0;

    uint64_t s0 = 0, s1 = 0, vt0 = 0, p0 = 0, p1 = 0;
    if (im_r64(im, scr + 0x60ULL, &s0) == 0 && s0 >= 0x10000ULL) {
        (void)im_r64(im, s0, &vt0);
        (void)im_r64(im, s0 + 0x18ULL, &p0);
    }
    if (im_r64(im, scr + 0x68ULL, &s1) == 0 && s1 >= 0x10000ULL) {
        (void)im_r64(im, s1 + 0x18ULL, &p1);
    }
    int n = 0;
    if (p0 >= 0x400000000ULL && p0 < 0x500000000ULL) out_phys[n++] = p0;
    if (p1 >= 0x400000000ULL && p1 < 0x500000000ULL && p1 != p0) out_phys[n++] = p1;

    uint64_t stride = (n == 2) ? ((p1 > p0) ? (p1 - p0) : (p0 - p1)) : 0ULL;
    if (vt0 >= 0x10000ULL && stride >= OSD_BYTES && stride <= 0x400000ULL) {
        for (uint32_t off = 0x50u; off <= 0x98u && n < MENU_MAX_FB; off += 8u) {
            uint64_t s = 0, vt = 0, p = 0;
            if (im_r64(im, scr + (uint64_t)off, &s) != 0 || s < 0x10000ULL) continue;
            if (im_r64(im, s, &vt) != 0 || vt != vt0) continue;
            if (im_r64(im, s + 0x18ULL, &p) != 0 || p < 0x400000000ULL || p >= 0x500000000ULL) continue;
            uint64_t diff = (p > p0) ? (p - p0) : (p0 - p);
            if (diff == 0ULL || (diff % stride) != 0ULL) continue;
            int dup = 0;
            for (int j = 0; j < n; j++) if (out_phys[j] == p) dup = 1;
            if (!dup) out_phys[n++] = p;
        }
    }
    return n;
}

static void menu_repair(uint16_t *const *fbc, uint16_t *const *fbnc, int nfb, const uint16_t *canvas) {
    /* 6.6 kHz uncached O_SYNC 8-band dirty probe: repaints ONLY the band Sony's GPERM touched (< 0.25 ms!) */
    static uint32_t rot_band = 0;
    const uint32_t cy0 = MENU_CY - 2u, ch0 = MENU_CH + 4u;
    const uint32_t px0 = MENU_CX + 6u, px1 = MENU_CX + MENU_CW / 2u, px2 = MENU_CX + MENU_CW - 8u;
    if (g_menu_im) frz_tick(g_menu_im);
    if (g_frz.redo) {
        g_frz.redo = 0;
        for (int k = 0; k < nfb; k++) blit_menu_band(fbc[k], canvas, cy0, cy0 + ch0);
    }
    for (int k = 0; k < nfb; k++) {
        if (!fbc[k] || !frz_may(fbc[k])) continue;
        const volatile uint16_t *probe = fbnc[k];
        if (!probe) {
            uint32_t by0 = cy0 + (rot_band * ch0) / MENU_BANDS;
            uint32_t by1 = cy0 + ((rot_band + 1u) * ch0) / MENU_BANDS;
            blit_menu_band(fbc[k], canvas, by0, by1);
            continue;
        }
        for (uint32_t b = 0; b < MENU_BANDS; b++) {
            uint32_t by0 = cy0 + (b * ch0) / MENU_BANDS;
            uint32_t by1 = cy0 + ((b + 1u) * ch0) / MENU_BANDS;
            uint32_t ym  = by0 + (by1 - by0) / 2u;
            size_t o0 = (size_t)ym * OSD_W + px0;
            size_t o1 = (size_t)ym * OSD_W + px1;
            size_t o2 = (size_t)ym * OSD_W + px2;
            if (probe[o0] != canvas[o0] || probe[o1] != canvas[o1] || probe[o2] != canvas[o2]) {
                blit_menu_band(fbc[k], canvas, by0, by1);
            }
        }
    }
    rot_band = (rot_band + 1u) % MENU_BANDS;
}

/* Durante o backup a copia bloqueia por varios quadros: esta tarefa mantem o cartao na tela.
 * Quem copia desenha em 'back' e so troca os ponteiros com a trava, entao nunca aparece um quadro pela metade. */
struct menu_keeper {
    pthread_mutex_t mu;
    uint16_t *const *fbc;
    uint16_t *const *fbnc;
    int nfb;
    volatile int run;
    uint16_t *front, *back;
};
static void *menu_keeper_main(void *arg) {
    struct menu_keeper *k = (struct menu_keeper *)arg;
    while (k->run) {
        pthread_mutex_lock(&k->mu);
        menu_repair(k->fbc, k->fbnc, k->nfb, k->front);
        pthread_mutex_unlock(&k->mu);
        usleep(150u);
    }
    return NULL;
}

struct menu_bkp_ui {
    struct menu_keeper *keep;
    uint64_t drawn, mark_t, mark_b;
    uint32_t mbs;
    struct im_t *im;
    uint16_t *canvas;
    uint16_t *const *fbc;
    int nfb;
    int lang_en;
};
static void menu_bkp_prog(const struct exbk_stats *st, void *ctx) {
    struct menu_bkp_ui *ui = (struct menu_bkp_ui *)ctx;
    uint64_t now = mono_us();
    if (now - ui->drawn < 200000ULL) return; /* 5 vezes por segundo bastam */
    ui->drawn = now;
    if (now - ui->mark_t >= 2000000ULL) { /* bytes por us = MB/s */
        if (ui->mark_t) {
            uint32_t m = (uint32_t)((st->bytes_done - ui->mark_b) / (now - ui->mark_t));
            ui->mbs = ui->mbs ? (ui->mbs * 3u + m + 2u) / 4u : m; /* suaviza, para o tempo restante nao pular */
        }
        ui->mark_t = now;
        ui->mark_b = st->bytes_done;
    }
    struct menu_keeper *kp = ui->keep;
    uint16_t *cv = kp ? kp->back : ui->canvas;
    render_backup(cv, ui->lang_en, st, ui->mbs);
    if (kp) pthread_mutex_lock(&kp->mu);
    for (int k = 0; k < ui->nfb; k++) blit_menu_card(ui->fbc[k], cv);
    if (kp) {
        kp->back = kp->front;
        kp->front = cv;
        pthread_mutex_unlock(&kp->mu);
    }
}
static int menu_bkp_cancel(void *ctx) {
    struct menu_bkp_ui *ui = (struct menu_bkp_ui *)ctx;
    return (g_quit || m_kdown(ui->im, ui->im->mn_va) || m_kdown(ui->im, ui->im->dl_va)) ? 1 : 0;
}
static const char *find_slot1_exfat_dev(void) {
    static const char *const cands[] = {
        "/dev/nvme0n1", "/dev/mmca", "/dev/mmcb", "/dev/mmcblk0", "/dev/msa"
    };
    static const char *const clip_p[] = { "PRIVATE", "M4ROOT", "CLIP" };
    static const char *const dcim_p[] = { "DCIM" };
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        if (strcmp(cands[i], "/dev/sda") == 0) continue;
        struct exbk_vol v;
        if (exbk_vol_open(cands[i], 0, &v) == 0) {
            uint32_t c = 0; int n = 0;
            int has = (exbk_resolve_dir(&v, clip_p, 3, &c, &n) == 0) ||
                      (exbk_resolve_dir(&v, clip_p + 1, 2, &c, &n) == 0) || /* CFexpress: /M4ROOT/CLIP */
                      (exbk_resolve_dir(&v, dcim_p, 1, &c, &n) == 0);
            exbk_vol_close(&v);
            if (has) return cands[i];
        }
    }
    return NULL;
}

static void run_on_camera_menu(struct uipc_t *u, struct im_t *im, int fd_dmm,
                               const struct fx30_raw_ops *raw_ops,
                               int *og_active, int *og57_active, int *pb_ok,
                               int *ssd_active, int *ssd_watch, int *raw_armed, uint32_t prompt_gb) {
    uint64_t phys[MENU_MAX_FB] = {0};
    int nfb = im_read_grm_all(im, phys);
    if (nfb <= 0) return;

    int mfd = open("/dev/mem", O_RDWR);
    if (mfd < 0) return;

    void *mc[MENU_MAX_FB], *mnc[MENU_MAX_FB];
    size_t ml[MENU_MAX_FB];
    uint16_t *fbc[MENU_MAX_FB], *fbnc[MENU_MAX_FB], *sv[MENU_MAX_FB];
    for (int k = 0; k < MENU_MAX_FB; k++) {
        mc[k] = MAP_FAILED; mnc[k] = MAP_FAILED; ml[k] = 0;
        fbc[k] = NULL; fbnc[k] = NULL; sv[k] = NULL;
    }

    int mapped = 0;
    for (int k = 0; k < nfb; k++) {
        uint64_t pb = phys[k] & ~0xFFFULL, po = phys[k] - pb;
        ml[k] = (size_t)((po + OSD_BYTES + 0xFFFULL) & ~0xFFFULL);
        mc[k]  = mmap(NULL, ml[k], PROT_READ | PROT_WRITE, MAP_SHARED, mfd, (off_t)pb);
        mnc[k] = mmap(NULL, ml[k], PROT_READ,              MAP_SHARED, fd_dmm, (off_t)pb);
        if (mc[k] != MAP_FAILED) {
            fbc[k] = (uint16_t *)((uintptr_t)mc[k] + (uintptr_t)po);
            if (mnc[k] != MAP_FAILED) fbnc[k] = (uint16_t *)((uintptr_t)mnc[k] + (uintptr_t)po);
            sv[k] = (uint16_t *)malloc(OSD_BYTES);
            if (sv[k]) memcpy(sv[k], fbnc[k] ? fbnc[k] : fbc[k], OSD_BYTES);
            mapped++;
        }
    }

    uint16_t *canvas = (uint16_t *)malloc(OSD_BYTES);
    uint16_t *fb0 = fbc[0], *fb1 = (nfb > 1) ? fbc[1] : NULL;
    uint16_t *sv0 = sv[0];
    if (!canvas || mapped == 0 || !sv0) {
        free(canvas);
        for (int k = 0; k < nfb; k++) {
            free(sv[k]);
            if (mc[k] != MAP_FAILED) munmap(mc[k], ml[k]);
            if (mnc[k] != MAP_FAILED) munmap(mnc[k], ml[k]);
        }
        close(mfd);
        return;
    }

    /* Boost CPU priority while menu is open so band repaints beat Sony's 60 Hz VSYNC */
    (void)setpriority(PRIO_PROCESS, 0, -15);

    /* Wait until user releases Center (ENTER) so holding OK doesn't immediately activate item 1 */
    uint64_t rel_t0 = mono_us();
    while (!g_quit && im_key_pressed(im, im->ent_addrs, im->ent_cnt) && (mono_us() - rel_t0) < 1500000ULL) usleep(25000u);

    int nav_n = nav_open(im);
    g_menu_im = im;
    int frz = frz_open(im, phys, fbc, nfb);
    { /* se o programa cair, a tela e as teclas voltam */
        struct sigaction sa; memset(&sa, 0, sizeof(sa));
        sa.sa_handler = menu_panic; sa.sa_flags = (int)SA_RESETHAND;
        static const int sg[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
        for (size_t i = 0; i < sizeof(sg) / sizeof(sg[0]); i++) (void)sigaction(sg[i], &sa, NULL);
    }
    /* daqui ate nav_close a camera nao ve as teclas do menu */
    int p_up = 1, p_dn = 1, p_lt = 1, p_rt = 1, p_ok = 1, p_mn = 1, p_dl = 1;
    (void)m_kedge(im, im->up_va, &p_up); (void)m_kedge(im, im->dn_va, &p_dn);
    (void)m_kedge(im, im->lt_va, &p_lt); (void)m_kedge(im, im->rt_va, &p_rt);
    (void)m_kedge(im, im->ok_va, &p_ok); (void)m_kedge(im, im->mn_va, &p_mn);
    (void)m_kedge(im, im->dl_va, &p_dl);

    int pos = 0, sel = 0, open_flag = 1, dirty = 1, need_refresh = 0;
    int lang_en = lang_load();
    uint32_t ssd_gb = 0;
    (void)og_usb_ssd_check_drive(&ssd_gb);
    char status[64];
    status[0] = 0; /* vazio = mostra a explicacao do item */

    uint64_t last_poll = mono_us(), last_act = mono_us(), last_sda = mono_us();
    uint64_t opened = last_act, wr0 = 0;
    int wr_ok = prompt_gb ? cards_written(&wr0) : 0;
    while (!g_quit && open_flag) {
        uint64_t now = mono_us();
        if (now - last_poll >= 35000ULL) {
            last_poll = now;
            nav_tick(im);
            if (now - last_act >= (prompt_gb ? 20000000ULL : 45000000ULL)) { open_flag = 0; break; }
            int tab = 0;
            while (!prompt_gb && pos >= kTab[tab + 1]) tab++;
            const int first = prompt_gb ? 0 : kTab[tab], rows = prompt_gb ? 3 : kTab[tab + 1] - first, was = pos;
            if (m_kedge(im, im->up_va, &p_up)) pos = first + (pos - first + rows - 1) % rows;
            if (m_kedge(im, im->dn_va, &p_dn)) pos = first + (pos - first + 1) % rows;
            if (!prompt_gb) {
                if (m_kedge(im, im->rt_va, &p_rt)) pos = kTab[(tab + 1) % MENU_TABS];
                if (m_kedge(im, im->lt_va, &p_lt)) pos = kTab[(tab + MENU_TABS - 1) % MENU_TABS];
            }
            if (pos != was) { last_act = now; dirty = 1; status[0] = 0; }
            sel = prompt_gb ? pos : kMenuOrder[pos];
            if (m_kedge(im, im->mn_va, &p_mn) || m_kedge(im, im->dl_va, &p_dl)) { open_flag = 0; break; }
            int act = m_kedge(im, im->ok_va, &p_ok);
            if (prompt_gb) {
                /* A janela abre sozinha: so OK confirma, e o primeiro segundo e ignorado */
                if (act && now - opened >= 1000000ULL) {
                    uint64_t wr1 = 0;
                    if (sel == 2) { open_flag = 0; break; }
                    if (!wr_ok || !cards_written(&wr1) || wr1 != wr0) {
                        show_osd_toast(im, lang_en ? "CARD BUSY - USE THE MENU" : "CARTAO EM USO - USE O MENU", 0xF92Fu, 1800);
                        open_flag = 0;
                        break;
                    }
                    /* Segue no menu normal, na aba SSD: gravar ou backup */
                    pos += kTab[2];
                    sel = kMenuOrder[pos];
                    ssd_gb = prompt_gb;
                    prompt_gb = 0;
                } else act = 0;
            }
            if (act) {
                last_act = now;
                if (sel == 0) {
                    /* Safety interlock: block Open Gate 3.8K while 5.7K is active! */
                    if (*og57_active) {
                        snprintf(status, sizeof(status), "%s",
                                 lang_en ? "TURN OFF 5.7K FIRST!" : "DESLIGUE 5.7K PRIMEIRO!");
                        dirty = 1;
                    } else {
                        int next_og = !(*og_active);
                        char d_cp[128] = "init", d_mp[128] = "init";
                        if (apply_og_state(u, im, fd_dmm, next_og ? 1 : 2, d_cp, sizeof(d_cp), d_mp, sizeof(d_mp))) {
                            *og_active = next_og;
                            og_mode_save(*og_active);
                            snprintf(status, sizeof(status), *og_active ? "OG 3.8K ON (REFRESH)" : "OG OFF 16:9 (REFRESH)");
                        } else {
                            snprintf(status, sizeof(status), lang_en ? "OPEN GATE 3.8K ERR" : "ERRO OPEN GATE 3.8K");
                        }
                        dirty = 1;
                    }
                } else if (sel == 1) {
                    int next_57 = !(*og57_active);
                    int ready_for_57 = 1;
                    /* Safety interlock: if Open Gate 3.8K is ON, cleanly turn it OFF first! */
                    if (next_57 && *og_active) {
                        char d_cp[128] = "", d_mp[128] = "";
                        if (apply_og_state(u, im, fd_dmm, 2, d_cp, sizeof(d_cp), d_mp, sizeof(d_mp))) {
                            *og_active = 0;
                        } else {
                            ready_for_57 = 0;
                            snprintf(status, sizeof(status), "%s",
                                     lang_en ? "ERR: COULD NOT STOP 3.8K" : "ERRO AO DESLIGAR 3.8K");
                        }
                    }
                    if (ready_for_57) {
                        char d57[64] = "";
                        if (apply_og57_ram(u, im, fd_dmm, next_57, d57, sizeof(d57))) {
                            *og57_active = next_57;
                            if (next_57) {
                                snprintf(status, sizeof(status), "%s",
                                         lang_en ? "5.7K ON: XAVC S 4K ONLY!" : "5.7K ON: SO XAVC S 4K!");
                            } else {
                                snprintf(status, sizeof(status), "%s",
                                         lang_en ? "5.7K OFF (16:9 STOCK)" : "5.7K OFF (16:9 STOCK)");
                            }
                            log_msg(status);
                            /* Render status briefly then auto-refresh live view! */
                            render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                            for (int f = 0; f < 160 && !g_quit; f++) {
                                blit_menu_card(fb0, canvas);
                                blit_menu_card(fb1, canvas);
                                usleep(8000u);
                            }
                            need_refresh = 1;
                            open_flag = 0;
                            break;
                        } else {
                            snprintf(status, sizeof(status), "%s", d57[0] ? d57 : "5.7K GUARD ERR");
                            log_msg(status);
                        }
                    }
                    dirty = 1;
                } else if (sel == 2) {
                    char msg[96] = "";
                    if (!(*ssd_active)) {
                        int rc_s = og_usb_ssd_arm(im->pid, msg, sizeof(msg));
                        if (rc_s == 0) { *ssd_active = 1; *ssd_watch = 1; }
                        ssd_gb = 0; (void)og_usb_ssd_check_drive(&ssd_gb);
                        snprintf(status, sizeof(status), "%s", msg[0] ? msg : (rc_s == 0 ? "USB-C SSD ON" : "SSD ERR"));
                    } else {
                        (void)og_usb_ssd_disarm(im->pid, msg, sizeof(msg));
                        *ssd_active = 0; *ssd_watch = 0; ssd_gb = 0; ssd_auto_set(&g_auto, 0);
                        snprintf(status, sizeof(status), "%s", msg[0] ? msg : "USB-C SSD OFF (SD)");
                    }
                    dirty = 1;
                } else if (sel == 3) {
                    /* Direct Slot 1 (RO exFAT) -> USB-C SSD (/dev/sda:/FX30_BACKUP) */
                    char bmsg[96] = "";
                    uint32_t bgb = 0;
                    snprintf(status, sizeof(status), "%s", lang_en ? "PREPARING SSD..." : "PREPARANDO SSD...");
                    render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                    for (int k = 0; k < nfb; k++) blit_menu_card(fbc[k], canvas);

                    if (og_usb_ssd_prepare_raw_host(im->pid, &bgb, bmsg, sizeof(bmsg)) != 0) {
                        snprintf(status, sizeof(status), "%s", bmsg[0] ? bmsg : "SSD NOT FOUND");
                    } else {
                        *ssd_active = 0; *ssd_watch = 0; ssd_gb = bgb;
                        const char *src_dev = find_slot1_exfat_dev();
                        if (!src_dev) {
                            snprintf(status, sizeof(status), "%s", lang_en ? "SLOT 1 EXFAT NOT FOUND" : "CARTAO SLOT 1 NAO ACHADO");
                        } else {
                            struct exbk_stats bst;
                            struct menu_keeper keep = { PTHREAD_MUTEX_INITIALIZER, fbc, fbnc, nfb, 1, canvas, (uint16_t *)malloc(OSD_BYTES) };
                            uint16_t *extra = keep.back;
                            pthread_t th;
                            int threaded = extra && pthread_create(&th, NULL, menu_keeper_main, &keep) == 0;
                            struct menu_bkp_ui ui = {
                                threaded ? &keep : NULL, 0, 0, 0, 0,
                                im, canvas, fbc, nfb, lang_en
                            };
                            /* A tarefa da tela herdou a prioridade alta; a copia volta ao normal */
                            if (threaded) (void)setpriority(PRIO_PROCESS, 0, 0);
                            (void)exbk_run_backup(src_dev, "/dev/sda", &bst, menu_bkp_prog, menu_bkp_cancel, &ui, bmsg, sizeof(bmsg));
                            if (threaded) {
                                keep.run = 0;
                                (void)pthread_join(th, NULL);
                                (void)setpriority(PRIO_PROCESS, 0, -15);
                            }
                            free(extra); /* canvas segue valido: e redesenhado logo abaixo */
                            snprintf(status, sizeof(status), "%s", bmsg[0] ? bmsg : "BACKUP DONE");
                            log_msg(status);
                        }
                    }
                    last_act = mono_us();
                    dirty = 1;
                } else if (sel == 4) {
                    if (*og57_active) {
                        snprintf(status, sizeof(status), "%s",
                                 lang_en ? "TURN OFF 5.7K FIRST!" : "DESLIGUE 5.7K PRIMEIRO!");
                    } else if (g_q.hd6 && !*raw_armed) {
                        snprintf(status, sizeof(status), "%s", lang_en ? "TURN OFF FULL HD 6K FIRST!" : "DESLIGUE FULL HD 6K PRIMEIRO!");
                    } else {
                        int next_raw = !(*raw_armed);
                        char dr[48] = "";
                        if (fx30_raw_set_armed(raw_ops, fd_dmm, next_raw, dr, sizeof(dr)) == 0) {
                            *raw_armed = next_raw;
                            snprintf(status, sizeof(status), "%s",
                                     next_raw ? (lang_en ? "RAW 4.7K ON! TAP TRASH" : "RAW 4.7K ON! TOQUE LIXEIRA")
                                              : (lang_en ? "RAW 4.7K OFF (RAM)" : "RAW 4.7K OFF (RAM)"));
                            log_msg(status);
                        } else {
                            snprintf(status, sizeof(status), "%s", dr[0] ? dr : "RAW ARM ERR");
                        }
                    }
                    dirty = 1;
                } else if (sel == 5) {
                    char d_pb[96] = "";
                    if (pb32_p29_check_or_apply(1, d_pb, sizeof(d_pb)) == 0) {
                        *pb_ok = 1;
                        snprintf(status, sizeof(status), lang_en ? "PLAYBACK 3:2 P29 ON" : "PLAYBACK 3:2 P29 ATIVO");
                    } else {
                        snprintf(status, sizeof(status), "P29 ERR");
                    }
                    dirty = 1;
                } else if (sel == 6) {
                    need_refresh = 1;
                    open_flag = 0;
                    break;
                } else if (sel == 7) {
                    char dn[64] = "";
                    (void)clear_nvram_and_57k(u, im, fd_dmm, lang_en, dn, sizeof(dn));
                    *og57_active = 0;
                    *og_active = 0;
                    snprintf(status, sizeof(status), "%s", dn);
                    log_msg(dn);
                    render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                    for (int f = 0; f < 160 && !g_quit; f++) {
                        blit_menu_card(fb0, canvas);
                        blit_menu_card(fb1, canvas);
                        usleep(8000u);
                    }
                    need_refresh = 1;
                    open_flag = 0;
                    break;
                } else if (sel == 8) {
                    lang_en = !lang_en;
                    lang_save(lang_en);
                    snprintf(status, sizeof(status), lang_en ? "LANGUAGE: ENGLISH" : "IDIOMA: PORTUGUES");
                    dirty = 1;
                } else if (sel == 9) {
                    if (g_auto.on) {
                        ssd_auto_set(&g_auto, 0);
                        if (!*ssd_active) (void)og_usb_ssd_disarm(im->pid, NULL, 0);
                        snprintf(status, sizeof(status), "AUTO SSD OFF");
                    } else if (*ssd_active || og_usb_ssd_wait_start() == 0) {
                        ssd_auto_set(&g_auto, 1);
                        g_auto.asked = *ssd_active; /* SSD ja em uso: so pergunta no proximo encaixe */
                        snprintf(status, sizeof(status), lang_en ? "AUTO SSD ON - PLUG THE SSD" : "AUTO SSD ON - PLUGUE O SSD");
                    } else snprintf(status, sizeof(status), "AUTO SSD ERR: USB-C");
                    log_msg(status);
                    dirty = 1;
                } else if (sel == 10) {
                    open_flag = 0;
                    break;
                } else if (sel == 14) {
                    /* Mesmo cuidado da aba QUALIDADE: so com o cartao parado */
                    uint64_t w0 = 0, w1 = 0;
                    int ok = cards_written(&w0), rl = 0;
                    w0 += sda_written();
                    snprintf(status, sizeof(status), "%s", lang_en ? "CHECKING THE CARD..." : "CONFERINDO O CARTAO...");
                    render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                    for (int f = 0; f < 250 && !g_quit; f++) { blit_menu_card(fb0, canvas); blit_menu_card(fb1, canvas); usleep(8000u); }
                    if (!ok || !cards_written(&w1) || w0 != w1 + sda_written()) {
                        snprintf(status, sizeof(status), "%s", lang_en ? "CARD BUSY - TRY AGAIN" : "CARTAO EM USO - TENTE DE NOVO");
                    } else if ((rl = game_load()) == 0) {
                        g_game_go = 1;
                        open_flag = 0;
                        break;
                    } else {
                        snprintf(status, sizeof(status), "%s", rl == 1 ? (lang_en ? "PUT DOOM.BIN + DOOM1.WAD ON THE CARD" : "COPIE DOOM.BIN + DOOM1.WAD NO CARTAO")
                                 : rl == 2 ? (lang_en ? "WRONG DOOM FILE - COPY AGAIN" : "ARQUIVO DO DOOM ERRADO - COPIE DE NOVO") : (lang_en ? "NOT ENOUGH RAM" : "POUCA RAM LIVRE"));
                        log_msg(status);
                    }
                    last_act = mono_us();
                    dirty = 1;
                } else if (sel >= 11) {
                    int bit = 1 << (sel - 11), on = (sel == 11) ? g_q.hd6 : (sel == 12) ? g_q.nr_off : g_q.hbr;
                    uint64_t w0 = 0, w1 = 0;
                    if (!on && ((sel == 11 && (*og_active || *raw_armed)) || (sel != 12 && *og57_active))) {
                        snprintf(status, sizeof(status), "%s", sel == 13
                                 ? (lang_en ? "5.7K ALREADY USES 300 MBPS" : "O 5.7K JA USA 300 MBPS")
                                 : (lang_en ? "TURN OFF OPEN GATE/5.7K/RAW" : "DESLIGUE OPEN GATE/5.7K/RAW"));
                    } else {
                        /* Nunca muda com o cartao gravando: o contador de escrita tem de ficar parado */
                        int ok = cards_written(&w0);
                        w0 += sda_written();
                        snprintf(status, sizeof(status), "%s", lang_en ? "CHECKING THE CARD..." : "CONFERINDO O CARTAO...");
                        render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                        for (int f = 0; f < 500 && !g_quit; f++) { blit_menu_card(fb0, canvas); blit_menu_card(fb1, canvas); usleep(8000u); }
                        if (!ok || !cards_written(&w1) || w0 != w1 + sda_written()) {
                            snprintf(status, sizeof(status), "%s", lang_en ? "CARD BUSY - TRY AGAIN" : "CARTAO EM USO - TENTE DE NOVO");
                        } else if (quality_set(u, im, fd_dmm, bit, on ? 2 : 1) != 0) {
                            snprintf(status, sizeof(status), "%s", lang_en ? "REFUSED: NOTHING CHANGED" : "RECUSADO: NADA FOI MUDADO");
                        } else {
                            snprintf(status, sizeof(status), "%s %s", sel == 11 ? "FULL HD 6K" : sel == 12 ? (lang_en ? "NOISE REDUCTION" : "REDUCAO DE RUIDO") : "200/300 MBPS",
                                     (on != (sel == 12)) ? "OFF" : "ON");
                            render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
                            for (int f = 0; f < 160 && !g_quit; f++) { blit_menu_card(fb0, canvas); blit_menu_card(fb1, canvas); usleep(8000u); }
                            need_refresh = 1;
                            open_flag = 0;
                            break;
                        }
                        last_act = mono_us();
                    }
                    dirty = 1;
                }
            }
        }
        if (now - last_sda >= 1000000ULL) {
            last_sda = now;
            if (*ssd_active) {
                uint32_t g2 = 0, spd = 0;
                int ev = og_usb_ssd_poll(im->pid, &g2, &spd);
                if (ev > 0) {
                    ssd_gb = g2;
                    if (spd >= 10000u) snprintf(status, sizeof(status), lang_en ? "SSD %uGB 10G - INSERT SD2" : "SSD %uGB 10G - INSIRA SD2", g2);
                    else if (spd >= 5000u) snprintf(status, sizeof(status), lang_en ? "SSD %uGB 5G - INSERT SD2" : "SSD %uGB 5G - INSIRA SD2", g2);
                    else snprintf(status, sizeof(status), lang_en ? "SSD %uGB - INSERT SD2" : "SSD %uGB - INSIRA SD2", g2);
                    dirty = 1;
                } else if (ev < 0) {
                    ssd_gb = 0;
                    if (g_auto.on) { *ssd_active = 0; *ssd_watch = 0; g_auto.asked = 0; g_auto.miss = 2; }
                    snprintf(status, sizeof(status), "SSD EJECTED (SD OK)");
                    dirty = 1;
                } else if (g2 != ssd_gb) {
                    ssd_gb = g2; dirty = 1;
                }
            }
        }
        if (dirty) {
            if (prompt_gb) render_ssd_prompt(canvas, sel, lang_en, prompt_gb);
            else render_suite_menu(canvas, sv0, sel, lang_en, *og_active, *og57_active, *pb_ok, *ssd_active, ssd_gb, *raw_armed, status);
            for (int k = 0; k < nfb; k++) blit_menu_card(fbc[k], canvas);
            dirty = 0;
        } else {
            menu_repair(fbc, fbnc, nfb, canvas);
        }
        usleep(150u);
    }

    (void)setpriority(PRIO_PROCESS, 0, 0);
    int kept = frz_close(im, fbnc);
    for (int k = 0; k < nfb; k++) {
        if (!kept && fbc[k] && sv[k]) { memcpy(fbc[k], sv[k], OSD_BYTES); dcache_clean_range(fbc[k], OSD_BYTES); }
    }
    frz_release();
    g_menu_im = NULL;
    for (int k = 0; k < nfb; k++) {
        free(sv[k]);
        if (mc[k] != MAP_FAILED) munmap(mc[k], ml[k]);
        if (mnc[k] != MAP_FAILED) munmap(mnc[k], ml[k]);
    }
    free(canvas);
    close(mfd);
    {
        int lk = 0;
        for (int i = 0; i < g_nav.n; i++) lk += g_nav.r[i].mine;
        char nb[64]; snprintf(nb, sizeof(nb), "NAV_LOCK teclas=%d bloqueadas=%d TELA_SEGURA=%d", nav_n, lk, frz);
        nav_close(im);
        log_msg(nb);
    }

    if (need_refresh) {
        usleep(120000u);
        (void)refresh_liveview_play_cycle(u, im);
    }
    if (g_game_go && !g_quit) game_start(lang_en);
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--self-check") == 0) return run_selfcheck();
    int from_boot = (argc >= 2 && strcmp(argv[1], "--from-boot") == 0);
    if (from_boot) daemonize();

    signal(SIGTERM, on_sig); signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN); signal(SIGHUP, SIG_IGN);

    FILE *pf = fopen(PID_PATH, "r");
    if (pf) { int oldp = 0; if (fscanf(pf, "%d", &oldp) == 1 && oldp > 1 && oldp != (int)getpid()) kill((pid_t)oldp, SIGTERM); fclose(pf); usleep(150000u); }
    pf = fopen(PID_PATH, "w"); if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }

    if (from_boot) usleep(1200000u);
    if (sd_override_present("FX30_SUITE.OFF")) { write_boot_status("FX30_SUITE.OFF - disabled"); return 0; }
    write_boot_status("booting - waiting for im.elf & uipc");

    struct uipc_t u; int u_ok = -1;
    for (int t = 0; t < 50 && !g_quit; t++) {
        if (uipc_init(&u) == 0) { u_ok = 0; break; }
        usleep(200000u);
    }
    if (u_ok != 0) { write_boot_status("ERR: uipc_init timeout"); return 2; }

    struct im_t im; memset(&im, 0, sizeof(im)); im.fd_mem = -1; im.fd_mem_rw = -1; im.fd_devmem = -1;
    for (int t = 0; t < 80 && !g_quit; t++) {
        if (im_attach(&im) == 0) break;
        usleep(250000u);
    }
    if (im.pid <= 0) { write_boot_status("ERR: im.elf not found"); return 1; }
    im_find_keys(&im);

    int fd_dmm = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd_dmm < 0) { write_boot_status("ERR: /dev/mem open"); return 3; }

    (void)quality_set(&u, &im, fd_dmm, Q_HD6 | Q_NR | Q_HBR, 0); /* le o que ja estiver na RAM */

    /* Apply In-Camera 3:2 Playback (P29 / avdec8k_fx30_v1) in RAM — always active so 3:2 clips play anytime */
    char d_pb[96] = "init";
    int pb_ok = (pb32_p29_check_or_apply(1, d_pb, sizeof(d_pb)) == 0);
    { char lb[140]; snprintf(lb, sizeof(lb), "PB32_P29 ok=%d (%s)", pb_ok, d_pb); log_msg(lb); }

    /* Apply Open Gate 3.8K if enabled (SD FX30_OG.OFF overrides /setting/fx30_og_mode.dat) */
    int og_active = 0;
    int want_og = sd_override_present("FX30_OG.OFF") ? 0 : og_mode_load();
    if (want_og) {
        char d_cp[128] = "init", d_mp[128] = "init";
        for (int tries = 0; tries < 15 && !og_active && !g_quit; tries++) {
            if (apply_og_state(&u, &im, fd_dmm, 1, d_cp, sizeof(d_cp), d_mp, sizeof(d_mp))) og_active = 1;
            else usleep(500000u);
        }
        char lb[280]; snprintf(lb, sizeof(lb), "READY og=%d cp=(%s) mp=(%s) del=%d c5=%d", og_active, d_cp, d_mp, im.del_cnt, im.c5_cnt);
        write_boot_status(lb); log_msg(lb);
        if (og_active) show_osd_toast(&im, "FX30 OPEN GATE 3:2", 0x0F0Fu, 1200);
    } else {
        char lb[160]; snprintf(lb, sizeof(lb), "READY og=0 (saved/override OFF) del=%d c5=%d", im.del_cnt, im.c5_cnt);
        write_boot_status(lb); log_msg(lb);
        show_osd_toast(&im, "FX30 16:9 STOCK", 0x49FFu, 900);
    }

    /* Idle loop:
     *   - Center (ENTER, 0x1ac) hold >= 1.0s             -> open TRIES PROJECT RAM Menu (Refresh is ONLY inside menu!)
     *   - Focus Mag (button 5 / C5, 0x7049) hold >= 1.2s -> toggle Open Gate 3:2 3.8K ON <-> Stock 16:9 OFF
     *   - Trash (button 4 / C4, 0x1f8) hold >= 1.5s      -> toggle USB-C 10G SSD Slot 2 ON <-> OFF
     */
    struct raw_bridge rbr = { &u, &im };
    struct fx30_raw_ops raw_ops = {
        &rbr, raw_cb_cp_read, raw_cb_cp_write, raw_cb_dmm_alloc, raw_cb_dmm_free, raw_cb_del_pressed, raw_cb_osd_bar
    };
    int og57_active = 0, raw_armed = 0;
    int del_prev = 0, del_done = 0, ssd_active = 0, ssd_watch = 0; uint64_t del_down_us = 0, last_drv_us = 0;
    int c5_prev = 0, c5_done = 0; uint64_t c5_down_us = 0;
    int ent_prev = 0, ent_done = 0; uint64_t ent_down_us = 0;
    while (!g_quit) {
        if (im.del_cnt == 0 || im.c5_cnt == 0 || im.ent_cnt == 0) im_find_keys(&im);
        uint64_t now = mono_us();

        const int game = game_poll(&im, 0);

        /* Center (ENTER, 0x1ac, between Peaking & Zebra): 1.0s hold opens TRIES PROJECT Menu (no auto-refresh!) */
        int ent = !game && im_key_pressed(&im, im.ent_addrs, im.ent_cnt);
        if (ent && !ent_prev) { ent_down_us = now; ent_done = 0; }
        if (ent && !ent_done && (now - ent_down_us) >= 1000000ULL) {
            ent_done = 1;
            run_on_camera_menu(&u, &im, fd_dmm, &raw_ops, &og_active, &og57_active, &pb_ok, &ssd_active, &ssd_watch, &raw_armed, 0);
        }
        ent_prev = ent;

        /* Focus Mag (5 / C5): 1.2s hold toggles Open Gate 3:2 ON/OFF (locked while 5.7K is active!) */
        int c5 = !game && im_key_pressed(&im, im.c5_addrs, im.c5_cnt);
        if (c5 && !c5_prev) { c5_down_us = now; c5_done = 0; }
        if (c5 && !c5_done && (now - c5_down_us) >= 1200000ULL) {
            c5_done = 1;
            if (raw_armed) {
        (void)fx30_raw_set_armed(&raw_ops, fd_dmm, 0, NULL, 0);
    }
    if (og57_active) {
                show_osd_toast(&im, lang_load() ? "TURN OFF 5.7K FIRST!" : "DESLIGUE 5.7K PRIMEIRO!", 0xF92Fu, 1400);
            } else {
                int next_og = !og_active;
                char d_cp[128] = "init", d_mp[128] = "init";
                int ok = apply_og_state(&u, &im, fd_dmm, next_og ? 1 : 2, d_cp, sizeof(d_cp), d_mp, sizeof(d_mp));
                if (ok) {
                    og_active = next_og;
                    og_mode_save(og_active);
                    char lb[280]; snprintf(lb, sizeof(lb), "TOGGLE_C5 og=%d cp=(%s) mp=(%s)", og_active, d_cp, d_mp);
                    write_boot_status(lb); log_msg(lb);
                    show_osd_toast(&im, og_active ? "OPEN GATE 3:2 ON" : "OPEN GATE 16:9 OFF",
                                   og_active ? 0x0F0Fu : 0x49FFu, 900);
                    int rc_r = refresh_liveview_play_cycle(&u, &im);
                    char rlb[96]; snprintf(rlb, sizeof(rlb), "AUTO_REFRESH_C5 rc=%d", rc_r);
                    log_msg(rlb);
                } else {
                    char lb[280]; snprintf(lb, sizeof(lb), "TOGGLE_C5_ERR next=%d cp=(%s) mp=(%s)", next_og, d_cp, d_mp);
                    write_boot_status(lb); log_msg(lb);
                    show_osd_toast(&im, "OG TOGGLE ERR", 0xF00Fu, 1400);
                }
            }
        }
        c5_prev = c5;

        /* Trash (4 / C4):
         *   - Short tap (20ms..850ms) when RAW 4.7K (RAM) is armed -> record 4.7K CinemaDNG clip!
         *   - Long hold (>= 1.5s) -> toggle USB-C 10G SSD Slot 2 ON <-> OFF (SD) */
        int del = !game && im_key_pressed(&im, im.del_addrs, im.del_cnt);
        if (del && !del_prev) { del_down_us = now; del_done = 0; }
        if (!del && del_prev && !del_done && raw_armed &&
            (now - del_down_us) >= 20000ULL && (now - del_down_us) < 850000ULL) {
            char rsum[64] = "";
            int rfr = fx30_raw_record_clip(&raw_ops, fd_dmm, &g_quit, rsum, sizeof(rsum));
            log_msg(rsum);
            show_osd_toast(&im, rsum[0] ? rsum : "RAW DONE", rfr > 0 ? 0x0F0Fu : 0xF00Fu, 2600);
        }
        if (del && !del_done && (now - del_down_us) >= 1500000ULL) {
            del_done = 1;
            char msg[96] = "";
            if (!ssd_active) {
                int rc_s = og_usb_ssd_arm(im.pid, msg, sizeof(msg));
                char lb[160]; snprintf(lb, sizeof(lb), "USB-C SSD arm rc=%d (%s)", rc_s, msg);
                write_boot_status(lb); log_msg(lb);
                show_osd_toast(&im, msg[0] ? msg : (rc_s == 0 ? "USB-C SSD HOST ON" : "SSD ERR"),
                               rc_s == 0 ? 0x0FFFu : 0xF00Fu, 1600);
                if (rc_s == 0) {
                    ssd_active = 1;
                    ssd_watch = 1;
                    last_drv_us = now;
                }
            } else {
                int rc_d = og_usb_ssd_disarm(im.pid, msg, sizeof(msg));
                ssd_active = 0;
                ssd_watch = 0;
                ssd_auto_set(&g_auto, 0);
                char lb[160]; snprintf(lb, sizeof(lb), "USB-C SSD disarm rc=%d (%s)", rc_d, msg);
                write_boot_status(lb); log_msg(lb);
                show_osd_toast(&im, msg[0] ? msg : "USB-C SSD OFF (SD)", 0x49FFu, 1400);
            }
        }
        del_prev = del;

        /* Online-gated hotplug poll while USB-C Host is armed:
         *   +1 = /dev/sda appeared & Slot 2 redirected
         *   -1 = /dev/sda removed & Slot 2 restored to stock SD */
        if (ssd_active && ssd_watch && (now - last_drv_us) >= 1000000ULL) {
            last_drv_us = now;
            uint32_t gb = 0, spd = 0;
            int ev = og_usb_ssd_poll(im.pid, &gb, &spd);
            if (ev > 0) {
                char msg[64];
                if (spd >= 10000u) snprintf(msg, sizeof(msg), "SSD %uGB 10G - INSIRA SD2", gb);
                else if (spd >= 5000u) snprintf(msg, sizeof(msg), "SSD %uGB 5G - INSIRA SD2", gb);
                else if (spd > 0u) snprintf(msg, sizeof(msg), "SSD %uGB %uM - INSIRA SD2", gb, spd);
                else snprintf(msg, sizeof(msg), "SSD %uGB - INSIRA SD2", gb);
                write_boot_status(msg); log_msg(msg);
                if (!g_game) show_osd_toast(&im, msg, 0x0F0Fu, 1800);
            } else if (ev < 0) {
                if (g_auto.on) { ssd_active = 0; ssd_watch = 0; g_auto.asked = 0; g_auto.miss = 2; }
                const char *msg = "SSD EJECTED (SD OK)";
                write_boot_status(msg); log_msg(msg);
                if (!g_game) show_osd_toast(&im, msg, 0x49FFu, 1400);
            }
        }

        /* AUTO SSD: a cada 2 s; nunca com RAW armado, SSD ja em uso ou cartao gravando */
        if (!g_game && g_auto.on && !ssd_active && !raw_armed && (now - last_drv_us) >= 2000000ULL) {
            last_drv_us = now;
            uint32_t gb = 0;
            uint64_t wr = 0;
            int here = og_usb_ssd_wait_poll(&gb, g_auto.miss == 2);
            int ok = cards_written(&wr);
            if (ssd_auto_step(&g_auto, here, ok, wr)) {
                log_msg("AUTO SSD PROMPT");
                run_on_camera_menu(&u, &im, fd_dmm, &raw_ops, &og_active, &og57_active, &pb_ok, &ssd_active, &ssd_watch, &raw_armed, gb);
            }
        }

        usleep(80000u);
    }

    (void)game_poll(&im, 1);
    if (raw_armed) {
        (void)fx30_raw_set_armed(&raw_ops, fd_dmm, 0, NULL, 0);
    }
    if (og57_active) {
        char d57[64] = "";
        (void)apply_og57_ram(&u, &im, fd_dmm, 0, d57, sizeof(d57));
    }
    if (g_q.hd6 || g_q.nr_off || g_q.hbr)
        (void)quality_set(&u, &im, fd_dmm, (g_q.hd6 ? Q_HD6 : 0) | (g_q.nr_off ? Q_NR : 0) | (g_q.hbr ? Q_HBR : 0), 2);
    if (ssd_active || g_auto.on) {
        (void)og_usb_ssd_disarm(im.pid, NULL, 0);
    }
    close(fd_dmm);
    if (im.fd_mem >= 0) close(im.fd_mem);
    if (im.fd_mem_rw >= 0) close(im.fd_mem_rw);
    if (im.fd_devmem >= 0) close(im.fd_devmem);
    return 0;
}
