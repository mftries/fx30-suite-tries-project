/* Sony ILME-FX30 (Ver. 6.01) Safe USB-C 3.0/3.2 SSD Slot-2 Engine for /setting/fx30_suited
 *
 * Zero ptrace on im.elf; full Sony BIONZ XR (4.9.337-scel) Type-C bring-up:
 *   1. Beets DRP/Host: transient ioctl(/dev/usb/buspwr, 0xf20d, 2) (never holds FD open!)
 *   2. CC1/CC2 5G/10G polarity:
 *        /proc/udm/usb_beets "3\n" -> kmsg "Connected with CC1/CC2"
 *        CC1 -> /proc/udm/usb_portMonitor "3\n", /proc/udm/fusb orientation=1
 *        CC2 -> /proc/udm/usb_portMonitor "4\n", /proc/udm/fusb orientation=0
 *   3. DWC3 Host activation: power/control="on" + /proc/udm/fusb "drd_flip\n"
 *   4. Online-gated Slot 2 takeover: only patches devinfo[slot2] once /dev/sda is online;
 *      explicitly verifies slot2 != slot1; reads USB link speed from /sys/bus/usb/devices.
 *   5. Clean disarm / SIGTERM: sync(), unpatch Slot 2, drd_flip->0, orientation->0,
 *      BUSPWR_ROLE_SINK=1UL, power/control="auto".
 */
#define _GNU_SOURCE
#include "og_usb_ssd.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define USB_PWR_CTRL_PATH \
    "/sys/devices/platform/soc/f1080000.usbs/f10c0000.usb/power/control"
#define FUSB_PROC_PATH            "/proc/udm/fusb"
#define BEETS_PROC_PATH           "/proc/udm/usb_beets"
#define PORTMON_PROC_PATH         "/proc/udm/usb_portMonitor"

#define SYSLOG_ACTION_READ_ALL    3
#define SYSLOG_ACTION_SIZE_BUFFER 10

#define OTGCORE_IOCTL_STOP        0xe304UL
#define OTGCORE_IOCTL_START_HOST  0xe306UL
#define OTGCORE_IOCTL_SET_SPEED   0x4001e30cUL
#define BUSPWR_IOCTL_SET_ROLE     0xf20dUL
#define BUSPWR_ROLE_SINK          1UL
#define BUSPWR_ROLE_DRP_HOST      2UL

/* Verified FX30 6.01 libInfraMediaConfig.so + libInfraMediaCommon.so offsets */
#define MCFG_SINGLETON_PTR_OFF    0x0001c478ULL
#define MCMN_DEVINFO_PTR_OFF      0x00072520ULL
#define MCMN_DEVINFO_CNT_OFF      0x0007250cULL
#define MCMN_FN_SCSI_OPEN_OFF     0x0003e4f8ULL

/* Byte-verified 5-instruction RAM patch inside mcmn_drv_scsi_open */
#define MCMN_PATCH_ADRP_OFF       0x0003e564ULL
#define MCMN_PATCH_ADRP_ORIG      0xf9403660u
#define MCMN_PATCH_ADRP_NEW       0x90000096u

#define MCMN_PATCH_ADD_OFF        0x0003e570ULL
#define MCMN_PATCH_ADD_ORIG       0xf9400016u
#define MCMN_PATCH_ADD_NEW        0x91025ed6u

#define MCMN_PATCH_XFER_OFF       0x0003e6f8ULL
#define MCMN_PATCH_XFER_ORIG      0xd2a00040u
#define MCMN_PATCH_XFER_NEW       0xd2a00200u

#define MCMN_PATCH_SPD_OFF        0x0003e708ULL
#define MCMN_PATCH_SPD_ORIG       0x52800061u
#define MCMN_PATCH_SPD_NEW        0x52805a01u

#define MCMN_PATCH_TYPE_OFF       0x0003e730ULL
#define MCMN_PATCH_TYPE_ORIG      0x52906000u
#define MCMN_PATCH_TYPE_NEW       0x52904040u

