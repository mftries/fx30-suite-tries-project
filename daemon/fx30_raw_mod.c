/* TRIES PROJECT — FX30 6.01 4.7K (4672x2628) 16-bit Linear CinemaDNG Module (100% RAM-Only)
 * Writes into pre-allocated /FX3_RAW/RAW_POOL.FX3 on USB-C SSD 10G (/dev/sda1 or /dev/sda GPT/MBR)
 * or CFexpress Type A (/dev/nvme0n1), using 4MB double-buffered DMM DMA + 3-core copy + Kernel AIO.
 */
#define _GNU_SOURCE
#include "fx30_raw_mod.h"
#include "exfat_pool.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/aio_abi.h>
#include <linux/fs.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define RAW_REC_W         4672u
#define RAW_MAX_H         2628u
#define RAW_HDR_BYTES     4096u
#define RAW_DATA_BYTES    (RAW_REC_W * RAW_MAX_H * 2u)                 /* 24,556,032 B */
#define RAW_FILE_BYTES    (((RAW_HDR_BYTES + RAW_DATA_BYTES) + 4095u) & ~4095u) /* 24,563,712 B */
#define POOL_DATA_START   65536ULL
#define POOL_MAX_CLIPS    128u
#define DMA_CHUNK_BYTES   (4u * 1024u * 1024u)
#define DMM_NEED_BYTES    (2u * DMA_CHUNK_BYTES + 4096u)
#define N_COPY_WORKERS    3
#define AIO_CHUNK_BYTES   (4u * 1024u * 1024u)
#define MAX_AIO_REQS      32
#define MAX_POOL_EXTENTS  4096

#define CP_HDMI_DBG_BASE  0x01616963u
#define CP_SSRW_DESC      0x012cc448u
#define CP_SYNCRAW_META   0x015722c0u

#define RGBA4444_RED      0xF00Fu
#define RGBA4444_CLEAR    0x0000u

struct fx3_pool_clip {
    uint32_t clip_id, width, height, active_w, frame_bytes, frames, dropped;
    uint32_t scale_v_num, scale_v_den, w_err;
    uint64_t start_off;
    float    avg_fps, avg_mbs;
    char     info[72];
};

struct fx3_pool_index {
    char     magic[8];
    uint32_t version, num_clips;
    uint64_t pool_size, next_write_off;
    uint32_t trimmed, reserved[7];
    struct fx3_pool_clip clips[POOL_MAX_CLIPS];
};

static uint64_t raw_mono_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}
static inline uint16_t r_rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t r_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t r_rd64(const uint8_t *p) { return (uint64_t)r_rd32(p) | ((uint64_t)r_rd32(p + 4) << 32); }
static inline void r_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void r_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void r_dcache_inval(const void *ptr, size_t len) {
    uintptr_t p = (uintptr_t)ptr & ~(uintptr_t)63u, end = (uintptr_t)ptr + len;
    while (p < end) { __asm__ volatile("dc civac, %0" :: "r"(p) : "memory"); p += 64u; }
    __asm__ volatile("dsb sy" ::: "memory");
}
static int raw_pcidma64(int fd_dma, uint64_t src, uint64_t dst, uint32_t sz) {
    struct { uint8_t b0, b1, dir, b3; uint32_t size; uint64_t src, dst; } req = { 0, 5, 0, 0, sz, src, dst };
    return ioctl(fd_dma, 0x40185001UL, &req);
}

