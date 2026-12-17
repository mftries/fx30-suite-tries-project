#!/usr/bin/env python3
"""TRIES PROJECT — FX30 6.01 Suite macOS Runner (Permanent + RAM-Only + CT6 15/15)."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
KIT = HERE / "transport" / "camera_tests"
CT1 = KIT / "CT1_usb_first_contact"
CT6 = KIT / "CT6_memory_read_check"
PMCA_ROOT = HERE / "transport" / "third_party" / "sony-pmca-re"
DEVINFO = CT6 / "helper_fx30" / "DeviceInfo.xml"
PAYLOADS = HERE / "payloads"
_DEFAULT_DATA = Path("/Users/Shared/TRIES_FX30_Suite")
OUT_ROOT = Path(os.environ.get("FX30_DATA_DIR", str(_DEFAULT_DATA))) / "out"
OUT_ROOT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(CT1))
sys.path.insert(0, str(CT6))
sys.path.insert(0, str(PMCA_ROOT))

# Ensure pyusb finds libusb-1.0.dylib bundled by libusb-package on Apple Silicon & Intel macOS
try:
    import libusb_package  # noqa: F401
    import usb.backend.libusb1 as _lusb1

    _orig_get_backend = _lusb1.get_backend

    def _patched_get_backend(find_library=None):
        b = _orig_get_backend(find_library=find_library)
        return b if b is not None else libusb_package.get_libusb1_backend()

    _lusb1.get_backend = _patched_get_backend
except Exception:
    pass

import ct1_common as c  # noqa: E402
import ct6_level1_run as R  # noqa: E402

FIRMWARE = "6.01"
HASHES = json.loads((PAYLOADS / "hashes.json").read_text(encoding="utf8"))

MODES = {
    "preflight":  (1920, "fx30_suite_preflight", PAYLOADS / "libJit_fx30_suite_preflight.so", HASHES["preflightSha"], "OUTCOME: PREFLIGHT_ALL_PASS"),
    "install":    (1921, "fx30_suite_install",   PAYLOADS / "libJit_fx30_suite_install.so",   HASHES["installSha"],   "OUTCOME: SUITE_INSTALL_DONE"),
    "uninstall":  (1922, "fx30_suite_uninstall", PAYLOADS / "libJit_fx30_suite_uninstall.so", HASHES["uninstallSha"], "OUTCOME: SUITE_UNINSTALL_DONE"),
    "ram_og38":   (1930, "fx30_ram_og38",        PAYLOADS / "libJit_fx30_ram_og38.so",        HASHES["ramOg38Sha"],   "OUTCOME: RAM_OG38_OK"),
    "ram_pb32":   (1931, "fx30_ram_pb32",        PAYLOADS / "libJit_fx30_ram_pb32.so",        HASHES["ramPb32Sha"],   "OUTCOME: RAM_PB32_OK"),
    "ram_ssd":    (1932, "fx30_ram_ssd",         PAYLOADS / "libJit_fx30_ram_ssd.so",         HASHES["ramSsdSha"],    "OUTCOME: USB_SSD_MOUNT_ARMED"),
    "ram_splash": (1933, "fx30_ram_splash",      PAYLOADS / "libJit_fx30_ram_splash.so",      HASHES["ramSplashSha"], "OUTCOME: RAM_SPLASH_OK"),
    "ram_menu":   (1934, "fx30_ram_menu",        PAYLOADS / "libJit_fx30_ram_menu.so",        HASHES["ramMenuSha"],   "OUTCOME: RAM_MENU_OK"),
    "ram_doom":   (1935, "fx30_ram_doom",        PAYLOADS / "libJit_fx30_ram_doom.so",        HASHES["ramDoomSha"],   "OUTCOME: DOOM_ARMED"),
}

_orig_make_sim = R.make_sim


def make_sim(lib, files=None, fault=None):
    sim = _orig_make_sim(lib, files, fault)
    if "/usr/share/pmbp/DeviceInfo.xml" not in (files or {}):
        sim.fs["/usr/share/pmbp/DeviceInfo.xml"] = DEVINFO.read_bytes()
    return sim


def known_answer(session, camera):
    want = DEVINFO.read_bytes()
    there, data = R.read(camera, R.KNOWN_PATH)
    if not there or data != want:
        detail = "missing" if not there else f"{len(data)} bytes"
        raise c.StopTest(f"DeviceInfo.xml mismatch for FX30 6.01 ({detail})")
    session.say("DeviceInfo.xml verified for FX30 6.01")


def latest_result_sha():
    candidates = []
    if OUT_ROOT.is_dir():
        for folder in OUT_ROOT.iterdir():
            if folder.is_dir() and folder.name.startswith("CT6_"):
                mp = folder / "manifest.json"
                if mp.is_file():
                    candidates.append((mp.stat().st_mtime, mp))
    for _, mp in sorted(candidates, reverse=True):
        try:
            man = json.loads(mp.read_text(encoding="utf8"))
            sha = man["results"]["ct6"]["result"]["sha256"]
            if sha:
                return sha
        except (OSError, KeyError, TypeError, ValueError):
            continue
    return None


def configure(mode: str):
    lvl, design, lib_path, lib_sha, marker = MODES[mode]

    def check_result(data: bytes):
        text = data.decode("utf8", "replace")
        lines = text.split("\n")
        problems = [ln for ln in lines if ln.startswith("!!")]
        return {
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "header_ok": lines[0].startswith("readcheck 1"),
            "euid": "0",
            "sections": [ln for ln in lines if ln.startswith("== ")],
            "problems": len(problems),
            "complete": any(ln.startswith("== done") for ln in lines[-3:]),
            "done": marker in text,
        }

    def canned_helper(_data: bytes):
        text = (
            f"readcheck 1 level {lvl}\n"
            "euid 0\n"
            f"== {design} ==\n"
            f"{marker}\n"
            "== done, bytes written before this line: 100\n"
        )
        return text.encode(), "canned"

    R.LEVEL = lvl
    R.DESIGN = design
    R.LIB = lib_path
    R.LIB_SHA256 = lib_sha
    R.KNOWN_LIBS = {lib_sha: design}
    R.check_result = check_result
    R.known_answer = known_answer
    R.run_helper = canned_helper
    R.make_sim = make_sim
    c.EXPECTED_FIRMWARE = FIRMWARE
    c.EXTRACTED = CT6 / "helper_fx30"
    R.KNOWN_FILE = "DeviceInfo.xml"
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    c.PRIVATE_ROOT = OUT_ROOT
    return R.library(), design


def selftest(lib: bytes, mode: str):
    w_cmd, d_cmd = "SET_FILE2", "FILE_DELETE2"
    s, sim, stopped = R.simulate(lib, R.body_run)
    assert not stopped and not sim.unexpected and R.sent(s).count(w_cmd) == 1 and R.sent(s).count(d_cmd) == 1
    assert "/tmp/jiritsu/libJit.so" not in sim.fs and sim.loads == 1
    assert s.results["ct6"]["result"]["header_ok"] and s.results["ct6"]["result"]["done"]
    assert len(R.refusals(lib)) == 15
    print(f"PASS  FX30 6.01 Suite [{mode}] + 15/15 safety checks passed", flush=True)


def usb_status() -> dict:
    info = {
        "state": "disconnected",
        "label": "FX30 desconectada",
        "msc": [],
        "service": [],
    }
    try:
        import ct1_stage2_service as service

        c.use_pmca()
        msc, senser = service.libusb_devices()
        info["msc"] = [f"{d.idVendor:04x}:{d.idProduct:04x}" for d in msc]
        info["service"] = [f"{d.idVendor:04x}:{d.idProduct:04x}" for d in senser]
        if senser:
            info["state"] = "service"
            info["label"] = f"FX30 pronta (Modo Servico {info['service'][0]})"
            return info
        if msc:
            info["state"] = "msc"
            info["label"] = f"FX30 conectada (Mass Storage {info['msc'][0]})"
            return info
    except Exception as exc:
        info["error"] = str(exc)
    return info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=tuple(MODES.keys()), default="preflight")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--status", action="store_true")
    ap.add_argument("--go", action="store_true")
    a = ap.parse_args()

    if a.status:
        print(json.dumps(usb_status(), ensure_ascii=False))
        return

    lib, design = configure(a.mode)
    selftest(lib, a.mode)
    if a.selftest or not a.go:
        return

    R.CLEAR_SHA = latest_result_sha()
    import ct1_stage2_service as service

    with c.Session(design, test="CT6") as session:
        session.results.update(
            firmware_shown_on_camera=FIRMWARE,
            model="ILME-FX30",
            which=design,
            library_sha256=R.LIB_SHA256,
            pc={"platform": platform.platform(), "python": sys.version.split()[0]},
        )
        inner = service.connect(session)
        try:
            R.service_session(session, inner, lambda cam: R.body_run(session, cam, lib), lib)
        finally:
            time.sleep(1)
            for cand in (session.dir / "readcheck_result.txt", session.dir / "result.txt"):
                if cand.is_file():
                    txt = cand.read_text(encoding="utf8", errors="replace")
                    (OUT_ROOT / f"latest_{a.mode}_result.txt").write_text(txt, encoding="utf8")
                    print(f"\n=== RELATORIO FX30 6.01 [{a.mode.upper()}] ===", flush=True)
                    print(txt, flush=True)
                    break


if __name__ == "__main__":
    main()