static const struct { uint64_t off; uint32_t orig; uint32_t repl; } g_scsi_patches[5] = {
    { MCMN_PATCH_ADRP_OFF, MCMN_PATCH_ADRP_ORIG, MCMN_PATCH_ADRP_NEW },
    { MCMN_PATCH_ADD_OFF,  MCMN_PATCH_ADD_ORIG,  MCMN_PATCH_ADD_NEW  },
    { MCMN_PATCH_XFER_OFF, MCMN_PATCH_XFER_ORIG, MCMN_PATCH_XFER_NEW },
    { MCMN_PATCH_SPD_OFF,  MCMN_PATCH_SPD_ORIG,  MCMN_PATCH_SPD_NEW  },
    { MCMN_PATCH_TYPE_OFF, MCMN_PATCH_TYPE_ORIG, MCMN_PATCH_TYPE_NEW },
};

static uint64_t g_orig_slot2_fn = 0;
static int      g_slot2_patched = 0;
static int      g_used_fusb     = 0;
static int      g_host_brought  = 0;
static int      g_miss_cnt      = 0;
static int      g_held_otg_fd   = -1;

static int mem_rd(int fd, uint64_t va, void *buf, size_t n) {
    return (fd >= 0 && pread(fd, buf, n, (off_t)va) == (ssize_t)n) ? 0 : -1;
}
static int mem_wr(int fd, uint64_t va, const void *buf, size_t n) {
    return (fd >= 0 && pwrite(fd, buf, n, (off_t)va) == (ssize_t)n) ? 0 : -1;
}
static int mem_rd32(int fd, uint64_t va, uint32_t *v) { return mem_rd(fd, va, v, 4); }
static int mem_rd64(int fd, uint64_t va, uint64_t *v) { return mem_rd(fd, va, v, 8); }
static int mem_wr32(int fd, uint64_t va, uint32_t v)  { return mem_wr(fd, va, &v, 4); }
static int mem_wr64(int fd, uint64_t va, uint64_t v)  { return mem_wr(fd, va, &v, 8); }

static int mem_rd_cstr(int fd, uint64_t va, char *out, size_t cap) {
    if (va < 0x10000ULL || cap < 2) return -1;
    memset(out, 0, cap);
    if (pread(fd, out, cap - 1, (off_t)va) <= 0) return -1;
    out[cap - 1] = '\0';
    return 0;
}

static int find_im_libs(int im_pid, uint64_t *out_mcmn, uint64_t *out_mcfg) {
    *out_mcmn = 0;
    *out_mcfg = 0;
    char mp[64];
    snprintf(mp, sizeof(mp), "/proc/%d/maps", im_pid);
    FILE *f = fopen(mp, "r");
    if (!f) return -1;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        unsigned long long s = 0, e = 0, off = 0;
        char perms[8];
        if (sscanf(line, "%llx-%llx %7s %llx", &s, &e, perms, &off) != 4) continue;
        if (off != 0 || perms[2] != 'x') continue;
        if (!*out_mcmn && strstr(line, "libInfraMediaCommon.so")) *out_mcmn = (uint64_t)s;
        if (!*out_mcfg && strstr(line, "libInfraMediaConfig.so")) *out_mcfg = (uint64_t)s;
    }
    fclose(f);
    return (*out_mcmn != 0) ? 0 : -2;
}

static int kmod_is_loaded(const char *mod_name) {
    FILE *f = fopen("/proc/modules", "r");
    if (!f) return 0;
    char line[256];
    size_t nlen = strlen(mod_name);
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, mod_name, nlen) == 0 && (line[nlen] == ' ' || line[nlen] == '\t')) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static void ensure_usb_scsi_kmods(void) {
    static const struct { const char *file; const char *name; } mods[] = {
        { "xhci-hcd.ko",      "xhci_hcd"      },
        { "xhci-plat-hcd.ko", "xhci_plat_hcd" },
        { "usb_current.ko",   "usb_current"   },
        { "usb_buspwr.ko",    "usb_buspwr"    },
        { "scsi_mod.ko",      "scsi_mod"      },
        { "sd_mod.ko",        "sd_mod"        },
        { "usb-storage.ko",   "usb_storage"   },
    };
    for (size_t i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
        if (kmod_is_loaded(mods[i].name)) continue;
        char path[96];
        snprintf(path, sizeof(path), "/usr/kmod/%s", mods[i].file);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < 4 * 1024 * 1024) {
            void *buf = malloc((size_t)st.st_size);
            if (buf) {
                ssize_t got = read(fd, buf, (size_t)st.st_size);
                if (got == (ssize_t)st.st_size) {
                    (void)syscall(SYS_init_module, buf, (unsigned long)st.st_size, "");
                }
                free(buf);
            }
        }
        close(fd);
    }
}

