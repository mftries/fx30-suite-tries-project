/* Sony ILME-FX30 (Ver. 6.01) — Bare-metal exFAT Backup Engine (Slot 1 RO -> USB-C SSD RW)
 *
 * Zero kernel exfat.ko required!
 * - Source (Slot 1: /dev/nvme0n1 CFexpress or /dev/mmca / /dev/mmcb SD): opened STRICTLY O_RDONLY.
 * - Destination (SSD: /dev/sda): opened O_RDWR ONLY when im.elf Slot-2 redirect is NOT active.
 * - Copies PRIVATE/M4ROOT/CLIP, PRIVATE/M4ROOT/SUB, PRIVATE/M4ROOT/THMBNL, DCIM into /FX30_BACKUP/...
 * - Incremental: skips files that already exist on SSD with identical size.
 * - Power-loss safe: writes file data clusters FIRST, flushes/fsyncs, updates Allocation Bitmap
 *   and writes the valid exFAT Entry Set (0x85/0xC0/0xC1 with spec checksum & up-case name hash) LAST.
 * - Free-space check before each file, clean abort callback (MENU/Trash hold), live progress callback.
 */
#pragma once
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#ifndef EXBK_MAX_PATH
#define EXBK_MAX_PATH 260
#endif

static inline uint16_t exbk_rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t exbk_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t exbk_rd64(const uint8_t *p) { return (uint64_t)exbk_rd32(p) | ((uint64_t)exbk_rd32(p + 4) << 32); }
static inline void exbk_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void exbk_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void exbk_wr64(uint8_t *p, uint64_t v) { exbk_wr32(p, (uint32_t)v); exbk_wr32(p + 4, (uint32_t)(v >> 32)); }

static inline char exbk_ascii_upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}
static int exbk_ascii_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (exbk_ascii_upper(*a++) != exbk_ascii_upper(*b++)) return 0;
    }
    return (*a == *b);
}

static uint16_t exbk_name_hash_utf16(const uint16_t *name, uint32_t len, const uint16_t *upcase, uint32_t upcase_cnt) {
    uint16_t hash = 0;
    for (uint32_t i = 0; i < len; i++) {
        uint16_t u = name[i];
        if (upcase && u < upcase_cnt) u = upcase[u];
        else if (u >= 'a' && u <= 'z') u = (uint16_t)(u - 32);
        uint8_t b0 = (uint8_t)(u & 0xffu);
        uint8_t b1 = (uint8_t)(u >> 8);
        hash = (uint16_t)(((hash & 1u) ? 0x8000u : 0u) + (hash >> 1) + b0);
        hash = (uint16_t)(((hash & 1u) ? 0x8000u : 0u) + (hash >> 1) + b1);
    }
    return hash;
}

static uint16_t exbk_entry_set_checksum(const uint8_t *entries, uint32_t n_entries) {
    uint16_t sum = 0;
    uint32_t total = n_entries * 32u;
    for (uint32_t i = 0; i < total; i++) {
        if (i == 2u || i == 3u) continue;
        sum = (uint16_t)(((sum & 1u) ? 0x8000u : 0u) + (sum >> 1) + entries[i]);
    }
    return sum;
}

#ifdef EXBK_ENABLE_CRC32
static uint32_t exbk_crc32_step(uint32_t crc, const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc;
}
#endif

/* Parse MBR/GPT/Superfloppy to locate an exFAT partition offset. Returns 0 on success. */
static int exbk_find_exfat_part(int fd, uint64_t *out_part_off) {
    uint8_t s0[512];
    if (pread(fd, s0, 512, 0) != 512) return -1;
    if (memcmp(s0 + 3, "EXFAT   ", 8) == 0 && s0[510] == 0x55 && s0[511] == 0xaa) {
        *out_part_off = 0;
        return 0;
    }
    if (s0[510] != 0x55 || s0[511] != 0xaa) return -2;
    for (int p = 0; p < 4; p++) {
        const uint8_t *e = s0 + 446 + p * 16;
        uint8_t type = e[4];
        uint32_t lba = exbk_rd32(e + 8);
        uint32_t cnt = exbk_rd32(e + 12);
        if (!type || !lba || !cnt) continue;
        if (type == 0xee) {
            /* GPT */
            uint8_t gpt[512];
            if (pread(fd, gpt, 512, 512) != 512 || memcmp(gpt, "EFI PART", 8) != 0) return -3;
            uint64_t pent_lba = exbk_rd64(gpt + 72);
            uint32_t pent_cnt = exbk_rd32(gpt + 80);
            uint32_t pent_sz  = exbk_rd32(gpt + 84);
            if (pent_cnt > 32) pent_cnt = 32;
            if (pent_sz < 128 || pent_sz > 256) return -4;
            for (uint32_t g = 0; g < pent_cnt; g++) {
                uint8_t pe[256];
                if (pread(fd, pe, pent_sz, (off_t)(pent_lba * 512ULL + (uint64_t)g * pent_sz)) != (ssize_t)pent_sz) break;
                uint64_t first_lba = exbk_rd64(pe + 32);
                if (!first_lba) continue;
                uint8_t vbr[512];
                uint64_t off = first_lba * 512ULL;
                if (pread(fd, vbr, 512, (off_t)off) == 512 &&
                    memcmp(vbr + 3, "EXFAT   ", 8) == 0 && vbr[510] == 0x55 && vbr[511] == 0xaa) {
                    *out_part_off = off;
                    return 0;
                }
            }
            return -5;
        }
        uint64_t off = (uint64_t)lba * 512ULL;
        uint8_t vbr[512];
        if (pread(fd, vbr, 512, (off_t)off) == 512 &&
            memcmp(vbr + 3, "EXFAT   ", 8) == 0 && vbr[510] == 0x55 && vbr[511] == 0xaa) {
            *out_part_off = off;
            return 0;
        }
    }
    return -6;
}

#define EXBK_FAT_WIN  (256u * 1024u)
#define EXBK_DIR_BYTES (1024u * 1024u)