static void build_fx30_dng_header(uint8_t hdr[RAW_HDR_BYTES], uint32_t w, uint32_t h) {
    memset(hdr, 0, RAW_HDR_BYTES);
    static const int32_t cm1[18] = {
        6680,10000, -1810,10000, -640,10000,
        -4620,10000, 12510,10000, 2350,10000,
        -790,10000, 1450,10000, 6180,10000
    };
    static const uint32_t wb[6] = { 7600,10000, 10000,10000, 11500,10000 };
    static const int32_t fr[2]  = { 24000, 1001 };
    uint32_t def_scale[4]       = { 1u, 1u, 1u, 1u };
    uint32_t active[4]          = { 0u, 0u, h, w };
    const char *make = "SONY", *model = "ILME-FX30", *uniq = "Sony ILME-FX30 Internal RAW";

    struct ent { uint16_t tag, typ; uint32_t cnt, val; const void *ptr; uint32_t bytes; };
    struct ent es[27]; int ne = 0;
    #define AI(T,TY,C,V) es[ne++] = (struct ent){T,TY,C,V,NULL,0}
    #define AP(T,TY,C,P,B) es[ne++] = (struct ent){T,TY,C,0,P,B}
    AI(254, 4, 1, 0);
    AI(256, 4, 1, w);
    AI(257, 4, 1, h);
    AI(258, 3, 1, 16);
    AI(259, 3, 1, 1);
    AI(262, 3, 1, 32803);
    AP(271, 2, 5, make, 5);
    AP(272, 2, 10, model, 10);
    AI(273, 4, 1, RAW_HDR_BYTES);
    AI(274, 3, 1, 1);
    AI(277, 3, 1, 1);
    AI(278, 4, 1, h);
    AI(279, 4, 1, w * h * 2u);
    AI(284, 3, 1, 1);
    AI(33421, 3, 2, 0x00020002u);
    AI(33422, 1, 4, 0x02010100u);
    AI(50706, 1, 4, 0x00000401u);
    AI(50707, 1, 4, 0x00000401u);
    AP(50708, 2, 28, uniq, 28);
    AI(50714, 4, 1, 512);
    AI(50717, 4, 1, 65535);
    AP(50720, 5, 2, def_scale, sizeof(def_scale));
    AP(50721, 10, 9, cm1, sizeof(cm1));
    AP(50728, 5, 3, wb, sizeof(wb));
    AI(50778, 3, 1, 21);
    AP(50829, 4, 4, active, sizeof(active));
    AP(51044, 10, 1, fr, sizeof(fr));
    #undef AI
    #undef AP

    hdr[0] = 'I'; hdr[1] = 'I'; r_put16(hdr + 2, 42); r_put32(hdr + 4, 8);
    r_put16(hdr + 8, (uint16_t)ne);
    uint32_t extra = 8u + 2u + (uint32_t)ne * 12u + 4u;
    for (int i = 0; i < ne; i++) {
        uint8_t *rec = hdr + 10u + (uint32_t)i * 12u;
        r_put16(rec, es[i].tag); r_put16(rec + 2, es[i].typ); r_put32(rec + 4, es[i].cnt);
        if (es[i].ptr && es[i].bytes > 4u) {
            r_put32(rec + 8, extra);
            memcpy(hdr + extra, es[i].ptr, es[i].bytes);
            extra = (extra + es[i].bytes + 1u) & ~1u;
        } else if (es[i].ptr) memcpy(rec + 8, es[i].ptr, es[i].bytes);
        else r_put32(rec + 8, es[i].val);
    }
}

int fx30_raw_set_armed(const struct fx30_raw_ops *ops, int fd_dmm, int enable, char *diag, size_t dcap) {
    uint32_t did = 0;
    uint64_t dp = ops->dmm_alloc(ops->ctx, 0x1000u, &did);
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
        if (did) ops->dmm_free(ops->ctx, did);
        if (diag) snprintf(diag, dcap, "RAW_DMA_ERR");
        return -1;
    }

    uint8_t d[16];
    int rc = -2;
    if (ops->cp_read(ops->ctx, fd_dma, dp, dva, CP_HDMI_DBG_BASE, d, 16u) == 0) {
        if (enable) {
            int already = (d[3]==1 && d[9]==1 && d[11]==0 && d[12]==1 && d[13]==1 && d[14]==1);
            if (already) {
                d[12] = 0; d[13] = 0; d[14] = 0;
                (void)ops->cp_write(ops->ctx, fd_dma, dp, dva, CP_HDMI_DBG_BASE, d, 16u);
                usleep(120000u);
            }
            d[3]=1; d[5]=1; d[6]=1; d[7]=1; d[8]=1; d[9]=1; d[10]=1; d[11]=0; d[12]=1; d[13]=1; d[14]=1;
            rc = (ops->cp_write(ops->ctx, fd_dma, dp, dva, CP_HDMI_DBG_BASE, d, 16u) == 0) ? 0 : -3;
        } else {
            d[3]=0; d[5]=0; d[6]=0; d[7]=0; d[8]=0; d[9]=0; d[10]=0; d[11]=0; d[12]=0; d[13]=0; d[14]=0;
            rc = (ops->cp_write(ops->ctx, fd_dma, dp, dva, CP_HDMI_DBG_BASE, d, 16u) == 0) ? 0 : -3;
        }
    }

    if (dm != MAP_FAILED) munmap(dm, dlen);
    if (fd_dma >= 0) close(fd_dma);
    if (did) ops->dmm_free(ops->ctx, did);
    if (diag) snprintf(diag, dcap, "%s", rc == 0 ? (enable ? "RAW_ARMED" : "RAW_OFF") : "RAW_CP_ERR");
    return rc;
}