static int read_text_file(const char *path, char *buf, size_t cap) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -2;
    buf[n] = '\0';
    return (int)n;
}

static int write_text_file(const char *path, const char *val) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, val, strlen(val));
    close(fd);
    return (n > 0) ? 0 : -2;
}

static int buspwr_set_role(unsigned long role) {
    int fd = open("/dev/usb/buspwr", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    int rc = ioctl(fd, BUSPWR_IOCTL_SET_ROLE, role);
    close(fd);
    return (rc == 0) ? 0 : -2;
}

static int fusb_read_state(int *out_drd, int *out_orient) {
    char buf[2048];
    if (read_text_file(FUSB_PROC_PATH, buf, sizeof(buf)) < 0) return -1;
    const char *p = strstr(buf, "extcon drd=");
    if (!p) return -1;
    if (out_drd) *out_drd = atoi(p + 11) ? 1 : 0;
    if (out_orient) {
        const char *o = strstr(buf, "extcon typec orientation=");
        *out_orient = o ? (atoi(o + 25) ? 1 : 0) : 0;
    }
    return 0;
}

static int fusb_set_drd(int want_host) {
    int cur = 0;
    if (fusb_read_state(&cur, NULL) < 0) return -1;
    if (cur == want_host) return 0;
    return write_text_file(FUSB_PROC_PATH, "drd_flip\n");
}

static int fusb_set_orientation(int want_orient) {
    int cur = 0;
    if (fusb_read_state(NULL, &cur) < 0) return -1;
    if (cur == want_orient) return 0;
    int rc = write_text_file(FUSB_PROC_PATH, "typec_flip\n");
    usleep(120000u);
    return rc;
}

/* Query Beets Type-C CC lane: returns 1 (CC1), 2 (CC2), or 0 (none/unavailable). */
static uint8_t beets_query_cc_lane(void) {
    if (write_text_file(BEETS_PROC_PATH, "3\n") < 0) return 0u;
    usleep(160000u);
    long sz = syscall(SYS_syslog, SYSLOG_ACTION_SIZE_BUFFER, NULL, 0);
    if (sz <= 0 || sz > 2 * 1024 * 1024) sz = 256 * 1024;
    char *kbuf = (char *)malloc((size_t)sz + 1);
    if (!kbuf) return 0u;
    long n = syscall(SYS_syslog, SYSLOG_ACTION_READ_ALL, kbuf, (int)sz);
    uint8_t lane = 0u;
    if (n > 0) {
        kbuf[n] = '\0';
        const char *last_conn = NULL, *last_disc = NULL, *p = kbuf;
        while ((p = strstr(p, "USB Beets IF Driver: Connected with CC")) != NULL) {
            last_conn = p;
            p += 38;
        }
        p = kbuf;
        while ((p = strstr(p, "USB Beets IF Driver: Disconnected")) != NULL) {
            last_disc = p;
            p += 33;
        }
        if (last_conn && (!last_disc || last_conn > last_disc)) {
            char ch = last_conn[38];
            if (ch == '1') lane = 1u;
            else if (ch == '2') lane = 2u;
        }
    }
    free(kbuf);
    return lane;
}

static uint32_t probe_usb_speed_mbps(void) {
    DIR *dir = opendir("/sys/bus/usb/devices");
    if (!dir) return 0u;
    uint32_t spd = 0u;
    struct dirent *de;
    char rel[256], buf[64];
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        snprintf(rel, sizeof(rel), "/sys/bus/usb/devices/%s/idVendor", de->d_name);
        if (read_text_file(rel, buf, sizeof(buf)) < 0) continue;
        unsigned long vid = strtoul(buf, NULL, 16);
        if (vid == 0x1d6bUL || vid == 0) continue;
        snprintf(rel, sizeof(rel), "/sys/bus/usb/devices/%s/speed", de->d_name);
        if (read_text_file(rel, buf, sizeof(buf)) >= 0) {
            spd = (uint32_t)strtoul(buf, NULL, 10);
            if (spd > 0) break;
        }
    }
    closedir(dir);
    return spd;
}