struct exbk_vol {
    int       fd;
    int       fd_direct; /* O_DIRECT, so para os dados dos arquivos; -1 = usa fd */
    int       rw;
    uint64_t  part_off;
    uint64_t  fat_off_bytes;
    uint32_t  fat_len_bytes;
    uint64_t  heap_off_bytes;
    uint32_t  bps;
    uint32_t  clu_bytes;
    uint32_t  clu_count;
    uint32_t  root_clu;
    uint8_t   vbr_flags_dirty;
    /* FAT window cache */
    uint8_t  *fat_win;
    uint64_t  fat_win_base;
    uint32_t  fat_win_len;
    int       fat_win_dirty;
    /* Allocation bitmap (for RW volumes) */
    uint32_t  bm_first_clu;
    uint64_t  bm_data_len;
    uint8_t  *bm_buf;
    uint32_t  bm_bytes;
    int       bm_dirty;
    uint32_t  bm_hint; /* 0-based cluster index hint */
    /* Up-case table (optional, loaded from 0x82 entry in root dir) */
    uint16_t *upcase;
    uint32_t  upcase_cnt;
    /* Current cached cluster buffer for dir scans */
    uint8_t  *dir_buf;
};

struct exbk_dirent {
    int      is_dir;
    int      no_fat_chain;
    uint32_t first_clu;
    uint64_t data_len;
    uint32_t set_clu;      /* cluster containing 0x85 entry */
    uint32_t set_off;      /* byte offset inside set_clu */
    uint16_t name_utf16[256];
    uint8_t  name_len;
    char     name_ascii[256];
};

static inline uint64_t exbk_clu_off(const struct exbk_vol *v, uint32_t c) {
    return v->heap_off_bytes + (uint64_t)(c - 2u) * (uint64_t)v->clu_bytes;
}

static void exbk_vol_close(struct exbk_vol *v) {
    if (v->fd >= 0) close(v->fd);
    if (v->fd_direct >= 0) close(v->fd_direct);
    free(v->fat_win);
    free(v->bm_buf);
    free(v->upcase);
    free(v->dir_buf);
    memset(v, 0, sizeof(*v));
    v->fd = v->fd_direct = -1;
}

static int exbk_fat_flush(struct exbk_vol *v) {
    if (!v->rw || !v->fat_win || !v->fat_win_dirty || v->fat_win_base == ~0ULL) return 0;
    if (pwrite(v->fd, v->fat_win, v->fat_win_len, (off_t)(v->fat_off_bytes + v->fat_win_base)) != (ssize_t)v->fat_win_len) {
        return -1;
    }
    v->fat_win_dirty = 0;
    return 0;
}

static int exbk_fat_load_for(struct exbk_vol *v, uint32_t clu) {
    uint64_t rel = (uint64_t)clu * 4ULL;
    if (rel + 4ULL > v->fat_len_bytes) return -1;
    if (!v->fat_win) {
        v->fat_win = (uint8_t *)malloc(EXBK_FAT_WIN);
        if (!v->fat_win) return -2;
        v->fat_win_base = ~0ULL;
    }
    if (v->fat_win_base == ~0ULL || rel < v->fat_win_base || rel + 4ULL > v->fat_win_base + v->fat_win_len) {
        if (exbk_fat_flush(v) != 0) return -3;
        uint64_t base = rel & ~(uint64_t)(EXBK_FAT_WIN - 1u);
        uint32_t want = EXBK_FAT_WIN;
        if (base + want > v->fat_len_bytes) want = (uint32_t)(v->fat_len_bytes - base);
        ssize_t got = pread(v->fd, v->fat_win, want, (off_t)(v->fat_off_bytes + base));
        if (got != (ssize_t)want) return -4;
        v->fat_win_base = base;
        v->fat_win_len  = want;
        v->fat_win_dirty = 0;
    }
    return 0;
}

static uint32_t exbk_fat_get(struct exbk_vol *v, uint32_t clu) {
    if (clu < 2u || clu >= v->clu_count + 2u) return 0xffffffffu;
    if (exbk_fat_load_for(v, clu) != 0) return 0xffffffffu;
    return exbk_rd32(v->fat_win + ((uint64_t)clu * 4ULL - v->fat_win_base));
}

static int exbk_fat_set(struct exbk_vol *v, uint32_t clu, uint32_t val) {
    if (!v->rw || clu < 2u || clu >= v->clu_count + 2u) return -1;
    if (exbk_fat_load_for(v, clu) != 0) return -2;
    exbk_wr32(v->fat_win + ((uint64_t)clu * 4ULL - v->fat_win_base), val);
    v->fat_win_dirty = 1;
    return 0;
}

static uint32_t exbk_next_clu(struct exbk_vol *v, uint32_t clu, int nfc) {
    if (nfc) return (clu + 1u < v->clu_count + 2u) ? (clu + 1u) : 0xffffffffu;
    return exbk_fat_get(v, clu);
}

static int exbk_bm_get(const struct exbk_vol *v, uint32_t clu) {
    uint32_t idx = clu - 2u;
    uint32_t byte_i = idx >> 3;
    if (byte_i >= v->bm_bytes) return 1;
    return (v->bm_buf[byte_i] >> (idx & 7u)) & 1u;
}
static void exbk_bm_set(struct exbk_vol *v, uint32_t clu, int used) {
    uint32_t idx = clu - 2u;
    uint32_t byte_i = idx >> 3;
    if (byte_i >= v->bm_bytes) return;
    if (used) v->bm_buf[byte_i] |= (uint8_t)(1u << (idx & 7u));
    else      v->bm_buf[byte_i] &= (uint8_t)~(1u << (idx & 7u));
    v->bm_dirty = 1;
}

static int exbk_bm_flush(struct exbk_vol *v) {
    if (!v->rw || !v->bm_buf || !v->bm_dirty) return 0;
    uint64_t off = exbk_clu_off(v, v->bm_first_clu);
    if (pwrite(v->fd, v->bm_buf, v->bm_bytes, (off_t)off) != (ssize_t)v->bm_bytes) return -1;
    v->bm_dirty = 0;
    return 0;
}

