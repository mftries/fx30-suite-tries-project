# TRIES PROJECT — Sony ILME-FX30 (Ver. 6.01) Suite

> **Hardware-verified on physical Sony ILME-FX30 (Ver. 6.01)**
> **Windows Single-EXE + macOS Universal `.dmg` (Apple Silicon & Intel)**
> Zero Sony firmware binary (`/usr`) modifications · Zero NVRAM writes · 1-Click Uninstall & SD Kill-Switch (`FX30_SUITE.OFF`)

[![Latest Release](https://img.shields.io/github/v/release/mftries/fx30-suite-tries-project?style=flat-square&color=f59e0b)](https://github.com/mftries/fx30-suite-tries-project/releases/latest)
[![Camera](https://img.shields.io/badge/Camera-Sony%20ILME--FX30%20v6.01-black?style=flat-square)](#)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20%7C%20macOS%20Universal-2563eb?style=flat-square)](#)

---

## ✨ Features / Recursos (`v1.3.4`)

### 1. On-Camera TRIES PROJECT RAM Menu (`EN` / `PT-BR`)
Open directly on the FX30 LCD — **no PC or USB cable needed** after installing the Permanent Suite!
- **Hold Center Button (`OK`, between Peaking & Zebra) ≥ 1.0 s** to open the compact anti-flicker overlay menu (`100% read-only` on `im.elf`, zero Power-switch freeze).
- **8 items inside the menu:**
  1. **`1. OPEN GATE 3.8K`** (`ON / OFF` · locked as `[LOCK]` while 5.7K is active)
  2. **`2. 5.7K (XAVC S 4K)`** (`ON / 0NVR` · 100% RAM-Only, Zero NVRAM, auto-disables 3.8K first, auto-refreshes live view, auto-cleans on Power-off!)
  3. **`3. USB-C SSD 10G`** (`ON / OFF` · live `GB` + `10G`/`5G` link speed detection)
  4. **`4. PLAYBACK 3:2`** (`P29` · in-camera playback of 3:2 Open Gate clips)
  5. **`5. REFRESH VIEW / ATUALIZAR TELA`** (manual live-view reload — Refresh only runs when triggered inside the menu!)
  6. **`6. CLEAR NVRAM/5.7K / LIMPAR NVRAM/5.7K`** (`[RESET]` · cleans any 5.7K RAM residue + checks/resets NVRAM `0x0155d630 -> 0` K17 recovery so Open Gate 3.8K always re-enables cleanly!)
  7. **`7. LANGUAGE / IDIOMA`** (`PT-BR ↔ EN`, persisted in `/setting/fx30_lang.dat`)
  8. **`8. CLOSE MENU / FECHAR MENU`**

### 2. Open Gate 3:2 — 3.8K (`3840×2560`) + `XAVC S-I 4K` + `XML 3:2`
- **Automatic on boot** (100% RAM patches: `L5 + L16 + L19 + S16`), toggleable anytime ON ↔ OFF (`16:9` stock).
- **Supported codecs in 3.8K Open Gate (`23.98p` NTSC / `25p` PAL):**
  - **`XAVC S-I 4K` All-Intra (`240M 4:2:2 10-bit`, `23.98p / 25p / 29.97p`)** — via `og_xavcsi_fx30_601` (PR #37).
  - **`XAVC S 4K`** (`4:2:2 10-bit` & `4:2:0 8-bit`, `23.98p / 25p`).
  - **`XAVC HS 4K`** (`4:2:0 10-bit`, `23.98p / 25p` — *avoid `XAVC HS 4:2:2 10-bit` on FW 6.01*).
- **NRT XML 3:2 Fix (`nrt_xml_fx30_601_guarded`, PR #30):** writes `pixel="3840" numOfVerticalLine="2560"` to both `*M01.XML` sidecars and embedded MP4 `meta -> xml ` atoms while keeping `<Device>` / gyro metadata intact for **Gyroflow** and **Catalyst Browse** (and leaving DCI `4096×2160`, `1080p`, and `720p` untouched).

### 3. 5.7K 3:2 (`5760×3840`) — 100% RAM-Only, ZERO NVRAM!
- Uses the **PR #48 volatile `.text` patch** (`og57cp_volatile_fx30_v1` in `HsTypeToIndex`) instead of the legacy `K16` write to `0x0155d630` (non-volatile CamShadow/NVRAM).
- **Strict safety guards:**
  - Verifies **`0x0155d630 == 0`** and all 11 byte-level guards before writing a single byte.
  - **Never persisted** across reboots — powering off the camera restores 100% stock with zero NVRAM trace.
  - **Automatic safety interlock:** enabling 5.7K automatically disables 3.8K first; while 5.7K is ON, 3.8K is locked (`[LOCK]`) both in the menu and on the `Focus Mag (5)` shortcut.
- **Format requirement:** **`XAVC S 4K` (`23.98p` / `25p`)** (~300 Mbps — use a fast **USB-C SSD 10G** or **CFexpress Type A** card!).

### 4. USB-C SSD `10G` (10 Gbps) Recording — Zero `ptrace` Engine
- Rewritten with **zero `ptrace` on `im.elf`**, eliminating SD1 and Power-switch lockups!
- Uses native Sony BIONZ XR **Beets `CC1`/`CC2` SuperSpeed polarity** (`/proc/udm/usb_beets` + `/proc/udm/usb_portMonitor` + `/proc/udm/fusb`), transient `/dev/usb/buspwr` (`BUSPWR_ROLE_SINK = 1` on disarm + auto-disarm on `SIGTERM`), and **pure sysfs polling** (`/sys/block/sda/size`).
- **Online-gated Slot 2 takeover:** Slot 1 (`SD1`) and Slot 2 (`SD2`) remain 100% stock until `/dev/sda` actually enumerates; unplugging or disarming cleanly restores Slot 2 → SD and normal Power-switch shutdown.

### 5. In-Camera 3:2 Playback (`P29` / `avdec8k_fx30_v1`)
- Always active on boot in RAM — plays back `3840×2560` Open Gate clips directly on the FX30 LCD without `"Cannot display"` errors.

### 6. Desktop App (`Permanent Suite` + `RAM-Only` Tabs)
- **Windows (`FX30_Suite_v1.3.4.exe`):** single portable native Win32 `.exe` (PT/EN UI, embedded Zadig USB driver helper, `Restore USB (SD)` 1-click revert to `USBSTOR`, `Make BMP` tool, 7-module CT6 15/15 verification).
- **macOS (`FX30_Suite_macOS_v1.3.4.dmg`):** self-contained Universal (`arm64` Apple Silicon + `x86_64` Intel) `.app` with native `/usr/bin/sudo -A` (works with **SIP ON**!).
- **RAM-Only Tab (Zero Flash Writes):** test `Open Gate 3.8K`, `Playback 3:2`, `USB-C SSD`, or `Boot Splash` *(⚠️ marked **Experimental / Not Recommended**)* purely in RAM without installing anything.

---

## 🎮 Camera Controls & Shortcuts / Atalhos na Câmera

| Button / Botão | Action / Ação |
|---|---|
| **Center Button (`OK`)** hold ≥ 1.0 s | Open **TRIES PROJECT RAM Menu** (`EN / PT-BR`, Refresh is inside this menu) |
| **Focus Mag (`5 / C5`)** hold ≥ 1.2 s | Quick toggle **Open Gate 3.8K ON ↔ 16:9 OFF** + Auto-Refresh *(locked while 5.7K is ON)* |
| **Trash (`4 / C4`)** hold ≥ 1.5 s | Quick toggle **USB-C SSD 10G ON ↔ OFF (SD)** |
| **Playback 3:2 (`P29`)** | Active automatically on boot |

---

## 📖 Step-by-Step Instructions / Passo a Passo

### A. Installation / Instalação

#### Windows
1. Download **`FX30_Suite_v1.3.4.exe`** from **[Releases](https://github.com/mftries/fx30-suite-tries-project/releases/latest)**.
2. On your **FX30 (Firmware 6.01)**: set **`MENU → Setup → USB → USB Connection Mode → Mass Storage (MSC)`**, ensure **Bluetooth = On**, and battery > 50%.
3. Connect the FX30 via USB-C and run **`FX30_Suite_v1.3.4.exe`**.
4. **First time on Windows:** click **`Install USB Driver (Zadig)`** and install `libusb-win32` for `ILME-FX30` (`054C:0E0E`), and then for `Sony USB Device` (`054C:0336`) when it enters Service Mode.
   - *Tip:* Whenever you want to read your SD card via USB in Windows Explorer again, click **`Restore USB (SD)`** inside the app to revert to stock `USBSTOR`.
5. Click **`1. Pre-flight / Update Suite`** (verifies 6/6 subsystems & 15/15 CT6 checks) → **`2. Install Permanent Suite`**.
6. Unplug USB and reboot the camera *(if running a second USB session back-to-back, pull the battery for ~5 s for a clean cold boot)*.

#### macOS (Apple Silicon & Intel — SIP ON)
1. Download **`FX30_Suite_macOS_v1.3.4.dmg`** from **[Releases](https://github.com/mftries/fx30-suite-tries-project/releases/latest)**.
2. Drag **`FX30 Suite.app`** into **Applications**.
3. First launch: right-click → **Open** (or run `xattr -cr "/Applications/FX30 Suite.app"` in Terminal).
4. Connect the FX30 in **USB Mass Storage (MSC)** mode, run **`Pre-flight`** → **`Install Permanent Suite`**, and enter your macOS password when prompted.

---

### B. How to Record to USB-C SSD `10G` / Como usar o SSD USB-C `10G`

> ⚠️ **Important order / Ordem exata:** always keep **Slot 2 empty** before plugging in the SSD, so the camera mounts Slot 2 through the SSD driver!

1. **Leave Slot 2 empty** (keep your SD card out of Slot 2 for now).
2. **Enable USB-C SSD:** hold **Trash (`4`) ≥ 1.5 s** (or select **`3. USB-C SSD 10G`** in the on-camera menu). Screen shows **`USB-C SSD ON - PLUG SSD`**.
3. **Plug in your exFAT USB-C SSD** (use a short, full-featured 10 Gbps USB-C cable).
4. Wait 1–3 seconds until the green banner appears: **`SSD XXXGB 10G - INSERT SD2`** (or `5G`).
5. **Now insert any dummy SD card into Slot 2** (it is NEVER written to — it only triggers Sony's Slot 2 mount!).
6. Set Recording Media to **Slot 2** and hit **REC**! *(Works with 16:9, Open Gate 3.8K `XAVC S-I 4K 240M`, `XAVC S 4K`, and 5.7K!)*
7. **To return to normal SD recording:** stop REC → unplug the SSD or hold **Trash (`4`) ≥ 1.5 s** (**`USB-C SSD OFF (SD)`**) → put your SD card back in Slot 1 or Slot 2 and shoot normally (Power switch works normally too!).

---

### C. How to Use `5.7K 3:2` (RAM · Zero NVRAM) / Como usar o `5.7K`

1. Hold **Center Button (`OK`) ≥ 1.0 s** to open the **TRIES PROJECT RAM Menu**.
2. Select **`2. 5.7K (XAVC S 4K)`** and press **`OK`**:
   - If **Open Gate 3.8K** was ON, it is **automatically turned OFF first** for safety.
   - The menu verifies `0x0155d630 == 0` (Zero NVRAM), displays **`5.7K ON: XAVC S 4K ONLY!`** (`5.7K ON: SO XAVC S 4K!`), and **automatically refreshes the live view**.
3. Set your camera format to **`XAVC S 4K` (`23.98p` or `25p`)** and record (recommended on **USB-C SSD 10G** or **CFexpress Type A** due to ~300 Mbps bitrate).
4. **To return to 3.8K or 16:9:** open the menu and toggle **`2. 5.7K (XAVC S 4K)`** OFF (auto-refreshes back to 16:9), or simply power off the camera — **5.7K is 100% RAM-only and never persists across reboots**.

---

## 🛡️ Safety, Emergency Kill-Switches & Uninstall

- **Zero Sony ELF binaries modified:** `/usr/lib/*`, `av-cam`, `cpapp-b`, and `appFw.so` are never modified on flash. Only a single 503-byte in-place line is added to `/usr/bin/startBTCore.sh` (original verified backup kept at `/setting/startBTCore.sh.stock`).
- **SD Card Kill-Switches (no PC needed):**
  - Place an empty file named **`FX30_SUITE.OFF`** on the SD card root → disables the daemon completely on boot (100% factory stock).
  - Place **`FX30_OG.OFF`** on the SD card root → skips Open Gate on boot while keeping Playback 3:2 and USB-C SSD available.
- **1-Click Uninstall:** run **`3. Uninstall (Restore Stock)`** in the Windows or macOS app to restore `/usr/bin/startBTCore.sh` byte-for-byte and remove `/setting/fx30_suited`.

---

## 📁 Repository Structure

- `daemon/` — FX30 6.01 AArch64 daemon (`fx30_suited.c`), zero-`ptrace` USB-C SSD 10G engine (`og_usb_ssd.c` / `.h`), Open Gate 3.8K + XAVC S-I + NRT XML tables (`fx30_og38_tables.h`), 5.7K Zero-NVRAM tables (`fx30_og57_tables.h`), `P29` 3:2 playback (`fx30_pb32_p29.h`), preflight/install/uninstall loaders, and Zig build script (`build_fx30_suite.js`).
- `windows/` — Native Win32 dark GUI (`fx30_win_gui.c`), CT6 runner (`suite_runner.py`), `make_splash.ps1`, `revert_driver.ps1`, and pre-configured `driver/zadig.ini`.
- `macos/` — Universal `FX30 Suite.app` resources (`mac_runner.py`, `mac_server.py`, `askpass.sh`, `ui/index.html`) + `.github/workflows/build-macos-dmg.yml`.

---

## 🙏 Credits & Acknowledgments

This project builds on the incredible open-source reverse-engineering work of the Sony camera community:

- **[SonyHax](https://github.com/SonyHax)** (`fx3-open-gate-research`, `A7Siii-Open-Gate-Research`) — Foundation for the permanent suite architecture, on-camera OSD/input polling, and initial USB-C SSD Slot-2 research.
- **[ArcaneLantern/fx30-open-gate-test](https://github.com/ArcaneLantern/fx30-open-gate-test)** & contributors — FX30 6.01 Open Gate 3:2 (`L5/L16/L19/S16`), `P29` 3:2 Playback (`avdec8k_fx30_v1`), **PR #30** (`nrt_xml_fx30_601_guarded` NRT XML 3:2 fix), **PR #37** (`og_xavcsi_fx30_601` XAVC S-I 4K All-Intra 3:2), and **PR #48** by **@jeromykovatana** (`og57cp_volatile_fx30_v1` — 100% volatile Zero-NVRAM 5.7K fix in `HsTypeToIndex`).
- **[Erlla/sony-a7m4-custom-firmware](https://github.com/Erlla/sony-a7m4-custom-firmware)** — Method 19 USB-C SSD research (zero-`ptrace` Beets `CC1`/`CC2` SuperSpeed polarity, `/proc/udm/fusb` `drd_flip`/`typec_flip`, transient `/dev/usb/buspwr`, and sysfs polling architecture).
- **[nolan2628/ZVE10-Plugin](https://github.com/nolan2628/ZVE10-Plugin)** — Inspiration for on-camera overlay menu design and anti-flicker rendering analysis.
- **[ma1co/Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE)** — Sony USB MSC/Senser authentication & service-mode transport library.
- **[pbatard/libwdi (Zadig)](https://github.com/pbatard/libwdi)** — Windows `libusb-win32` USB driver installer.

Built & maintained by **TRIES PROJECT**.

> **Disclaimer:** Unofficial experimental software exclusively for **Sony ILME-FX30 (Firmware 6.01)**. Back up your settings before use; you assume all risks. Never unplug USB or remove the battery while installing or uninstalling.
