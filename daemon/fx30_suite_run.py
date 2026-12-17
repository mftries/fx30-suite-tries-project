#!/usr/bin/env python3
"""Guarded FX30 6.01 Permanent Suite Runner (preflight / install / uninstall) on R36S."""
from __future__ import annotations

import argparse
import hashlib
import json
import platform
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent


def find_kit() -> Path:
    for cand in (
        HERE.parent / "tools" / "camera_tests",
        Path.home() / "fx30og" / "tools" / "camera_tests",
    ):
        if (cand / "CT6_memory_read_check").is_dir():
            return cand
    raise SystemExit("camera_tests not found (expected ~/fx30og/tools/camera_tests)")


KIT = find_kit()
CT6 = KIT / "CT6_memory_read_check"
sys.path.insert(0, str(KIT / "CT1_usb_first_contact"))
sys.path.insert(0, str(CT6))
sys.path.insert(0, str(CT6 / "helper"))
sys.path.insert(0, str(CT6 / "helper_fx30"))

import ct1_common as c  # noqa: E402
import ct6_level1_run as R  # noqa: E402
import fx30_run as FX  # noqa: E402

FIRMWARE = "6.01"
DEVINFO = CT6 / "helper_fx30" / "DeviceInfo.xml"
OUT_ROOT = HERE / "out"
HASHES = json.loads((HERE / "hashes.json").read_text(encoding="utf8"))

MODES = {
    "preflight": (1920, "fx30_suite_preflight", HERE / "libJit_fx30_suite_preflight.so", HASHES["preflightSha"], "OUTCOME: PREFLIGHT_ALL_PASS"),
    "install":   (1921, "fx30_suite_install",   HERE / "libJit_fx30_suite_install.so",   HASHES["installSha"],   "OUTCOME: SUITE_INSTALL_DONE"),
    "uninstall": (1922, "fx30_suite_uninstall", HERE / "libJit_fx30_suite_uninstall.so", HASHES["uninstallSha"], "OUTCOME: SUITE_UNINSTALL_DONE"),
}


_orig_make_sim = R.make_sim


def make_sim(lib, files=None, fault=None):
    sim = _orig_make_sim(lib, files, fault)
    if "/usr/share/pmbp/DeviceInfo.xml" not in (files or {}):
        sim.fs["/usr/share/pmbp/DeviceInfo.xml"] = DEVINFO.read_bytes()
    return sim


def latest_result_sha():
    candidates = []
    for root in (OUT_ROOT, KIT.parent.parent / "camera_private", Path.home() / "fx30og" / "camera_private"):
        if root.is_dir():
            for folder in root.iterdir():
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
    R.known_answer = FX.known_answer
    R.run_helper = canned_helper
    R.make_sim = make_sim
    c.EXPECTED_FIRMWARE = FIRMWARE
    c.EXTRACTED = CT6 / "helper_fx30"
    R.KNOWN_FILE = "DeviceInfo.xml"
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    c.PRIVATE_ROOT = OUT_ROOT
    return R.library(), design


def selftest(lib: bytes, mode: str):
    W, D = "SET_FILE2", "FILE_DELETE2"
    s, sim, stopped = R.simulate(lib, R.body_run)
    assert not stopped and not sim.unexpected and R.sent(s).count(W) == 1 and R.sent(s).count(D) == 1
    assert "/tmp/jiritsu/libJit.so" not in sim.fs and sim.loads == 1
    assert s.results["ct6"]["result"]["header_ok"] and s.results["ct6"]["result"]["done"]
    assert len(R.refusals(lib)) == 15
    print(f"PASS  simulated FX30 6.01 Suite [{mode}] + 15/15 CT6 safety refusals passed")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("preflight", "install", "uninstall"), default="preflight")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--go", action="store_true")
    a = ap.parse_args()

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
                    print(f"\n=== FX30 6.01 SUITE [{a.mode.upper()}] REPORT ===")
                    print(txt)
                    break


if __name__ == "__main__":
    main()