static uint64_t exbk_free_bytes(const struct exbk_vol *v) {
    if (!v->bm_buf) return 0;
    uint64_t free_clu = 0;
    uint32_t full_bytes = v->clu_count >> 3;
    for (uint32_t i = 0; i < full_bytes; i++) {
        uint8_t b = (uint8_t)~v->bm_buf[i];
        if (!b) continue;
        free_clu += (uint64_t)__builtin_popcount(b);
    }
    for (uint32_t c = (full_bytes << 3) + 2u; c < v->clu_count + 2u; c++) {
        if (!exbk_bm_get(v, c)) free_clu++;
    }
    return free_clu * (uint64_t)v->clu_bytes;
}

/* Open and parse an exFAT volume. For rw=1, also loads Allocation Bitmap & Up-case Table. */
static int exbk_vol_open(const char *dev_path, int rw, struct exbk_vol *v) {
    memset(v, 0, sizeof(*v));
    v->fd = v->fd_direct = -1;
    v->fat_win_base = ~0ULL;

    int fd = open(dev_path, rw ? O_RDWR : O_RDONLY);
    if (fd < 0) return -1;
    uint64_t part_off = 0;
    if (exbk_find_exfat_part(fd, &part_off) != 0) { close(fd); return -2; }

    uint8_t vbr[512];
    if (pread(fd, vbr, 512, (off_t)part_off) != 512) { close(fd); return -3; }
    uint8_t bps_sh = vbr[108], spc_sh = vbr[109], nfats = vbr[110];
    if (bps_sh < 9 || bps_sh > 12 || spc_sh > 25 - bps_sh || nfats < 1) { close(fd); return -4; }
    uint32_t bps = 1u << bps_sh;
    uint32_t clu_bytes = 1u << (bps_sh + spc_sh);
    uint32_t fat_off = exbk_rd32(vbr + 80);
    uint32_t fat_len = exbk_rd32(vbr + 84);
    uint32_t heap_off = exbk_rd32(vbr + 88);
    uint32_t clu_cnt = exbk_rd32(vbr + 92);
    uint32_t root_clu = exbk_rd32(vbr + 96);
    if (root_clu < 2u || clu_cnt < 2u || heap_off < fat_off || clu_bytes > 32u * 1024u * 1024u) { close(fd); return -5; }
    if (nfats > 1 && rw) { close(fd); return -6; } /* refuse rare TexFAT 2-FAT volumes in RW mode */

    v->fd = fd;
    if (clu_bytes >= 4096u) v->fd_direct = open(dev_path, (rw ? O_RDWR : O_RDONLY) | O_DIRECT);
    v->rw = rw;
    v->part_off = part_off;
    v->bps = bps;
    v->clu_bytes = clu_bytes;
    v->clu_count = clu_cnt;
    v->root_clu = root_clu;
    v->fat_off_bytes = part_off + (uint64_t)fat_off * (uint64_t)bps;
    v->fat_len_bytes = fat_len * bps;
    v->heap_off_bytes = part_off + (uint64_t)heap_off * (uint64_t)bps;
    v->dir_buf = (uint8_t *)malloc(clu_bytes);
    if (!v->dir_buf) { exbk_vol_close(v); return -7; }

    /* Scan root dir for Allocation Bitmap (0x81) and Up-case Table (0x82) */
    uint32_t cur = root_clu;
    int hops = 0;
    uint32_t up_clu = 0; uint64_t up_len = 0;
    while (cur >= 2u && cur < v->clu_count + 2u && hops < 64) {
        if (pread(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, cur)) != (ssize_t)v->clu_bytes) break;
        for (uint32_t o = 0; o < v->clu_bytes; o += 32u) {
            const uint8_t *e = v->dir_buf + o;
            if (e[0] == 0x00u) goto root_done;
            if (e[0] == 0x81u && !v->bm_first_clu) {
                if ((e[1] & 1u) == 0u) { /* bitmap #0 (active FAT) */
                    v->bm_first_clu = exbk_rd32(e + 20);
                    v->bm_data_len  = exbk_rd64(e + 24);
                }
            } else if (e[0] == 0x82u && !up_clu) {
                up_clu = exbk_rd32(e + 20);
                up_len = exbk_rd64(e + 24);
            }
        }
        cur = exbk_next_clu(v, cur, 0);
        hops++;
    }
root_done:

    if (rw) {
        uint64_t need_bytes = ((uint64_t)v->clu_count + 7ULL) >> 3;
        if (!v->bm_first_clu || v->bm_first_clu < 2u || v->bm_data_len < need_bytes || v->bm_data_len > 16u * 1024u * 1024u) {
            exbk_vol_close(v);
            return -8;
        }
        /* Safety: bitmap must fit contiguously inside expected cluster range for simple flush */
        uint32_t bm_clus = (uint32_t)((v->bm_data_len + v->clu_bytes - 1u) / v->clu_bytes);
        if (v->bm_first_clu + bm_clus > v->clu_count + 2u) { exbk_vol_close(v); return -9; }
        v->bm_bytes = (uint32_t)v->bm_data_len;
        v->bm_buf = (uint8_t *)malloc(v->bm_bytes);
        if (!v->bm_buf) { exbk_vol_close(v); return -10; }
        if (pread(v->fd, v->bm_buf, v->bm_bytes, (off_t)exbk_clu_off(v, v->bm_first_clu)) != (ssize_t)v->bm_bytes) {
            exbk_vol_close(v);
            return -11;
        }
        /* Verify bitmap clusters themselves are contiguous (no FAT chain break) */
        for (uint32_t k = 0; k + 1u < bm_clus; k++) {
            uint32_t nx = exbk_fat_get(v, v->bm_first_clu + k);
            if (nx != v->bm_first_clu + k + 1u && nx != 0u) {
                /* fragmented bitmap not supported in safe writer */
                exbk_vol_close(v);
                return -12;
            }
        }
        /* Optional up-case table */
        if (up_clu >= 2u && up_len >= 2u && up_len <= 131072u) {
            v->upcase = (uint16_t *)malloc((size_t)up_len);
            if (v->upcase) {
                if (pread(v->fd, v->upcase, (size_t)up_len, (off_t)exbk_clu_off(v, up_clu)) == (ssize_t)up_len) {
                    v->upcase_cnt = (uint32_t)(up_len / 2u);
                } else {
                    free(v->upcase); v->upcase = NULL;
                }
            }
        }
    }
    return 0;
}

