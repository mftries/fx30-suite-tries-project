/* Sony ILME-FX30 (Ver. 6.01) — 100% RAM-Only In-Camera 3:2 Playback (P29 / avdec8k_fx30_v1)
 * Zero writes to /usr, /setting, or NVRAM. Cold boot restores 100% factory stock.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>

#include "fx30_pb32_p29.h"

#define RESULT_PATH     "/tmp_wbshd/readcheck_result.txt"
#define FX30_AVCAM_PHYS 0x401000000ULL

static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int apply_pb32_p29(char *diag, size_t dcap) {
    int mfd = open("/dev/mem", O_RDWR);
    if (mfd < 0) { snprintf(diag, dcap, "P29:devmem_err"); return -1; }

    void *res = mmap(NULL, AD_ALIGN + 0x1000UL, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (res == MAP_FAILED) { close(mfd); snprintf(diag, dcap, "P29:res_err"); return -2; }
    uintptr_t base = ((uintptr_t)res + AD_ALIGN - 1UL) & ~(uintptr_t)(AD_ALIGN - 1UL);
    uintptr_t cva  = base + (uintptr_t)(AD_CODE_PAGE & (AD_ALIGN - 1UL));
    void *cm = mmap((void *)cva, 0x1000UL, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
                    mfd, (off_t)(FX30_AVCAM_PHYS + AD_CODE_PAGE));
    if (cm == MAP_FAILED) { munmap(res, AD_ALIGN + 0x1000UL); close(mfd); snprintf(diag, dcap, "P29:code_mmap_err"); return -3; }
    void *dm = mmap(NULL, 0x1000UL, PROT_READ | PROT_WRITE, MAP_SHARED,
                    mfd, (off_t)(FX30_AVCAM_PHYS + AD_DATA_PAGE));
    if (dm == MAP_FAILED) { munmap(res, AD_ALIGN + 0x1000UL); close(mfd); snprintf(diag, dcap, "P29:data_mmap_err"); return -4; }

    uint8_t *code = (uint8_t *)cm, *data = (uint8_t *)dm;
    size_t nc = sizeof(ad_code) / sizeof(ad_code[0]);
    size_t nd = sizeof(ad_data) / sizeof(ad_data[0]);

    for (size_t k = 0; k < 0x1000UL; k++) {
        int in_site = 0;
        for (size_t i = 0; i < nc; i++) {
            size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
            if (k >= so && k < so + ad_code[i].len) { in_site = 1; break; }
        }
        if (!in_site && code[k] != ad_code_file[k]) {
            munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
            snprintf(diag, dcap, "P29:code_guard@0x%zx", k); return -5;
        }
    }
    for (size_t i = 0; i < nc; i++) {
        size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
        if (memcmp(code + so, ad_code[i].stock, 4u) != 0 && memcmp(code + so, ad_code[i].changed, 4u) != 0) {
            munmap(dm, 0x1000UL); munmap(res, AD_ALIGN + 0x1000UL); close(mfd);
            snprintf(diag, dcap, "P29:code_site%zu", i); return -6;
        }
    }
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

    for (size_t i = 0; i < nc; i++) {
        size_t so = ad_code[i].off - (size_t)AD_CODE_PAGE;
        *(volatile uint32_t *)(code + so) = rd32(ad_code[i].changed);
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

    for (size_t i = 0; i < nd; i++) {
        if (ad_data[i].kind != 1) continue;
        size_t so = ad_data[i].off - (size_t)AD_DATA_PAGE;
        *(volatile uint32_t *)(data + so) = rd32(ad_data[i].changed);
        uintptr_t p = (uintptr_t)(data + so);
        __asm__ volatile("dc cvau, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");

    munmap(dm, 0x1000UL);
    munmap(res, AD_ALIGN + 0x1000UL);
    close(mfd);
    snprintf(diag, dcap, "P29_OK(code=%zu,data=%zu)", nc, nd);
    return 0;
}

__attribute__((constructor))
static void ram_pb32_init(void) {
    int fd = open(RESULT_PATH, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return;
    char diag[128] = "init";
    int rc = apply_pb32_p29(diag, sizeof(diag));
    char out[512];
    int n = snprintf(
        out, sizeof(out),
        "readcheck 1 level 1931\neuid %d\n"
        "== FX30 6.01 RAM-Only 3:2 Playback (P29 / avdec8k_fx30_v1) ==\n"
        "P29_APPLY: rc=%d (%s)\n"
        "OUTCOME: %s\n"
        "== done, bytes written before this line: 200\n",
        (int)geteuid(), rc, diag, rc == 0 ? "RAM_PB32_OK" : "RAM_PB32_FAIL"
    );
    if (n > 0) (void)write(fd, out, (size_t)n);
    close(fd);
}