static void bringup_host_for_cc(uint8_t cc_lane) {
    if (cc_lane == 1u) {
        (void)write_text_file(PORTMON_PROC_PATH, "3\n");
        usleep(120000u);
        (void)fusb_set_orientation(1);
    } else if (cc_lane == 2u) {
        (void)write_text_file(PORTMON_PROC_PATH, "4\n");
        usleep(120000u);
        (void)fusb_set_orientation(0);
    }
    (void)write_text_file(USB_PWR_CTRL_PATH, "on");
    usleep(120000u);
    if (fusb_set_drd(1) == 0) {
        g_used_fusb = 1;
        g_host_brought = 1;
    }
}

static void discover_slot_paths(int fd_mem, uint64_t mcfg_base,
                                char *slot1_path, size_t cap1,
                                char *slot2_path, size_t cap2) {
    snprintf(slot1_path, cap1, "/nondev/rm3");
    snprintf(slot2_path, cap2, "/nondev/rm2");
    if (!mcfg_base) return;
    uint64_t ins = 0, tbl = 0;
    if (mem_rd64(fd_mem, mcfg_base + MCFG_SINGLETON_PTR_OFF, &ins) != 0 || ins < 0x10000ULL ||
        mem_rd64(fd_mem, ins + 0x18ULL, &tbl) != 0 || tbl < 0x10000ULL) return;
    for (int i = 0; i < 16; i++) {
        uint64_t ent = tbl + (uint64_t)i * 0x110ULL;
        uint32_t mid = 0xffffu;
        char path[24];
        memset(path, 0, sizeof(path));
        if (mem_rd32(fd_mem, ent + 0x00ULL, &mid) != 0) continue;
        if (mem_rd(fd_mem, ent + 0x08ULL, path, 20) != 0 || path[0] != '/') continue;
        path[20] = '\0';
        if (mid == 0x1000u) snprintf(slot1_path, cap1, "%s", path);
        if (mid == 0x1010u) snprintf(slot2_path, cap2, "%s", path);
    }
}

static int patch_slot2_in_ram(int fd_mem, uint64_t mcmn_base, uint64_t mcfg_base) {
    char slot1_path[24], slot2_path[24];
    discover_slot_paths(fd_mem, mcfg_base, slot1_path, sizeof(slot1_path), slot2_path, sizeof(slot2_path));
    if (strcmp(slot1_path, slot2_path) == 0) return -19;

    uint64_t dev_arr = 0;
    uint32_t dev_cnt = 0;
    if (mem_rd64(fd_mem, mcmn_base + MCMN_DEVINFO_PTR_OFF, &dev_arr) != 0 ||
        mem_rd32(fd_mem, mcmn_base + MCMN_DEVINFO_CNT_OFF, &dev_cnt) != 0 ||
        dev_arr < 0x10000ULL || dev_cnt > 128u) {
        return -20;
    }

    uint64_t fn_scsi_open = mcmn_base + MCMN_FN_SCSI_OPEN_OFF;
    int dev_patched = 0;
    for (uint32_t i = 0; i < dev_cnt; i++) {
        uint64_t ent = dev_arr + (uint64_t)i * 0x20ULL;
        uint64_t name_ptr = 0;
        if (mem_rd64(fd_mem, ent, &name_ptr) != 0) continue;
        char name[32];
        if (mem_rd_cstr(fd_mem, name_ptr, name, sizeof(name)) != 0) continue;
        if (strcmp(name, slot2_path) == 0) {
            uint64_t cur_fn = 0;
            if (mem_rd64(fd_mem, ent + 0x18ULL, &cur_fn) == 0 && cur_fn != fn_scsi_open && !g_orig_slot2_fn) {
                g_orig_slot2_fn = cur_fn;
            }
            if (mem_wr64(fd_mem, ent + 0x18ULL, fn_scsi_open) == 0) dev_patched++;
        }
    }
    if (dev_patched < 1) return -21;

    for (int i = 0; i < 5; i++) {
        uint32_t cur = 0;
        if (mem_rd32(fd_mem, mcmn_base + g_scsi_patches[i].off, &cur) != 0) return -22;
        if (cur == g_scsi_patches[i].repl) continue;
        if (cur != g_scsi_patches[i].orig) return -23;
        if (mem_wr32(fd_mem, mcmn_base + g_scsi_patches[i].off, g_scsi_patches[i].repl) != 0) return -24;
    }
    g_slot2_patched = 1;
    return 0;
}