/* Set/clear VolumeDirty bit (bit 1 of VolumeFlags at VBR+106) and update VBR checksum if needed. */
static int exbk_set_dirty(struct exbk_vol *v, int dirty) {
    if (!v->rw) return 0;
    uint8_t vbr[512];
    if (pread(v->fd, vbr, 512, (off_t)v->part_off) != 512) return -1;
    uint16_t flags = exbk_rd16(vbr + 106);
    uint16_t nflags = dirty ? (uint16_t)(flags | 0x0002u) : (uint16_t)(flags & ~0x0002u);
    if (nflags != flags) {
        exbk_wr16(vbr + 106, nflags);
        if (pwrite(v->fd, vbr, 512, (off_t)v->part_off) != 512) return -2;
    }
    v->vbr_flags_dirty = (uint8_t)(dirty ? 1 : 0);
    return 0;
}

/* Allocate `need` clusters. Returns 0 on success, sets *out_first and *out_nfc (1 if contiguous). */
static int exbk_alloc_clusters(struct exbk_vol *v, uint32_t need, uint32_t *out_first, int *out_nfc) {
    if (!need) { *out_first = 0; *out_nfc = 1; return 0; }
    if (need > v->clu_count) return -1;

    /* 1. Fast path: try finding a contiguous run starting at bm_hint (then wrapping from 0) */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t start_idx = (pass == 0) ? v->bm_hint : 0u;
        uint32_t end_idx   = (pass == 0) ? v->clu_count : ((v->bm_hint + need < v->clu_count) ? v->bm_hint + need : v->clu_count);
        uint32_t run = 0, run_start = 0;
        for (uint32_t i = start_idx; i < end_idx; i++) {
            uint32_t c = i + 2u;
            if (!exbk_bm_get(v, c)) {
                if (run == 0) run_start = c;
                run++;
                if (run == need) {
                    for (uint32_t k = 0; k < need; k++) exbk_bm_set(v, run_start + k, 1);
                    v->bm_hint = (run_start - 2u + need) % v->clu_count;
                    *out_first = run_start;
                    *out_nfc = 1;
                    return 0;
                }
            } else {
                run = 0;
            }
        }
    }

    /* 2. Fallback: allocate non-contiguous FAT chain */
    uint32_t *chain = (uint32_t *)malloc((size_t)need * sizeof(uint32_t));
    if (!chain) return -2;
    uint32_t got = 0;
    for (uint32_t i = 0; i < v->clu_count && got < need; i++) {
        uint32_t c = i + 2u;
        if (!exbk_bm_get(v, c)) chain[got++] = c;
    }
    if (got < need) { free(chain); return -3; }
    for (uint32_t k = 0; k < need; k++) {
        exbk_bm_set(v, chain[k], 1);
        uint32_t next = (k + 1u < need) ? chain[k + 1u] : 0xffffffffu;
        if (exbk_fat_set(v, chain[k], next) != 0) { free(chain); return -4; }
    }
    *out_first = chain[0];
    *out_nfc = 0;
    free(chain);
    return 0;
}

static void exbk_free_chain(struct exbk_vol *v, uint32_t first_clu, uint32_t count, int nfc) {
    uint32_t cur = first_clu;
    for (uint32_t k = 0; k < count && cur >= 2u && cur < v->clu_count + 2u; k++) {
        uint32_t next = nfc ? (cur + 1u) : exbk_fat_get(v, cur);
        exbk_bm_set(v, cur, 0);
        if (!nfc) (void)exbk_fat_set(v, cur, 0u);
        cur = next;
    }
}

/* Iterate directory entries; callback returns non-zero to stop early. */
typedef int (*exbk_iter_cb)(const struct exbk_dirent *de, void *ctx);

static int exbk_dir_iter(struct exbk_vol *v, uint32_t dir_clu, int dir_nfc, exbk_iter_cb cb, void *ctx) {
    uint8_t *cbuf = (uint8_t *)malloc(v->clu_bytes);
    if (!cbuf) return -1;
    uint32_t cur = dir_clu;
    int hops = 0, st = 0;
    uint8_t sec_left = 0, name_got = 0;
    struct exbk_dirent de;
    memset(&de, 0, sizeof(de));

    while (cur >= 2u && cur < v->clu_count + 2u && hops < 512) {
        if (pread(v->fd, cbuf, v->clu_bytes, (off_t)exbk_clu_off(v, cur)) != (ssize_t)v->clu_bytes) {
            free(cbuf); return -2;
        }
        for (uint32_t o = 0; o < v->clu_bytes; o += 32u) {
            const uint8_t *e = cbuf + o;
            uint8_t et = e[0];
            if (et == 0x00u) { free(cbuf); return 0; }
            if (et == 0x85u) {
                sec_left = e[1];
                memset(&de, 0, sizeof(de));
                de.is_dir = (exbk_rd16(e + 4) & 0x10u) ? 1 : 0;
                de.set_clu = cur;
                de.set_off = o;
                st = (sec_left >= 2u) ? 1 : 0;
                name_got = 0;
            } else if (st == 1 && et == 0xC0u) {
                de.no_fat_chain = (e[1] & 2u) ? 1 : 0;
                de.name_len = e[3];
                de.first_clu = exbk_rd32(e + 20);
                de.data_len = exbk_rd64(e + 24);
                st = 2;
            } else if (st == 2 && et == 0xC1u) {
                for (uint32_t k = 0; k < 15u && name_got < de.name_len && name_got < 255u; k++) {
                    uint16_t ch = exbk_rd16(e + 2u + k * 2u);
                    de.name_utf16[name_got] = ch;
                    de.name_ascii[name_got] = (ch < 128u) ? (char)ch : '?';
                    name_got++;
                }
                if (name_got >= de.name_len) {
                    de.name_ascii[name_got] = '\0';
                    int stop = cb(&de, ctx);
                    st = 0;
                    if (stop) { free(cbuf); return stop; }
                }
            } else {
                st = 0;
            }
        }
        cur = exbk_next_clu(v, cur, dir_nfc);
        hops++;
    }
    free(cbuf);
    return 0;
}

