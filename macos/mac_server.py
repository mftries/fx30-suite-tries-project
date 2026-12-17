#!/usr/bin/env python3
"""Local backend for TRIES PROJECT — FX30 6.01 Suite (macOS)."""
from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

HERE = Path(__file__).resolve().parent
UI_DIR = HERE / "ui"
DATA_DIR = Path(os.environ.get("FX30_DATA_DIR", "/Users/Shared/TRIES_FX30_Suite"))
OUT_DIR = DATA_DIR / "out"
OUT_DIR.mkdir(parents=True, exist_ok=True)
RUNNER = HERE / "mac_runner.py"
ASKPASS = HERE / "askpass.sh"
PYTHON = sys.executable

ALL_MODES = ("preflight", "install", "uninstall", "ram_og38", "ram_pb32", "ram_ssd", "ram_splash", "ram_menu", "ram_doom")
SUDO_WRAP = 'trap : INT; out=$1; uid=$2; gid=$3; shift 3; "$@"; st=$?; [ -d "$out" ] && chown -R "$uid:$gid" "$out" 2>/dev/null || true; exit $st'

LOCK = threading.Lock()
JOB = {"running": False, "action": "", "exit_code": None, "lines": []}


def _convert_to_24bit_bmp(src: str, dst: str) -> str:
    """Convert any PNG/JPG/BMP to exact 640x480 24-bit uncompressed BMP using macOS built-in sips + pure Python."""
    with tempfile.TemporaryDirectory() as td:
        tmp_bmp = os.path.join(td, "in.bmp")
        subprocess.run(
            ["sips", "-s", "format", "bmp", "-Z", "640", src, "--out", tmp_bmp],
            check=True, capture_output=True, text=True,
        )
        raw = Path(tmp_bmp).read_bytes()
        if raw[:2] != b"BM":
            raise RuntimeError("sips did not produce a BMP file")
        pix_off = struct.unpack_from("<I", raw, 10)[0]
        sw, sh = struct.unpack_from("<ii", raw, 18)
        bpp = struct.unpack_from("<H", raw, 28)[0]
        topdown = sh < 0
        w, h = sw, abs(sh)
        if bpp not in (24, 32):
            raise RuntimeError(f"Unsupported BMP bpp={bpp}")
        ch = bpp // 8
        in_stride = ((w * ch) + 3) & ~3

        # Scale down again if height > 480
        if h > 480:
            subprocess.run(
                ["sips", "-s", "format", "bmp", "--resampleHeight", "480", src, "--out", tmp_bmp],
                check=True, capture_output=True, text=True,
            )
            raw = Path(tmp_bmp).read_bytes()
            pix_off = struct.unpack_from("<I", raw, 10)[0]
            sw, sh = struct.unpack_from("<ii", raw, 18)
            bpp = struct.unpack_from("<H", raw, 28)[0]
            topdown = sh < 0
            w, h = min(sw, 640), min(abs(sh), 480)
            ch = bpp // 8
            in_stride = ((sw * ch) + 3) & ~3

        out_w, out_h = 640, 480
        out_stride = out_w * 3
        canvas = bytearray(out_stride * out_h)
        ox = (out_w - w) // 2
        oy = (out_h - h) // 2
        for y in range(h):
            sy = y if topdown else (h - 1 - y)
            srow = pix_off + sy * in_stride
            dy = out_h - 1 - (oy + y)  # bottom-up BMP
            drow = dy * out_stride + ox * 3
            for x in range(w):
                canvas[drow + x * 3 : drow + x * 3 + 3] = raw[srow + x * ch : srow + x * ch + 3]

        img_sz = len(canvas)
        hdr = struct.pack("<2sIHHI", b"BM", 54 + img_sz, 0, 0, 54)
        dib = struct.pack("<IiiHHIIiiII", 40, out_w, out_h, 1, 24, 0, img_sz, 2835, 2835, 0, 0)
        Path(dst).write_bytes(hdr + dib + bytes(canvas))
        return f"OK: {dst} (640x480 24-bit BMP)"


def make_bmp_interactive() -> tuple[bool, str]:
    try:
        r1 = subprocess.run(
            ["osascript", "-e", 'POSIX path of (choose file with prompt "Select image for OPENGATE_BOOT.BMP" of type {"public.image"})'],
            capture_output=True, text=True,
        )
        if r1.returncode != 0 or not r1.stdout.strip():
            return False, "Cancelado."
        src = r1.stdout.strip()
        r2 = subprocess.run(
            ["osascript", "-e", 'POSIX path of (choose file name with prompt "Save OPENGATE_BOOT.BMP (pick your SD card root)" default name "OPENGATE_BOOT.BMP")'],
            capture_output=True, text=True,
        )
        if r2.returncode != 0 or not r2.stdout.strip():
            return False, "Cancelado."
        dst = r2.stdout.strip()
        msg = _convert_to_24bit_bmp(src, dst)
        return True, msg
    except Exception as exc:
        return False, f"Erro: {exc}"