static int try_exfat_dev(const char *part_dev, const char *whole_dev,
                         struct pool_ext *exts, int max_exts, uint64_t *out_size,
                         char *out_dev, size_t dcap) {
    int fd = open(part_dev, O_RDONLY);
    if (fd >= 0) {
        int n = exfat_resolve_pool(fd, 0, exts, max_exts, out_size);
        close(fd);
        if (n > 0) { snprintf(out_dev, dcap, "%s", part_dev); return n; }
    }
    fd = open(whole_dev, O_RDONLY);
    if (fd >= 0) {
        int n = exfat_resolve_pool(fd, 0, exts, max_exts, out_size);
        if (n <= 0) {
            uint8_t gpt[512];
            if (pread(fd, gpt, 512, 512) == 512 && memcmp(gpt, "EFI PART", 8) == 0) {
                uint64_t ent_lba = r_rd64(gpt + 72);
                uint32_t num_ent = r_rd32(gpt + 80), ent_sz = r_rd32(gpt + 84);
                if (ent_sz >= 128 && ent_sz <= 512 && ent_lba >= 2) {
                    uint32_t lim = (num_ent > 16u) ? 16u : num_ent;
                    uint8_t ent[512];
                    for (uint32_t pi = 0; pi < lim; pi++) {
                        if (pread(fd, ent, ent_sz, (off_t)(ent_lba * 512ULL + (uint64_t)pi * ent_sz)) != (ssize_t)ent_sz) break;
                        uint64_t flba = r_rd64(ent + 32), llba = r_rd64(ent + 40);
                        if (flba > 0 && llba > flba && ((flba * 512ULL) % 4096ULL) == 0) {
                            n = exfat_resolve_pool(fd, flba * 512ULL, exts, max_exts, out_size);
                            if (n > 0) break;
                        }
                    }
                }
            }
        }
        if (n <= 0) {
            uint8_t mbr[512];
            if (pread(fd, mbr, 512, 0) == 512 && mbr[510] == 0x55 && mbr[511] == 0xaa) {
                for (int pi = 0; pi < 4; pi++) {
                    uint32_t lba = r_rd32(mbr + 0x1be + pi * 16 + 8);
                    uint32_t nsec = r_rd32(mbr + 0x1be + pi * 16 + 12);
                    if (lba > 0 && nsec > 0 && ((uint64_t)lba * 512ULL) % 4096ULL == 0) {
                        n = exfat_resolve_pool(fd, (uint64_t)lba * 512ULL, exts, max_exts, out_size);
                        if (n > 0) break;
                    }
                }
            }
        }
        close(fd);
        if (n > 0) { snprintf(out_dev, dcap, "%s", whole_dev); return n; }
    }
    return -1;
}

static int pread_exts(int raw_fd, const struct pool_ext *exts, int nexts, uint8_t *buf, uint64_t foff, size_t len) {
    size_t done = 0;
    while (done < len) {
        uint64_t cur = foff + (uint64_t)done;
        int f = -1;
        for (int i = 0; i < nexts; i++) {
            if (cur >= exts[i].file_off && cur < exts[i].file_off + exts[i].len) { f = i; break; }
        }
        if (f < 0) return EFAULT;
        uint64_t in_e = cur - exts[f].file_off, avail = exts[f].len - in_e;
        size_t take = (len - done < avail) ? (len - done) : (size_t)avail;
        uint64_t doff = exts[f].dev_off + in_e;
        size_t sub = 0;
        while (sub < take) {
            ssize_t r = pread(raw_fd, buf + done + sub, take - sub, (off_t)(doff + sub));
            if (r <= 0) return errno ? errno : EIO;
            sub += (size_t)r;
        }
        done += take;
    }
    return 0;
}