struct exbk_find_ctx { const char *name; struct exbk_dirent *out; int found; };
static int exbk_find_cb(const struct exbk_dirent *de, void *ctx) {
    struct exbk_find_ctx *f = (struct exbk_find_ctx *)ctx;
    if (exbk_ascii_eq_ci(de->name_ascii, f->name)) {
        *f->out = *de;
        f->found = 1;
        return 1;
    }
    return 0;
}
static int exbk_find(struct exbk_vol *v, uint32_t dir_clu, int dir_nfc, const char *name, struct exbk_dirent *out) {
    struct exbk_find_ctx ctx = { name, out, 0 };
    (void)exbk_dir_iter(v, dir_clu, dir_nfc, exbk_find_cb, &ctx);
    return ctx.found ? 0 : -1;
}

/* Append an entry set (n_entries * 32B) into directory dir_clu (extending dir by 1 cluster if full). */
static int exbk_dir_append_set(struct exbk_vol *v, uint32_t dir_clu, int dir_nfc,
                               const uint8_t *set, uint32_t n_entries) {
    uint32_t slots_per_clu = v->clu_bytes / 32u;
    uint32_t cur = dir_clu, prev = 0;
    int hops = 0;
    while (cur >= 2u && cur < v->clu_count + 2u && hops < 512) {
        if (pread(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, cur)) != (ssize_t)v->clu_bytes) return -1;
        uint32_t run = 0, run_start = 0;
        for (uint32_t s = 0; s < slots_per_clu; s++) {
            uint8_t t = v->dir_buf[s * 32u];
            if (t == 0x00u || (t & 0x80u) == 0u) {
                if (run == 0) run_start = s;
                run++;
                if (run == n_entries) {
                    memcpy(v->dir_buf + run_start * 32u, set, n_entries * 32u);
                    if (pwrite(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, cur)) != (ssize_t)v->clu_bytes) return -2;
                    return 0;
                }
            } else {
                run = 0;
            }
        }
        /* 0x00 means end of directory: mark the unused tail before going to the next cluster */
        int tail = 0;
        for (uint32_t s = 0; s < slots_per_clu; s++) if (v->dir_buf[s * 32u] == 0x00u) { v->dir_buf[s * 32u] = 0x05u; tail = 1; }
        if (tail && pwrite(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, cur)) != (ssize_t)v->clu_bytes) return -2;
        prev = cur;
        cur = exbk_next_clu(v, cur, dir_nfc);
        hops++;
    }

    /* Only the root may grow: other directories carry a DataLength in their parent and are created with room to spare */
    if (!prev || dir_clu != v->root_clu) return -3;
    uint32_t new_clu = 0; int new_nfc = 1;
    if (exbk_alloc_clusters(v, 1u, &new_clu, &new_nfc) != 0) return -4;
    memset(v->dir_buf, 0, v->clu_bytes);
    memcpy(v->dir_buf, set, n_entries * 32u);
    if (pwrite(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, new_clu)) != (ssize_t)v->clu_bytes) return -5;
    if (exbk_fat_set(v, prev, new_clu) != 0) return -6;
    if (exbk_fat_set(v, new_clu, 0xffffffffu) != 0) return -7;
    if (exbk_fat_flush(v) != 0 || exbk_bm_flush(v) != 0) return -8;
    return 0;
}

static uint32_t exbk_build_entry_set(const struct exbk_vol *v, const char *name_ascii,
                                     int is_dir, uint32_t first_clu, uint64_t data_len, int nfc,
                                     uint8_t *out /* max 19*32 bytes */) {
    uint16_t utf16[256];
    uint32_t nlen = (uint32_t)strlen(name_ascii);
    if (nlen > 255u) nlen = 255u;
    for (uint32_t i = 0; i < nlen; i++) utf16[i] = (uint8_t)name_ascii[i];

    uint32_t name_entries = (nlen + 14u) / 15u;
    uint32_t n_entries = 2u + name_entries;
    memset(out, 0, n_entries * 32u);

    /* 0x85 File Directory Entry */
    out[0] = 0x85u;
    out[1] = (uint8_t)(n_entries - 1u); /* SecondaryCount */
    exbk_wr16(out + 4, is_dir ? 0x0010u : 0x0020u);
    /* Fixed valid DOS timestamp (2026-12-26 12:00:00) */
    uint32_t ts = ((2026u - 1980u) << 25) | (12u << 21) | (26u << 16) | (12u << 11);
    exbk_wr32(out + 8,  ts); /* CreateTimestamp */
    exbk_wr32(out + 12, ts); /* LastModifiedTimestamp */
    exbk_wr32(out + 16, ts); /* LastAccessedTimestamp */

    /* 0xC0 Stream Extension */
    uint8_t *st = out + 32u;
    st[0] = 0xC0u;
    st[1] = (uint8_t)(0x01u | (nfc ? 0x02u : 0x00u)); /* AllocationPossible | NoFatChain */
    st[3] = (uint8_t)nlen;
    exbk_wr16(st + 4, exbk_name_hash_utf16(utf16, nlen, v->upcase, v->upcase_cnt));
    exbk_wr64(st + 8, data_len);   /* ValidDataLength */
    exbk_wr32(st + 20, first_clu); /* FirstCluster */
    exbk_wr64(st + 24, data_len);  /* DataLength */

    /* 0xC1 File Name Entries */
    for (uint32_t k = 0; k < name_entries; k++) {
        uint8_t *fn = out + (2u + k) * 32u;
        fn[0] = 0xC1u;
        fn[1] = 0x00u;
        for (uint32_t j = 0; j < 15u; j++) {
            uint32_t idx = k * 15u + j;
            if (idx < nlen) exbk_wr16(fn + 2u + j * 2u, utf16[idx]);
        }
    }

    uint16_t csum = exbk_entry_set_checksum(out, n_entries);
    exbk_wr16(out + 2, csum);
    return n_entries;
}