def run_job(action: str):
    with LOCK:
        if JOB["running"]:
            return False
        JOB["running"] = True
        JOB["action"] = action
        JOB["exit_code"] = None
        JOB["lines"] = [f"[TRIES PROJECT] Iniciando: {action} ..."]

    def worker():
        rc = 0
        try:
            if action == "selftest":
                for m in ALL_MODES:
                    proc = subprocess.Popen(
                        [PYTHON, "-u", str(RUNNER), "--mode", m, "--selftest"],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd=str(HERE),
                    )
                    assert proc.stdout is not None
                    for ln in proc.stdout:
                        with LOCK:
                            JOB["lines"].append(ln.rstrip("\r\n"))
                    proc.wait()
                    if proc.returncode != 0:
                        rc = proc.returncode
                        break
            elif action in ALL_MODES:
                # On macOS (Apple Silicon + Intel), osascript "do shell script ... with administrator privileges"
                # fails with claim_interface: Other error! Real /usr/bin/sudo -A (with native macOS password
                # dialog via SUDO_ASKPASS=askpass.sh) cleanly detaches IOUSBMassStorageDriver even with SIP ON!
                if os.geteuid() != 0 and sys.platform == "darwin":
                    rt = DATA_DIR / "runtime"
                    rt.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(RUNNER, rt / "mac_runner.py")
                    for sub in ("payloads", "transport"):
                        dst_sub = rt / sub
                        if dst_sub.exists():
                            shutil.rmtree(dst_sub)
                        shutil.copytree(HERE / sub, dst_sub)
                    staged_runner = rt / "mac_runner.py"
                    staged_askpass = rt / "askpass.sh"
                    shutil.copy2(ASKPASS, staged_askpass)
                    os.chmod(staged_askpass, 0o755)
                    cmd = [
                        "/usr/bin/sudo", "-A", "-p", "TRIES PROJECT FX30 Suite",
                        "/bin/bash", "-c", SUDO_WRAP, "run",
                        str(OUT_DIR), str(os.getuid()), str(os.getgid()),
                        "/usr/bin/env", f"FX30_DATA_DIR={DATA_DIR}",
                        PYTHON, "-u", str(staged_runner), "--mode", action, "--go",
                    ]
                    env = dict(os.environ, SUDO_ASKPASS=str(staged_askpass))
                    proc = subprocess.Popen(
                        cmd,
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                        cwd=str(DATA_DIR), env=env,
                    )
                else:
                    proc = subprocess.Popen(
                        [PYTHON, "-u", str(RUNNER), "--mode", action, "--go"],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd=str(HERE),
                    )
                assert proc.stdout is not None
                for ln in proc.stdout:
                    with LOCK:
                        JOB["lines"].append(ln.rstrip("\r\n"))
                proc.wait()
                rc = proc.returncode
        except Exception as exc:
            rc = 1
            with LOCK:
                JOB["lines"].append(f"[ERRO] {exc}")
        finally:
            with LOCK:
                JOB["exit_code"] = rc
                JOB["running"] = False
                JOB["lines"].append("[TRIES PROJECT] OK" if rc == 0 else f"[TRIES PROJECT] ERRO (rc={rc})")

    threading.Thread(target=worker, daemon=True).start()
    return True


def get_usb_status() -> dict:
    try:
        r = subprocess.run([PYTHON, str(RUNNER), "--status"], capture_output=True, text=True, timeout=5, cwd=str(HERE))
        if r.returncode == 0 and r.stdout.strip():
            return json.loads(r.stdout.strip())
    except Exception:
        pass
    return {"state": "disconnected", "label": "FX30 desconectada", "msc": [], "service": []}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        return

    def _json(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        p = urlparse(self.path).path
        if p in ("/", "/index.html"):
            data = (UI_DIR / "index.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if p == "/api/status":
            self._json(get_usb_status())
            return
        if p == "/api/job":
            with LOCK:
                snap = dict(JOB)
                snap["lines"] = list(JOB["lines"][-400:])
            self._json(snap)
            return
        self.send_error(404)

    def do_POST(self):
        p = urlparse(self.path).path
        ln = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(ln) if ln > 0 else b"{}"
        try:
            payload = json.loads(raw.decode("utf-8"))
        except Exception:
            payload = {}

        if p == "/api/run":
            action = str(payload.get("action") or "")
            if action != "selftest" and action not in ALL_MODES:
                self._json({"ok": False, "error": "Invalid action"}, 400)
                return
            ok = run_job(action)
            self._json({"ok": ok})
            return
        if p == "/api/make-bmp":
            ok, msg = make_bmp_interactive()
            with LOCK:
                JOB["lines"].append(f"[SPLASH] {msg}")
            self._json({"ok": ok, "msg": msg})
            return
        if p == "/api/open-out":
            OUT_DIR.mkdir(parents=True, exist_ok=True)
            subprocess.Popen(["open", str(OUT_DIR)])
            self._json({"ok": True})
            return
        self.send_error(404)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18432)
    a = ap.parse_args()
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), Handler)
    print(f"READY http://127.0.0.1:{a.port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