static void unpatch_slot2_in_ram(int im_pid) {
    uint64_t mcmn = 0, mcfg = 0;
    if (find_im_libs(im_pid, &mcmn, &mcfg) != 0) {
        g_slot2_patched = 0;
        return;
    }
    char mp[64];
    snprintf(mp, sizeof(mp), "/proc/%d/mem", im_pid);
    int fd_mem = open(mp, O_RDWR | O_CLOEXEC);
    if (fd_mem < 0) {
        g_slot2_patched = 0;
        return;
    }

    if (g_orig_slot2_fn) {
        char slot1_path[24], slot2_path[24];
        discover_slot_paths(fd_mem, mcfg, slot1_path, sizeof(slot1_path), slot2_path, sizeof(slot2_path));
        uint64_t dev_arr = 0; uint32_t dev_cnt = 0;
        if (mem_rd64(fd_mem, mcmn + MCMN_DEVINFO_PTR_OFF, &dev_arr) == 0 &&
            mem_rd32(fd_mem, mcmn + MCMN_DEVINFO_CNT_OFF, &dev_cnt) == 0 &&
            dev_arr >= 0x10000ULL && dev_cnt <= 128u) {
            for (uint32_t i = 0; i < dev_cnt; i++) {
                uint64_t ent = dev_arr + (uint64_t)i * 0x20ULL;
                uint64_t name_ptr = 0; char name[32];
                if (mem_rd64(fd_mem, ent, &name_ptr) == 0 &&
                    mem_rd_cstr(fd_mem, name_ptr, name, sizeof(name)) == 0 &&
                    strcmp(name, slot2_path) == 0) {
                    (void)mem_wr64(fd_mem, ent + 0x18ULL, g_orig_slot2_fn);
                }
            }
        }
    }
    for (int i = 0; i < 5; i++) {
        uint32_t cur = 0;
        if (mem_rd32(fd_mem, mcmn + g_scsi_patches[i].off, &cur) == 0 &&
            cur == g_scsi_patches[i].repl) {
            (void)mem_wr32(fd_mem, mcmn + g_scsi_patches[i].off, g_scsi_patches[i].orig);
        }
    }
    close(fd_mem);
    g_slot2_patched = 0;
}

/* Read /sys/block/sda/size (pure sysfs — NEVER opens /dev/sda while im.elf is recording!) */
int og_usb_ssd_check_drive(uint32_t *out_gb) {
    if (out_gb) *out_gb = 0;
    char buf[64];
    if (read_text_file("/sys/block/sda/size", buf, sizeof(buf)) < 0) return 0;
    unsigned long long sectors = strtoull(buf, NULL, 10);
    if (sectors == 0ULL) return 0;
    struct stat sb;
    if (stat("/dev/sda", &sb) != 0) return 0;
    if (out_gb) {
        uint64_t bytes = (uint64_t)sectors * 512ULL;
        *out_gb = (uint32_t)((bytes + (1ULL << 29)) >> 30);
    }
    return 1;
}

int og_usb_ssd_selfcheck(int im_pid, char *diag, size_t diag_cap) {
    uint64_t mcmn = 0, mcfg = 0;
    if (find_im_libs(im_pid, &mcmn, &mcfg) != 0) {
        snprintf(diag, diag_cap, "no_mcmn");
        return -1;
    }
    char mp[64];
    snprintf(mp, sizeof(mp), "/proc/%d/mem", im_pid);
    int fd = open(mp, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        snprintf(diag, diag_cap, "no_im_mem");
        return -2;
    }
    int ok5 = 0;
    for (int i = 0; i < 5; i++) {
        uint32_t cur = 0;
        if (mem_rd32(fd, mcmn + g_scsi_patches[i].off, &cur) == 0 &&
            (cur == g_scsi_patches[i].orig || cur == g_scsi_patches[i].repl)) {
            ok5++;
        }
    }
    char slot1[24], slot2[24];
    discover_slot_paths(fd, mcfg, slot1, sizeof(slot1), slot2, sizeof(slot2));
    close(fd);
    int fusb_drd = -1;
    (void)fusb_read_state(&fusb_drd, NULL);
    int has_beets = (access(BEETS_PROC_PATH, W_OK) == 0) ? 1 : 0;
    snprintf(diag, diag_cap, "mcmn=0x%llx s1=%s s2=%s guards=%d/5 fusb=%d beets=%d",
             (unsigned long long)mcmn, slot1, slot2, ok5, fusb_drd, has_beets);
    return (ok5 == 5 && strcmp(slot1, slot2) != 0) ? 0 : -3;
}