static int exbk_ensure_dir(struct exbk_vol *v, uint32_t parent_clu, int parent_nfc,
                           const char *name, uint32_t *out_clu, int *out_nfc) {
    struct exbk_dirent de;
    if (exbk_find(v, parent_clu, parent_nfc, name, &de) == 0) {
        if (!de.is_dir) return -1;
        *out_clu = de.first_clu;
        *out_nfc = de.no_fat_chain;
        return 0;
    }
    uint32_t new_clu = 0; int new_nfc = 1;
    /* 1 MiB of entries (about 10,900 files), always as a FAT chain */
    uint32_t nclu = (v->clu_bytes >= EXBK_DIR_BYTES) ? 1u : (EXBK_DIR_BYTES / v->clu_bytes);
    if (exbk_alloc_clusters(v, nclu, &new_clu, &new_nfc) != 0) return -2;
    memset(v->dir_buf, 0, v->clu_bytes);
    for (uint32_t k = 0, c = new_clu; k < nclu; k++) {
        uint32_t next = new_nfc ? c + 1u : exbk_fat_get(v, c);
        if (pwrite(v->fd, v->dir_buf, v->clu_bytes, (off_t)exbk_clu_off(v, c)) != (ssize_t)v->clu_bytes) return -3;
        if (new_nfc && exbk_fat_set(v, c, (k + 1u < nclu) ? next : 0xffffffffu) != 0) return -4;
        c = next;
    }
    if (exbk_fat_flush(v) != 0 || exbk_bm_flush(v) != 0) return -5;

    uint8_t set[19 * 32];
    uint32_t ne = exbk_build_entry_set(v, name, 1, new_clu, (uint64_t)nclu * v->clu_bytes, 0, set);
    if (exbk_dir_append_set(v, parent_clu, parent_nfc, set, ne) != 0) return -6;
    *out_clu = new_clu;
    *out_nfc = 0;
    return 0;
}

struct exbk_stats {
    uint32_t files_total;
    uint32_t files_done;
    uint32_t files_skipped;
    uint32_t files_failed;
    uint64_t bytes_total;
    uint64_t bytes_done;
    int      aborted;
    char     cur_name[64];
};

typedef void (*exbk_progress_fn)(const struct exbk_stats *st, void *ctx);
typedef int  (*exbk_cancel_fn)(void *ctx);

/* Le ou grava n bytes seguindo a cadeia, juntando clusters vizinhos num pedido so.
 * Dados vao por O_DIRECT quando tudo esta alinhado a 4 KB (o cache da camera derrubava a copia para ~10 MB/s);
 * a sobra do ultimo bloco cabe sempre no cluster. Sem alinhamento, ou se o O_DIRECT falhar, usa o caminho comum. */
static int exbk_xfer(struct exbk_vol *v, int wr, uint32_t *clu, int nfc, uint64_t *off, uint64_t *left,
                     uint8_t *buf, uint32_t n) {
    while (n > 0) {
        if (*left == 0) {
            uint32_t c = *clu, nx;
            if (c < 2u || c >= v->clu_count + 2u) return -1;
            *off = exbk_clu_off(v, c);
            do {
                *left += v->clu_bytes;
                nx = exbk_next_clu(v, c, nfc);
            } while (nx == c + 1u && (c = nx, *left < n));
            *clu = nx;
        }
        uint32_t k = (*left < n) ? (uint32_t)*left : n;
        uint32_t ka = (k + 4095u) & ~4095u;
        if (wr) memset(buf + k, 0, (k == n) ? ka - k : 0u);
        ssize_t r = -1;
        if (v->fd_direct >= 0 && ((*off | (uintptr_t)buf) & 4095u) == 0)
            r = wr ? pwrite(v->fd_direct, buf, ka, (off_t)*off) : pread(v->fd_direct, buf, ka, (off_t)*off);
        if (r != (ssize_t)ka) {
            r = wr ? pwrite(v->fd, buf, k, (off_t)*off) : pread(v->fd, buf, k, (off_t)*off);
            if (r != (ssize_t)k) return -2;
        }
        buf += k;
        n -= k;
        *off += k;
        *left -= k;
    }
    return 0;
}

/* Copy one file from src volume (RO) to dst directory (RW). Returns: 1=copied, 0=skipped, <0=error. */
static int exbk_copy_file(struct exbk_vol *src, const struct exbk_dirent *sde,
                          struct exbk_vol *dst, uint32_t dst_dir_clu, int dst_dir_nfc,
                          uint8_t *io_buf, uint32_t io_cap,
                          struct exbk_stats *st, exbk_progress_fn prog, exbk_cancel_fn cancel, void *ctx) {
    /* Incremental skip: identical name & byte length already on SSD */
    struct exbk_dirent exist;
    if (exbk_find(dst, dst_dir_clu, dst_dir_nfc, sde->name_ascii, &exist) == 0) {
        if (!exist.is_dir && exist.data_len == sde->data_len) {
            st->files_skipped++;
            st->files_done++;
            st->bytes_done += sde->data_len;
            if (prog) prog(st, ctx);
            return 0;
        }
        /* Same name with different size: avoid overwriting user file silently */
        return -10; /* counted once, by exbk_sync_cb */
    }

    uint64_t len = sde->data_len;
    uint32_t need_clus = (len == 0) ? 0u : (uint32_t)((len + dst->clu_bytes - 1u) / dst->clu_bytes);
    if ((uint64_t)need_clus * (uint64_t)dst->clu_bytes > exbk_free_bytes(dst)) return -11; /* no space */

    uint32_t dst_first = 0;
    int dst_nfc = 1;
    if (need_clus > 0 && exbk_alloc_clusters(dst, need_clus, &dst_first, &dst_nfc) != 0) return -12;

    uint32_t src_clu = sde->first_clu, dst_clu = dst_first;
    uint64_t rem = len, s_off = 0, s_left = 0, d_off = 0, d_left = 0;
    int err = 0;

    while (rem > 0 && !err) {
        if (cancel && cancel(ctx)) { st->aborted = 1; err = -20; break; }
        uint32_t n = (rem < io_cap) ? (uint32_t)rem : io_cap;
        if (exbk_xfer(src, 0, &src_clu, sde->no_fat_chain, &s_off, &s_left, io_buf, n) != 0) err = -14;
        else if (exbk_xfer(dst, 1, &dst_clu, dst_nfc, &d_off, &d_left, io_buf, n) != 0) err = -15;
        else {
            rem -= n;
            st->bytes_done += n;
            if (prog) prog(st, ctx);
        }
    }
    if (err) {
        exbk_free_chain(dst, dst_first, need_clus, dst_nfc);
        return err;
    }

    /* Power-loss-safe commit order: flush data -> flush FAT & bitmap -> write directory entry */
    if (fsync(dst->fd) != 0) {
        if (need_clus > 0) exbk_free_chain(dst, dst_first, need_clus, dst_nfc);
        return -18;
    }
    if (exbk_fat_flush(dst) != 0 || exbk_bm_flush(dst) != 0) return -16;

    uint8_t set[19 * 32];
    uint32_t ne = exbk_build_entry_set(dst, sde->name_ascii, 0, dst_first, len, dst_nfc, set);
    if (exbk_dir_append_set(dst, dst_dir_clu, dst_dir_nfc, set, ne) != 0) return -17;
    if (fsync(dst->fd) != 0) return -19;
    st->files_done++;
    return 1;
}

