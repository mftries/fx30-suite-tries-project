# TRIES PROJECT — Sony ILME-FX30 (Ver. 6.01) Permanent Suite

> **Based on [SonyHax] FX3 / FX3A research & features:** https://github.com/SonyHax

Reversible permanent suite for the **Sony ILME-FX30 (Firmware 6.01)** with a standalone native Windows desktop app (**`FX30_Suite.exe`** — single `.exe`, zero local server, zero browser, PT/EN UI, built-in USB driver helper).

---

## Features / Recursos

- **Two modes inside one app (`Permanent Suite` & `RAM-Only`):**
  - **Permanent Suite tab:** Pre-flight/Update, Install (503 B in-place), Uninstall (factory stock), 6-module CT6 Simulation, and built-in USB Driver helper.
  - **RAM-Only tab (Zero Flash Writes):** apply **Open Gate 3:2 3.8K**, **3:2 Playback (P29)**, **USB-C 3.0 SSD (Slot 2)**, or **Custom Boot Splash (`OPENGATE_BOOT.BMP` 640×480 24-bit on SD / built-in TRIES PROJECT logo)** purely in RAM — zero writes to `/usr` or `/setting`, rebooting restores 100% factory stock!
- **Open Gate 3:2 3.8K (`3840×2560`) on boot** — 100% RAM patches (`L5 + L16 + L19 + S16`), **zero 5.7K/NVRAM writes**.
- **In-Camera 3:2 Playback (`P29` / `avdec8k_fx30_v1`)** — uses the A7 IV `7690×4320` decoder channel in RAM so `3840×2560` Open Gate clips play directly on the FX30 LCD (always active on boot, even when Open Gate is toggled OFF).
- **Live Open Gate ON/OFF Toggle + Auto-Refresh** — hold **Focus Mag (button 5 / C5) ≥ 1.2 s** to switch between `OPEN GATE 3:2 ON` and `OPEN GATE 16:9 OFF` (saved persistently in `/setting/fx30_og_mode.dat`) and **automatically refresh the live view**.
- **Instant Live-View Refresh** — hold **Center Button (OK / ENTER) ≥ 1.0 s** to reload the live view (`REFRESH LIVE VIEW`) via Sony's `InfraInput` UIPC queue without leaving Movie mode.
- **USB-C 3.0 SSD Recording (Slot 2)** — hold **Trash (button 4 / C4) ≥ 1.5 s** to arm USB-C 3.0 SuperSpeed Host + redirect Slot 2 to `/dev/sda`, with automatic `SSD READY: XXX GB` OSD toast.
- **100% Reversible & SD Emergency Kill-Switches:**
  - Put an empty file named `FX30_SUITE.OFF` on the SD card root to disable the daemon completely at boot.
  - Put `FX30_OG.OFF` on the SD card root to skip Open Gate while keeping Playback 3:2 and USB-C SSD active.
  - Only a single 503-byte in-place line is added to `/usr/bin/startBTCore.sh` (verified backup saved in `/setting/startBTCore.sh.stock`, 1-click **Uninstall** restores factory stock byte-for-byte).

---

## Camera Shortcuts / Atalhos na FX30

| Button / Botão | Action / Ação |
|---|---|
| **Focus Mag (5 / C5)** hold ≥ 1.2 s | Toggle **Open Gate 3:2 ON ↔ 16:9 OFF** + **automatic Live-View refresh** (persists across boots) |
| **Center Button (OK)** hold ≥ 1.0 s | **Refresh Live View** (reloads 3:2 ↔ 16:9 immediately) |
| **Trash (4 / C4)** hold ≥ 1.5 s | Arm **USB-C 3.0 SSD on Slot 2** (`USB-C SSD HOST ON` → `SSD READY: XXX GB`) |
| **Playback 3:2 (P29)** | Always active automatically on boot |

---

## Quick Start (Windows) / Início Rápido (Windows)

1. Download **`FX30_Suite.exe`** from the **[Releases](../../releases)** page.
2. Double-click **`FX30_Suite.exe`** (single portable native Windows app, PT/EN language switch in the top bar).
3. Connect your **Sony FX30 (Firmware 6.01)** via USB-C in **USB Connection Mode: Mass Storage** (ensure battery > 70% and Bluetooth = On in camera Menu).
4. **First time on Windows:** click **5. Install USB Driver** inside the app (pre-configured for `libusb-win32`) and install the driver for `054C:0E0E` (Mass Storage) and then for `054C:0336` once the camera switches to Service Mode. Whenever you want to read your SD card via USB in Windows Explorer again, click **Restore USB (SD)** to revert back to stock `USBSTOR`.
5. Use **Make BMP** anytime to convert any PNG/JPG/BMP image to `640×480` 24-bit `OPENGATE_BOOT.BMP` for your SD card root.
6. Run **1. Pre-flight / Update Suite** first (zero `/usr` writes, verifies 6/6 subsystems), then **2. Install Permanent Suite** — or test any feature safely from the **RAM-Only (No Install)** tab!

---

## Repository Structure

- `daemon/` — FX30 6.01 AArch64 daemon (`fx30_suited.c`), USB-C SSD engine (`og_usb_ssd.c`), `P29` 3:2 playback table (`fx30_pb32_p29.h`), Open Gate 3.8K tables (`fx30_og38_tables.h`), preflight/install/uninstall loaders, and Zig build script (`build_fx30_suite.js`).
- `windows/` — Native Win32 dark GUI (`fx30_win_gui.c`), CT6 runner (`suite_runner.py`), and pre-configured `driver/zadig.ini`.

---

## Credits & Disclaimer

- **Based on [SonyHax] FX3 / FX3A features:** https://github.com/SonyHax
- Built & packaged by **TRIES PROJECT**.
- **Disclaimer:** Use at your own risk. Tested exclusively on **Sony ILME-FX30 Firmware 6.01**. Do not unplug USB or remove the battery while installing or uninstalling.