static void format_ready_msg(char *out_msg, size_t out_cap, uint32_t gb, uint32_t spd) {
    if (spd >= 10000u) snprintf(out_msg, out_cap, "SSD %uGB 10G - INSIRA SD2", gb);
    else if (spd >= 5000u) snprintf(out_msg, out_cap, "SSD %uGB 5G - INSIRA SD2", gb);
    else if (spd > 0u) snprintf(out_msg, out_cap, "SSD %uGB %uM - INSIRA SD2", gb, spd);
    else snprintf(out_msg, out_cap, "SSD %uGB - INSIRA SD2", gb);
}

int og_usb_ssd_arm(int im_pid, char *out_msg, size_t out_cap) {
    uint64_t mcmn = 0, mcfg = 0;
    if (find_im_libs(im_pid, &mcmn, &mcfg) != 0) {
        snprintf(out_msg, out_cap, "USB SSD ERR: NO LIBS");
        return -1;
    }

    ensure_usb_scsi_kmods();
    g_host_brought = 0;

    /* 1. Enable Beets DRP/Host 5V VBUS (transient FD!) */
    (void)buspwr_set_role(BUSPWR_ROLE_DRP_HOST);
    usleep(250000u);

    /* 2. Check if SSD is already plugged in (CC1/CC2) and bring up SuperSpeed Host */
    int fusb_ok = (fusb_read_state(NULL, NULL) == 0);
    if (fusb_ok) {
        g_used_fusb = 1;
        uint8_t cc = beets_query_cc_lane();
        if (cc != 0u) {
            bringup_host_for_cc(cc);
            /* Wait up to 3.0s for /dev/sda enumeration */
            for (int t = 0; t < 15; t++) {
                uint32_t gb = 0;
                if (og_usb_ssd_check_drive(&gb)) {
                    char mp[64];
                    snprintf(mp, sizeof(mp), "/proc/%d/mem", im_pid);
                    int fd_mem = open(mp, O_RDWR | O_CLOEXEC);
                    if (fd_mem >= 0) {
                        int prc = patch_slot2_in_ram(fd_mem, mcmn, mcfg);
                        close(fd_mem);
                        if (prc == 0) {
                            format_ready_msg(out_msg, out_cap, gb, probe_usb_speed_mbps());
                            return 0;
                        }
                    }
                    break;
                }
                usleep(200000u);
            }
        }
        snprintf(out_msg, out_cap, "USB-C SSD ON - PLUGUE SSD");
        return 0;
    }

    /* Fallback only if /proc/udm/fusb does not exist */
    (void)write_text_file(USB_PWR_CTRL_PATH, "on");
    if (g_held_otg_fd < 0) g_held_otg_fd = open("/dev/usb/otgcore", O_RDWR | O_CLOEXEC);
    if (g_held_otg_fd >= 0) {
        (void)ioctl(g_held_otg_fd, OTGCORE_IOCTL_STOP);
        uint8_t mode = 6u;
        (void)ioctl(g_held_otg_fd, OTGCORE_IOCTL_SET_SPEED, &mode);
        if (ioctl(g_held_otg_fd, OTGCORE_IOCTL_START_HOST) == 0) {
            g_host_brought = 1;
            snprintf(out_msg, out_cap, "USB-C SSD ON - PLUGUE SSD");
            return 0;
        }
        close(g_held_otg_fd);
        g_held_otg_fd = -1;
    }
    (void)buspwr_set_role(BUSPWR_ROLE_SINK);
    (void)write_text_file(USB_PWR_CTRL_PATH, "auto");
    snprintf(out_msg, out_cap, "USB SSD ERR: HOST BUSY");
    return -3;
}