struct exbk_count_ctx { struct exbk_stats *st; };
static int exbk_count_cb(const struct exbk_dirent *de, void *ctx) {
    struct exbk_count_ctx *c = (struct exbk_count_ctx *)ctx;
    if (!de->is_dir && de->name_ascii[0] != '.') {
        c->st->files_total++;
        c->st->bytes_total += de->data_len;
    }
    return 0;
}

struct exbk_sync_ctx {
    struct exbk_vol *src, *dst;
    uint32_t dst_dir_clu;
    int dst_dir_nfc;
    uint8_t *io_buf;
    uint32_t io_cap;
    struct exbk_stats *st;
    exbk_progress_fn prog;
    exbk_cancel_fn cancel;
    void *user_ctx;
    int err;
};
static int exbk_sync_cb(const struct exbk_dirent *de, void *ctx) {
    struct exbk_sync_ctx *c = (struct exbk_sync_ctx *)ctx;
    if (de->is_dir || de->name_ascii[0] == '.') return 0;
    snprintf(c->st->cur_name, sizeof(c->st->cur_name), "%s", de->name_ascii);
    if (c->prog) c->prog(c->st, c->user_ctx);
    int rc = exbk_copy_file(c->src, de, c->dst, c->dst_dir_clu, c->dst_dir_nfc,
                            c->io_buf, c->io_cap, c->st, c->prog, c->cancel, c->user_ctx);
    if (rc == -20) return 1; /* canceled */
    if (rc < 0) { c->st->files_failed++; c->err = rc; }
    return 0;
}

/* Locate path parts (e.g. {"PRIVATE","M4ROOT","CLIP"}) on src; return 0 on success. */
static int exbk_resolve_dir(struct exbk_vol *v, const char *const *parts, int nparts,
                            uint32_t *out_clu, int *out_nfc) {
    uint32_t clu = v->root_clu; int nfc = 0;
    for (int i = 0; i < nparts; i++) {
        struct exbk_dirent de;
        if (exbk_find(v, clu, nfc, parts[i], &de) != 0 || !de.is_dir) return -1;
        clu = de.first_clu;
        nfc = de.no_fat_chain;
    }
    *out_clu = clu;
    *out_nfc = nfc;
    return 0;
}

/* Ensure nested path on dst; return 0 on success. */
static int exbk_ensure_path(struct exbk_vol *v, const char *const *parts, int nparts,
                            uint32_t *out_clu, int *out_nfc) {
    uint32_t clu = v->root_clu; int nfc = 0;
    for (int i = 0; i < nparts; i++) {
        uint32_t nc = 0; int nn = 0;
        if (exbk_ensure_dir(v, clu, nfc, parts[i], &nc, &nn) != 0) return -1;
        clu = nc; nfc = nn;
    }
    *out_clu = clu;
    *out_nfc = nfc;
    return 0;
}

/* Main entry: backup PRIVATE/M4ROOT/CLIP, SUB, THMBNL and DCIM subdirs from src_dev (RO) -> dst_dev:/FX30_BACKUP/... (RW). */
static int exbk_dcim_sub_count_cb(const struct exbk_dirent *de, void *ctx) {
    if (!de->is_dir || de->name_ascii[0] == '.') return 0;
    struct exbk_vol *src = (struct exbk_vol *)((void **)ctx)[0];
    struct exbk_stats *st = (struct exbk_stats *)((void **)ctx)[1];
    struct exbk_count_ctx cc = { st };
    (void)exbk_dir_iter(src, de->first_clu, de->no_fat_chain, exbk_count_cb, &cc);
    return 0;
}

struct exbk_dcim_sync_ctx {
    struct exbk_vol *src, *dst;
    uint32_t dst_dcim_clu;
    int dst_dcim_nfc;
    uint8_t *io_buf;
    uint32_t io_cap;
    struct exbk_stats *st;
    exbk_progress_fn prog;
    exbk_cancel_fn cancel;
    void *user_ctx;
    int err;
};
static int exbk_dcim_sub_sync_cb(const struct exbk_dirent *de, void *ctx) {
    struct exbk_dcim_sync_ctx *dc = (struct exbk_dcim_sync_ctx *)ctx;
    if (!de->is_dir || de->name_ascii[0] == '.' || dc->st->aborted) return 0;
    uint32_t dsub = 0; int dnfc = 0;
    if (exbk_ensure_dir(dc->dst, dc->dst_dcim_clu, dc->dst_dcim_nfc, de->name_ascii, &dsub, &dnfc) != 0) {
        dc->err = -61;
        return 1;
    }
    struct exbk_sync_ctx sc = { dc->src, dc->dst, dsub, dnfc, dc->io_buf, dc->io_cap, dc->st, dc->prog, dc->cancel, dc->user_ctx, 0 };
    (void)exbk_dir_iter(dc->src, de->first_clu, de->no_fat_chain, exbk_sync_cb, &sc);
    if (sc.err != 0) dc->err = sc.err;
    return dc->st->aborted ? 1 : 0;
}