static int write_aio_seq(int raw_fd, aio_context_t aio_ctx, int use_aio,
                         const struct pool_ext *exts, int nexts,
                         const uint8_t *buf, uint64_t foff, size_t len) {
    struct iocb cbs[MAX_AIO_REQS], *ptrs[MAX_AIO_REQS];
    struct io_event evs[MAX_AIO_REQS];
    size_t done = 0;
    while (done < len) {
        int nreq = 0;
        while (done < len && nreq < MAX_AIO_REQS) {
            uint64_t cur = foff + (uint64_t)done;
            int f = -1;
            for (int i = 0; i < nexts; i++) {
                if (cur >= exts[i].file_off && cur < exts[i].file_off + exts[i].len) { f = i; break; }
            }
            if (f < 0) return EFAULT;
            uint64_t in_e = cur - exts[f].file_off, avail = exts[f].len - in_e;
            size_t take = (len - done < avail) ? (len - done) : (size_t)avail;
            if (take > AIO_CHUNK_BYTES) take = AIO_CHUNK_BYTES;
            uint64_t doff = exts[f].dev_off + in_e;
            if (!use_aio) {
                size_t sub = 0;
                while (sub < take) {
                    ssize_t w = pwrite(raw_fd, buf + done + sub, take - sub, (off_t)(doff + sub));
                    if (w <= 0) return errno ? errno : EIO;
                    sub += (size_t)w;
                }
            } else {
                memset(&cbs[nreq], 0, sizeof(cbs[nreq]));
                cbs[nreq].aio_fildes = (uint32_t)raw_fd;
                cbs[nreq].aio_lio_opcode = IOCB_CMD_PWRITE;
                cbs[nreq].aio_buf = (uint64_t)(uintptr_t)(buf + done);
                cbs[nreq].aio_nbytes = take;
                cbs[nreq].aio_offset = (int64_t)doff;
                ptrs[nreq] = &cbs[nreq];
                nreq++;
            }
            done += take;
        }
        if (use_aio && nreq > 0) {
            int sub = 0;
            while (sub < nreq) {
                long r = syscall(SYS_io_submit, aio_ctx, (long)(nreq - sub), ptrs + sub);
                if (r <= 0) return (r < 0 && errno) ? errno : EIO;
                sub += (int)r;
            }
            int got = 0;
            while (got < nreq) {
                long r = syscall(SYS_io_getevents, aio_ctx, (long)(nreq - got), (long)(nreq - got), evs, NULL);
                if (r < 0) { if (errno == EINTR) continue; return errno; }
                for (long i = 0; i < r; i++) {
                    if (evs[i].res < 0) return (int)(-evs[i].res);
                    if ((uint64_t)evs[i].res != ((struct iocb *)(uintptr_t)evs[i].obj)->aio_nbytes) return EIO;
                }
                got += (int)r;
            }
        }
    }
    return 0;
}

struct raw_rec_ctx {
    pthread_t       copy_tids[N_COPY_WORKERS], writer_tid, watch_tid;
    pthread_mutex_t c_mtx, w_mtx;
    pthread_cond_t  c_start, c_done, w_cond;
    const uint8_t  *c_src;
    uint8_t        *c_dst;
    uint32_t        c_len, c_gen;
    int             c_remaining, c_stop;

    uint8_t        *dng_buf[2];
    int             w_slot_ready[2], w_stop, w_err, w_raw_fd, w_use_aio;
    uint32_t        w_slot_fnum[2], w_clip_max_frames, w_frames_written;
    aio_context_t   w_aio_ctx;
    struct pool_ext *exts;
    int             nexts;
    uint64_t        w_clip_start_off, w_tot_us, w_last_us;

    const struct fx30_raw_ops *ops;
    volatile sig_atomic_t *quit_flag;
    volatile int    stop_req, watch_stop;
};
struct raw_copy_arg { struct raw_rec_ctx *e; int idx; };