int og_usb_ssd_poll(int im_pid, uint32_t *out_gb, uint32_t *out_speed_mbps) {
    if (out_gb) *out_gb = 0;
    if (out_speed_mbps) *out_speed_mbps = 0;

    /* If host hasn't brought up CC lane yet, check Beets for newly plugged SSD */
    if (g_used_fusb && !g_host_brought) {
        uint8_t cc = beets_query_cc_lane();
        if (cc != 0u) {
            bringup_host_for_cc(cc);
        }
    }

    uint32_t gb = 0;
    int present = og_usb_ssd_check_drive(&gb);
    if (out_gb) *out_gb = gb;

    if (present) {
        g_miss_cnt = 0;
        if (!g_slot2_patched) {
            uint64_t mcmn = 0, mcfg = 0;
            if (find_im_libs(im_pid, &mcmn, &mcfg) == 0) {
                char mp[64];
                snprintf(mp, sizeof(mp), "/proc/%d/mem", im_pid);
                int fd_mem = open(mp, O_RDWR | O_CLOEXEC);
                if (fd_mem >= 0) {
                    int prc = patch_slot2_in_ram(fd_mem, mcmn, mcfg);
                    close(fd_mem);
                    if (prc == 0) {
                        if (out_speed_mbps) *out_speed_mbps = probe_usb_speed_mbps();
                        return 1;
                    }
                }
            }
        }
    } else if (g_slot2_patched) {
        /* Require 3 consecutive misses (3s) before unpatching Slot 2;
         * NEVER tear down DWC3 Host automatically mid-session! */
        g_miss_cnt++;
        if (g_miss_cnt >= 3) {
            g_miss_cnt = 0;
            unpatch_slot2_in_ram(im_pid);
            return -1;
        }
    }
    return 0;
}

int og_usb_ssd_disarm(int im_pid, char *out_msg, size_t out_cap) {
    sync();
    unpatch_slot2_in_ram(im_pid);

    if (g_used_fusb) {
        (void)fusb_set_drd(0);
        usleep(600000u);
        (void)fusb_set_orientation(0);
        g_used_fusb = 0;
    }
    g_host_brought = 0;

    if (g_held_otg_fd >= 0) {
        (void)ioctl(g_held_otg_fd, OTGCORE_IOCTL_STOP);
        close(g_held_otg_fd);
        g_held_otg_fd = -1;
    }

    (void)buspwr_set_role(BUSPWR_ROLE_SINK);
    (void)write_text_file(USB_PWR_CTRL_PATH, "auto");

    if (out_msg && out_cap > 0) snprintf(out_msg, out_cap, "USB-C SSD OFF (SD)");
    return 0;
}

int og_usb_ssd_prepare_raw_host(int im_pid, uint32_t *out_gb, char *out_msg, size_t out_cap) {
    if (out_gb) *out_gb = 0;
    if (g_slot2_patched) {
        sync();
        unpatch_slot2_in_ram(im_pid);
        usleep(250000u);
    }
    ensure_usb_scsi_kmods();

    uint32_t gb = 0;
    if (og_usb_ssd_check_drive(&gb)) {
        if (out_gb) *out_gb = gb;
        return 0;
    }

    (void)buspwr_set_role(BUSPWR_ROLE_DRP_HOST);
    usleep(250000u);
    if (fusb_read_state(NULL, NULL) == 0) {
        g_used_fusb = 1;
        uint8_t cc = beets_query_cc_lane();
        if (cc != 0u) bringup_host_for_cc(cc);
        for (int t = 0; t < 20; t++) {
            if (og_usb_ssd_check_drive(&gb)) {
                if (out_gb) *out_gb = gb;
                return 0;
            }
            usleep(200000u);
        }
    }
    if (out_msg && out_cap > 0) snprintf(out_msg, out_cap, "PLUGUE SSD NO USB-C");
    return -1;
}

/* AUTO SSD: porta em modo host, SEM redirecionar o Slot 2. 0 = pronta para esperar o SSD. */
int og_usb_ssd_wait_start(void) {
    ensure_usb_scsi_kmods();
    g_host_brought = 0;
    (void)buspwr_set_role(BUSPWR_ROLE_DRP_HOST);
    usleep(250000u);
    if (fusb_read_state(NULL, NULL) != 0) {
        (void)buspwr_set_role(BUSPWR_ROLE_SINK);
        return -1;
    }
    g_used_fusb = 1;
    return 0;
}

/* Retorna 1 se o SSD esta presente. replug=1: rele o lado do conector no proximo encaixe. */
int og_usb_ssd_wait_poll(uint32_t *out_gb, int replug) {
    if (og_usb_ssd_check_drive(out_gb)) return 1;
    if (replug) g_host_brought = 0;
    if (g_used_fusb && !g_host_brought) {
        uint8_t cc = beets_query_cc_lane();
        if (cc != 0u) bringup_host_for_cc(cc);
    }
    return 0;
}
