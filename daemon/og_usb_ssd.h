/* Sony ILME-FX30 (Ver. 6.01) Safe USB-C 3.0/3.2 SSD Slot-2 Engine for /setting/fx30_suited
 *
 * Triggered on-demand via 1.5s Trash (0x1f8) hold (toggle ON <-> OFF).
 * Zero ptrace on im.elf; full Beets CC1/CC2 SuperSpeed polarity (5G/10G);
 * online-gated Slot 2 takeover; clean Sink/Device restore on disarm or SIGTERM.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Read-only pre-flight check for `fx30_suited --self-check` (0 = PASS, <0 = FAIL). */
int og_usb_ssd_selfcheck(int im_pid, char *diag, size_t diag_cap);

/* Arm USB-C SuperSpeed Host (Beets DRP/Host + CC1/CC2 orientation + fusb drd_flip, zero ptrace).
 * Only redirects Slot 2 -> /dev/sda once /dev/sda enumerates. */
int og_usb_ssd_arm(int im_pid, char *out_msg, size_t out_cap);

/* Periodic hotplug poll while USB-C SSD Host is armed:
 *   +1 = /dev/sda appeared & Slot 2 redirected (*out_gb and *out_speed_mbps set)
 *   -1 = /dev/sda removed & Slot 2 restored to stock SD
 *    0 = no state change */
int og_usb_ssd_poll(int im_pid, uint32_t *out_gb, uint32_t *out_speed_mbps);

/* Disarm USB-C Host (sync, restore Slot 2 -> SD card, restore Sink role=1 & DWC3 Device). */
int og_usb_ssd_disarm(int im_pid, char *out_msg, size_t out_cap);

/* Non-blocking check for enumerated /dev/sda USB drive.
 * Returns 1 if /dev/sda is present with size > 0 (sets *out_gb), else 0. */
int og_usb_ssd_check_drive(uint32_t *out_gb);

/* Prepare USB-C Host for direct Linux backup (NO Slot-2 redirect to im.elf!).
 * If Slot 2 was previously redirected to /dev/sda, unpatches it safely first so
 * im.elf and the backup writer never touch the same exFAT filesystem concurrently.
 * Returns 0 when /dev/sda is ready for exclusive backup access, <0 otherwise. */
int og_usb_ssd_prepare_raw_host(int im_pid, uint32_t *out_gb, char *out_msg, size_t out_cap);

/* AUTO SSD: poe a porta em modo host e espera o SSD, sem redirecionar o Slot 2.
 * Para sair, use og_usb_ssd_disarm(). */
int og_usb_ssd_wait_start(void);
int og_usb_ssd_wait_poll(uint32_t *out_gb, int replug);