static int exbk_run_backup(const char *src_dev, const char *dst_dev,
                           struct exbk_stats *st,
                           exbk_progress_fn prog, exbk_cancel_fn cancel, void *user_ctx,
                           char *err_msg, size_t err_cap) {
    memset(st, 0, sizeof(*st));
    struct exbk_vol src, dst;
    int r = exbk_vol_open(src_dev, 0, &src);
    if (r != 0) { snprintf(err_msg, err_cap, "SRC EXFAT ERR %d", r); return r; }
    r = exbk_vol_open(dst_dev, 1, &dst);
    if (r != 0) {
        exbk_vol_close(&src);
        snprintf(err_msg, err_cap, "SSD EXFAT ERR %d", r);
        return r;
    }

    static const char *const clip_p[] = { "PRIVATE", "M4ROOT", "CLIP" };
    static const char *const sub_p[]  = { "PRIVATE", "M4ROOT", "SUB" };
    static const char *const thm_p[]  = { "PRIVATE", "M4ROOT", "THMBNL" };
    static const char *const dcim_p[] = { "DCIM" };
    /* SD: /PRIVATE/M4ROOT/...   CFexpress Type A: /M4ROOT/... (p + 1) */
    struct { const char *const *p; int n; uint32_t clu; int nfc; int ok; } dirs[6] = {
        { clip_p, 3, 0, 0, 0 }, { sub_p, 3, 0, 0, 0 }, { thm_p, 3, 0, 0, 0 },
        { clip_p + 1, 2, 0, 0, 0 }, { sub_p + 1, 2, 0, 0, 0 }, { thm_p + 1, 2, 0, 0, 0 },
    };
    uint32_t n_video = 0;
    uint32_t s_dcim_clu = 0; int s_dcim_nfc = 0;
    int has_dcim = (exbk_resolve_dir(&src, dcim_p, 1, &s_dcim_clu, &s_dcim_nfc) == 0);

    /* Pass 1: count files & total bytes */
    struct exbk_count_ctx cc = { st };
    for (int i = 0; i < 6; i++) {
        uint32_t before = st->files_total;
        if (exbk_resolve_dir(&src, dirs[i].p, dirs[i].n, &dirs[i].clu, &dirs[i].nfc) == 0) {
            dirs[i].ok = 1;
            (void)exbk_dir_iter(&src, dirs[i].clu, dirs[i].nfc, exbk_count_cb, &cc);
        }
        if (i % 3 == 0) n_video += st->files_total - before;
    }
    if (has_dcim) {
        void *dc_args[2] = { &src, st };
        (void)exbk_dir_iter(&src, s_dcim_clu, s_dcim_nfc, exbk_dcim_sub_count_cb, dc_args);
    }
    if (st->files_total == 0) {
        exbk_vol_close(&dst);
        exbk_vol_close(&src);
        snprintf(err_msg, err_cap, "NO CLIPS ON SLOT 1");
        return 0;
    }

    uint32_t io_cap = 4096u * 1024u;
    uint8_t *io_buf = NULL;
    if (posix_memalign((void **)&io_buf, 4096u, io_cap) != 0) {
        exbk_vol_close(&dst);
        exbk_vol_close(&src);
        snprintf(err_msg, err_cap, "OOM");
        return -50;
    }

    (void)exbk_set_dirty(&dst, 1);

    /* Pass 2: create /FX30_BACKUP/... and copy incrementally */
    static const char *const d_clip_p[] = { "FX30_BACKUP", "M4ROOT", "CLIP" };
    static const char *const d_sub_p[]  = { "FX30_BACKUP", "M4ROOT", "SUB" };
    static const char *const d_thm_p[]  = { "FX30_BACKUP", "M4ROOT", "THMBNL" };
    static const char *const d_dcim_p[] = { "FX30_BACKUP", "DCIM" };
    const char *const *dpaths[3] = { d_clip_p, d_sub_p, d_thm_p };

    int final_err = 0;
    for (int i = 0; i < 6 && !st->aborted; i++) {
        if (!dirs[i].ok) continue;
        uint32_t dclu = 0; int dnfc = 0;
        if (exbk_ensure_path(&dst, dpaths[i % 3], 3, &dclu, &dnfc) != 0) {
            final_err = -60;
            snprintf(err_msg, err_cap, "SSD MKDIR ERR");
            break;
        }
        struct exbk_sync_ctx sc = { &src, &dst, dclu, dnfc, io_buf, io_cap, st, prog, cancel, user_ctx, 0 };
        (void)exbk_dir_iter(&src, dirs[i].clu, dirs[i].nfc, exbk_sync_cb, &sc);
        if (sc.err != 0) final_err = sc.err;
    }
    if (has_dcim && !st->aborted) {
        uint32_t d_dcim_clu = 0; int d_dcim_nfc = 0;
        if (exbk_ensure_path(&dst, d_dcim_p, 2, &d_dcim_clu, &d_dcim_nfc) != 0) final_err = -62;
        else {
            struct exbk_dcim_sync_ctx dc = { &src, &dst, d_dcim_clu, d_dcim_nfc, io_buf, io_cap, st, prog, cancel, user_ctx, 0 };
            (void)exbk_dir_iter(&src, s_dcim_clu, s_dcim_nfc, exbk_dcim_sub_sync_cb, &dc);
            if (dc.err != 0) final_err = dc.err;
        }
    }

    if (exbk_fat_flush(&dst) != 0 || exbk_bm_flush(&dst) != 0 || fsync(dst.fd) != 0) final_err = -63;
    else (void)exbk_set_dirty(&dst, 0);
    if (fsync(dst.fd) != 0) final_err = -63;

    free(io_buf);
    exbk_vol_close(&dst);
    exbk_vol_close(&src);

    if (st->aborted) snprintf(err_msg, err_cap, "BACKUP CANCELED");
    else if (st->files_failed > 0 || final_err != 0) snprintf(err_msg, err_cap, "DONE %u/%u ERR=%u", st->files_done, st->files_total, st->files_total - st->files_done);
    else if (n_video == 0) snprintf(err_msg, err_cap, "NO VIDEO ON CARD! %u FILES (%u SKIP)", st->files_done, st->files_skipped);
    else snprintf(err_msg, err_cap, "OK %u FILES (%u SKIP)", st->files_done, st->files_skipped);
    return (st->aborted || final_err != 0 || st->files_failed > 0) ? -1 : 0;
}
