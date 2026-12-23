#pragma once
#include <signal.h>
#include <stddef.h>
#include <stdint.h>

struct fx30_raw_ops {
    void *ctx;
    int (*cp_read)(void *ctx, int fd_dma, uint64_t dp, uint8_t *dva, uint32_t addr, void *out, uint32_t len);
    int (*cp_write)(void *ctx, int fd_dma, uint64_t dp, uint8_t *dva, uint32_t addr, const void *in, uint32_t len);
    uint64_t (*dmm_alloc)(void *ctx, uint32_t size, uint32_t *out_id);
    void (*dmm_free)(void *ctx, uint32_t id);
    int (*del_pressed)(void *ctx);
    void (*osd_bar)(void *ctx, uint16_t rgba4444);
};

/* Arm or disarm headless 4.7K HDMI RAW (CP_HDMI_DBG_BASE = 0x01616963, 100% RAM-only). */
int fx30_raw_set_armed(const struct fx30_raw_ops *ops, int fd_dmm, int enable, char *diag, size_t dcap);

/* Record one 4.7K (4672x2628) 16-bit Linear CinemaDNG clip into /FX3_RAW/RAW_POOL.FX3
 * on USB-C SSD 10G (/dev/sda1 or /dev/sda GPT/MBR) or CFexpress Type A (/dev/nvme0n1).
 * Stops on short Trash tap, quit_flag, or pool full. Returns frames written (>=0) or <0 on error. */
int fx30_raw_record_clip(const struct fx30_raw_ops *ops, int fd_dmm,
                         volatile sig_atomic_t *quit_flag, char *summary, size_t scap);