static void *raw_copy_worker(void *arg) {
    struct raw_copy_arg *ca = (struct raw_copy_arg *)arg;
    struct raw_rec_ctx *e = ca->e; int idx = ca->idx;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(idx % 3, &set);
    (void)sched_setaffinity(0, sizeof(set), &set);
    struct sched_param sp = { .sched_priority = 25 };
    (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    uint32_t my_gen = 0;
    for (;;) {
        pthread_mutex_lock(&e->c_mtx);
        while (e->c_gen == my_gen && !e->c_stop) pthread_cond_wait(&e->c_start, &e->c_mtx);
        if (e->c_stop) { pthread_mutex_unlock(&e->c_mtx); break; }
        my_gen = e->c_gen;
        uint32_t tot = e->c_len;
        uint32_t slice = (tot / N_COPY_WORKERS) & ~4095u;
        uint32_t off = (uint32_t)idx * slice;
        uint32_t len = (idx == N_COPY_WORKERS - 1) ? (tot - off) : slice;
        const uint8_t *src = e->c_src + off;
        uint8_t *dst = e->c_dst + off;
        pthread_mutex_unlock(&e->c_mtx);

        if (len > 0) { r_dcache_inval(src, len); memcpy(dst, src, len); }

        pthread_mutex_lock(&e->c_mtx);
        if (--e->c_remaining == 0) pthread_cond_signal(&e->c_done);
        pthread_mutex_unlock(&e->c_mtx);
    }
    return NULL;
}

static void *raw_writer_thread(void *arg) {
    struct raw_rec_ctx *e = (struct raw_rec_ctx *)arg;
    struct sched_param sp = { .sched_priority = 30 };
    (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    int next_slot = 0;
    for (;;) {
        pthread_mutex_lock(&e->w_mtx);
        while (!e->w_slot_ready[next_slot] && !e->w_stop) pthread_cond_wait(&e->w_cond, &e->w_mtx);
        if (!e->w_slot_ready[next_slot] && e->w_stop) { pthread_mutex_unlock(&e->w_mtx); break; }
        uint32_t fnum = e->w_slot_fnum[next_slot];
        uint8_t *buf = e->dng_buf[next_slot];
        pthread_mutex_unlock(&e->w_mtx);

        uint64_t t0 = raw_mono_us();
        int err = (fnum > e->w_clip_max_frames) ? ENOSPC
                  : write_aio_seq(e->w_raw_fd, e->w_aio_ctx, e->w_use_aio, e->exts, e->nexts,
                                  buf, e->w_clip_start_off + (uint64_t)(fnum - 1u) * (uint64_t)RAW_FILE_BYTES, RAW_FILE_BYTES);
        uint64_t dt = raw_mono_us() - t0;

        pthread_mutex_lock(&e->w_mtx);
        e->w_tot_us += dt; e->w_last_us = dt;
        if (err) e->w_err = err;
        else e->w_frames_written++;
        e->w_slot_ready[next_slot] = 0;
        pthread_cond_broadcast(&e->w_cond);
        pthread_mutex_unlock(&e->w_mtx);
        next_slot ^= 1;
    }
    return NULL;
}

static void *raw_stop_watcher(void *arg) {
    struct raw_rec_ctx *e = (struct raw_rec_ctx *)arg;
    uint64_t t0 = raw_mono_us();
    while (!e->watch_stop && (raw_mono_us() - t0) < 350000ULL) usleep(15000u);
    int prev = 0; uint64_t down_us = 0, last_osd = 0;
    while (!e->watch_stop && !(*e->quit_flag)) {
        int btn = e->ops->del_pressed(e->ops->ctx);
        uint64_t now = raw_mono_us();
        if (btn && !prev) down_us = now;
        if (!btn && prev && (now - down_us) >= 20000ULL && (now - down_us) < 1200000ULL) {
            e->stop_req = 1;
            break;
        }
        prev = btn;
        if (now - last_osd >= 150000ULL) { e->ops->osd_bar(e->ops->ctx, RGBA4444_RED); last_osd = now; }
        usleep(15000u);
    }
    return NULL;
}

int fx30_raw_record_clip(const struct fx30_raw_ops *ops, int fd_dmm,
                         volatile sig_atomic_t *quit_flag, char *summary, size_t scap) {
    struct raw_rec_ctx e;
    memset(&e, 0, sizeof(e));
    e.w_raw_fd = -1; e.ops = ops; e.quit_flag = quit_flag;

    e.exts = (struct pool_ext *)malloc(MAX_POOL_EXTENTS * sizeof(struct pool_ext));
    if (!e.exts) { snprintf(summary, scap, "RAW: OOM"); return -1; }

    char pool_dev[64] = "";
    uint64_t pool_bytes = 0;
    int n_ext = try_exfat_dev("/dev/sda1", "/dev/sda", e.exts, MAX_POOL_EXTENTS, &pool_bytes, pool_dev, sizeof(pool_dev));
    if (n_ext <= 0) n_ext = try_exfat_dev("/dev/nvme0n1p1", "/dev/nvme0n1", e.exts, MAX_POOL_EXTENTS, &pool_bytes, pool_dev, sizeof(pool_dev));
    if (n_ext <= 0 || pool_bytes < POOL_DATA_START + (uint64_t)RAW_FILE_BYTES * 5ULL) {
        free(e.exts);
        snprintf(summary, scap, "RAW: NO RAW_POOL.FX3");
        return -2;
    }
    e.nexts = n_ext;

    e.w_raw_fd = open(pool_dev, O_RDWR | O_DIRECT);
    if (e.w_raw_fd < 0) { free(e.exts); snprintf(summary, scap, "RAW: OPEN DEV ERR"); return -3; }

    uint8_t *idx_buf = NULL;
    if (posix_memalign((void **)&idx_buf, 4096u, POOL_DATA_START) != 0 ||
        pread_exts(e.w_raw_fd, e.exts, e.nexts, idx_buf, 0, POOL_DATA_START) != 0) {
        free(idx_buf); close(e.w_raw_fd); free(e.exts);
        snprintf(summary, scap, "RAW: POOL READ ERR");
        return -4;
    }
    struct fx3_pool_index *pidx = (struct fx3_pool_index *)idx_buf;
    if (memcmp(pidx->magic, "FX3POOL3", 8) != 0 || pidx->version != 3u ||
        pidx->next_write_off < POOL_DATA_START || pidx->next_write_off > pool_bytes) {
        memset(pidx, 0, POOL_DATA_START);
        memcpy(pidx->magic, "FX3POOL3", 8);
        pidx->version = 3u;
        pidx->pool_size = pool_bytes;
        pidx->next_write_off = POOL_DATA_START;
        pidx->trimmed = 0u;
    }
    if (pidx->num_clips >= POOL_MAX_CLIPS ||
        pidx->next_write_off + (uint64_t)RAW_FILE_BYTES * 2ULL > pool_bytes) {
        free(idx_buf); close(e.w_raw_fd); free(e.exts);
        snprintf(summary, scap, "RAW: POOL FULL!");
        return -5;
    }
    if (!pidx->trimmed) {
        if (strstr(pool_dev, "nvme") != NULL) {
            for (int i = 0; i < e.nexts; i++) {
                uint64_t off = e.exts[i].dev_off, len = e.exts[i].len;
                if (e.exts[i].file_off == 0) { if (len <= POOL_DATA_START) continue; off += POOL_DATA_START; len -= POOL_DATA_START; }
                uint64_t rng[2] = { off, len };
                (void)ioctl(e.w_raw_fd, BLKDISCARD, rng);
            }
        }
        pidx->trimmed = 1u;
    }

    e.w_clip_start_off = pidx->next_write_off;
    e.w_clip_max_frames = (uint32_t)((pool_bytes - e.w_clip_start_off) / (uint64_t)RAW_FILE_BYTES);
    uint32_t clip_id = pidx->num_clips + 1u;
    if (syscall(SYS_io_setup, (unsigned)MAX_AIO_REQS, &e.w_aio_ctx) == 0) e.w_use_aio = 1;

    uint32_t dmm_id = 0;
    uint64_t dmm_phys = ops->dmm_alloc(ops->ctx, DMM_NEED_BYTES, &dmm_id);
    int fd_dma = open("/dev/pcidma", O_RDWR);
    void *dmm_map = MAP_FAILED; size_t dmm_mlen = 0; uint8_t *dmm_va = NULL;
    if (dmm_phys && dmm_id && fd_dma >= 0) {
        uint64_t pg = dmm_phys & ~0xFFFULL, po = dmm_phys - pg;
        dmm_mlen = (size_t)((po + DMM_NEED_BYTES + 0xFFFULL) & ~0xFFFULL);
        dmm_map = mmap(NULL, dmm_mlen, PROT_READ | PROT_WRITE, MAP_SHARED, fd_dmm, (off_t)pg);
        if (dmm_map != MAP_FAILED) dmm_va = (uint8_t *)dmm_map + po;
    }
    if (!dmm_va ||
        posix_memalign((void **)&e.dng_buf[0], 4096u, RAW_FILE_BYTES) != 0 ||
        posix_memalign((void **)&e.dng_buf[1], 4096u, RAW_FILE_BYTES) != 0) {
        snprintf(summary, scap, "RAW: DMM/BUF ERR");
        goto cleanup;
    }
    memset(e.dng_buf[0], 0, RAW_HDR_BYTES);
    memset(e.dng_buf[1], 0, RAW_HDR_BYTES);
    build_fx30_dng_header(e.dng_buf[0], RAW_REC_W, RAW_MAX_H);
    build_fx30_dng_header(e.dng_buf[1], RAW_REC_W, RAW_MAX_H);

    pthread_mutex_init(&e.c_mtx, NULL); pthread_cond_init(&e.c_start, NULL); pthread_cond_init(&e.c_done, NULL);
    pthread_mutex_init(&e.w_mtx, NULL); pthread_cond_init(&e.w_cond, NULL);

    struct raw_copy_arg cargs[N_COPY_WORKERS];
    for (int i = 0; i < N_COPY_WORKERS; i++) { cargs[i].e = &e; cargs[i].idx = i; pthread_create(&e.copy_tids[i], NULL, raw_copy_worker, &cargs[i]); }
    pthread_create(&e.writer_tid, NULL, raw_writer_thread, &e);
    pthread_create(&e.watch_tid, NULL, raw_stop_watcher, &e);

    ops->osd_bar(ops->ctx, RGBA4444_RED);

    uint64_t ctl_phys = dmm_phys + 2u * DMA_CHUNK_BYTES;
    uint8_t *ctl_va   = dmm_va   + 2u * DMA_CHUNK_BYTES;
    uint32_t last_cnt = 0, fnum = 0, dropped = 0;
    uint64_t tot_dma_us = 0, t_clip0 = raw_mono_us(), t_wait0 = t_clip0;
    int cur_slot = 0;

    while (!(*quit_flag) && !e.stop_req && !e.w_err) {
        uint8_t meta4[4], ssrw64[64];
        if (ops->cp_read(ops->ctx, fd_dma, ctl_phys, ctl_va, CP_SYNCRAW_META, meta4, 4u) != 0) { usleep(1000u); continue; }
        uint32_t cur_cnt = r_rd32(meta4);
        if (cur_cnt == 0u || cur_cnt == last_cnt) {
            if (fnum == 0 && (raw_mono_us() - t_wait0) > 3500000ULL) { snprintf(summary, scap, "RAW: HDMI RAW OFF?"); break; }
            usleep(700u); continue;
        }
        if (ops->cp_read(ops->ctx, fd_dma, ctl_phys, ctl_va, CP_SSRW_DESC, ssrw64, 64u) != 0) { usleep(1000u); continue; }
        uint64_t raw_phys = r_rd64(ssrw64 + 0x08);
        uint16_t sw = r_rd16(ssrw64 + 0x20), sh = r_rd16(ssrw64 + 0x22);
        if (raw_phys < 0x500000000ULL || raw_phys >= 0x900000000ULL || sw != RAW_REC_W || sh < RAW_MAX_H) { usleep(1000u); continue; }
        if (fnum == 0) t_clip0 = raw_mono_us();
        if (last_cnt != 0u && cur_cnt > last_cnt + 2u) dropped += (cur_cnt - last_cnt) / 2u - 1u;
        last_cnt = cur_cnt;

        uint64_t src_base = (raw_phys >= 0x800000000ULL) ? (raw_phys - 0x800000000ULL) : raw_phys;

        pthread_mutex_lock(&e.w_mtx);
        while (e.w_slot_ready[cur_slot] && !e.w_err) pthread_cond_wait(&e.w_cond, &e.w_mtx);
        pthread_mutex_unlock(&e.w_mtx);
        if (e.w_err) break;

        uint32_t nch = (RAW_DATA_BYTES + DMA_CHUNK_BYTES - 1u) / DMA_CHUNK_BYTES;
        uint32_t ch_len0 = (RAW_DATA_BYTES > DMA_CHUNK_BYTES) ? DMA_CHUNK_BYTES : RAW_DATA_BYTES;
        uint64_t td0 = raw_mono_us();
        int drc = raw_pcidma64(fd_dma, src_base, dmm_phys, ch_len0);

        for (uint32_t c = 0; c < nch && drc == 0; c++) {
            uint32_t cur_off = c * DMA_CHUNK_BYTES;
            uint32_t cur_len = (RAW_DATA_BYTES - cur_off > DMA_CHUNK_BYTES) ? DMA_CHUNK_BYTES : (RAW_DATA_BYTES - cur_off);
            uint32_t slot_off = (c & 1u) * DMA_CHUNK_BYTES;

            pthread_mutex_lock(&e.c_mtx);
            e.c_src = dmm_va + slot_off;
            e.c_dst = e.dng_buf[cur_slot] + RAW_HDR_BYTES + cur_off;
            e.c_len = cur_len;
            e.c_remaining = N_COPY_WORKERS;
            e.c_gen++;
            pthread_cond_broadcast(&e.c_start);
            pthread_mutex_unlock(&e.c_mtx);

            if (c + 1u < nch) {
                uint32_t nxt_off = (c + 1u) * DMA_CHUNK_BYTES;
                uint32_t nxt_len = (RAW_DATA_BYTES - nxt_off > DMA_CHUNK_BYTES) ? DMA_CHUNK_BYTES : (RAW_DATA_BYTES - nxt_off);
                uint32_t nxt_slot = ((c + 1u) & 1u) * DMA_CHUNK_BYTES;
                drc = raw_pcidma64(fd_dma, src_base + nxt_off, dmm_phys + nxt_slot, nxt_len);
            }

            pthread_mutex_lock(&e.c_mtx);
            while (e.c_remaining > 0) pthread_cond_wait(&e.c_done, &e.c_mtx);
            pthread_mutex_unlock(&e.c_mtx);
        }
        tot_dma_us += raw_mono_us() - td0;
        if (drc != 0) { dropped++; continue; }

        fnum++;
        pthread_mutex_lock(&e.w_mtx);
        e.w_slot_fnum[cur_slot] = fnum;
        e.w_slot_ready[cur_slot] = 1;
        pthread_cond_broadcast(&e.w_cond);
        pthread_mutex_unlock(&e.w_mtx);
        cur_slot ^= 1;
    }

    e.watch_stop = 1; pthread_join(e.watch_tid, NULL);
    pthread_mutex_lock(&e.c_mtx); e.c_stop = 1; pthread_cond_broadcast(&e.c_start); pthread_mutex_unlock(&e.c_mtx);
    for (int i = 0; i < N_COPY_WORKERS; i++) pthread_join(e.copy_tids[i], NULL);
    pthread_mutex_lock(&e.w_mtx); e.w_stop = 1; pthread_cond_broadcast(&e.w_cond); pthread_mutex_unlock(&e.w_mtx);
    pthread_join(e.writer_tid, NULL);

    pthread_mutex_destroy(&e.c_mtx); pthread_cond_destroy(&e.c_start); pthread_cond_destroy(&e.c_done);
    pthread_mutex_destroy(&e.w_mtx); pthread_cond_destroy(&e.w_cond);
    ops->osd_bar(ops->ctx, RGBA4444_CLEAR);

    if (e.w_frames_written > 0) {
        double secs = (double)(raw_mono_us() - t_clip0) / 1000000.0;
        double fps = (secs > 0.01) ? ((double)e.w_frames_written / secs) : 0.0;
        double avg_wr = (double)e.w_tot_us / 1000.0 / e.w_frames_written;
        double mbs = (avg_wr > 0.1) ? ((double)RAW_FILE_BYTES / 1048576.0 / (avg_wr / 1000.0)) : 0.0;
        struct fx3_pool_clip *cl = &pidx->clips[pidx->num_clips++];
        memset(cl, 0, sizeof(*cl));
        cl->clip_id = clip_id; cl->width = RAW_REC_W; cl->height = RAW_MAX_H; cl->active_w = RAW_REC_W;
        cl->frame_bytes = RAW_FILE_BYTES; cl->frames = e.w_frames_written; cl->dropped = dropped;
        cl->scale_v_num = 1u; cl->scale_v_den = 1u; cl->w_err = (uint32_t)e.w_err;
        cl->start_off = e.w_clip_start_off; cl->avg_fps = (float)fps; cl->avg_mbs = (float)mbs;
        snprintf(cl->info, sizeof(cl->info), "suite %s dma=%.1f wr=%.1fms",
                 pool_dev, fnum ? ((double)tot_dma_us / 1000.0 / fnum) : 0.0, avg_wr);
        pidx->next_write_off = e.w_clip_start_off + (uint64_t)e.w_frames_written * (uint64_t)RAW_FILE_BYTES;
        (void)write_aio_seq(e.w_raw_fd, e.w_aio_ctx, 0, e.exts, e.nexts, idx_buf, 0, POOL_DATA_START);
        snprintf(summary, scap, "RAW:%uf %.1ffps %.0fMB/s", e.w_frames_written, fps, mbs);
    } else if (!summary[0]) {
        snprintf(summary, scap, "RAW: 0 FRAMES (err=%d)", e.w_err);
    }

cleanup:
    if (e.w_use_aio) (void)syscall(SYS_io_destroy, e.w_aio_ctx);
    if (e.w_raw_fd >= 0) { fdatasync(e.w_raw_fd); close(e.w_raw_fd); }
    if (dmm_map != MAP_FAILED) munmap(dmm_map, dmm_mlen);
    if (fd_dma >= 0) close(fd_dma);
    if (dmm_id) ops->dmm_free(ops->ctx, dmm_id);
    free(e.dng_buf[0]); free(e.dng_buf[1]); free(idx_buf); free(e.exts);
    return (int)e.w_frames_written;
}
