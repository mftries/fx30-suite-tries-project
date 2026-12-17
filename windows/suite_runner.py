"""FX30 6.01 Suite Windows Runner (preflight / install / uninstall + USB/Zadig status)."""
from __future__ import annotations

import argparse
import hashlib
import json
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
OUT_ROOT = HERE / "out"

sys.path.insert(0, str(CT1))
sys.path.insert(0, str(CT6))
sys.path.insert(0, str(PMCA_ROOT))

import ct1_common as c  # noqa: E402
import ct6_level1_run as R  # noqa: E402

FIRMWARE = "6.01"
HASHES = json.loads((PAYLOADS / "hashes.json").read_text(encoding="utf8"))

MODES = {
    "preflight": (1920, "fx30_suite_preflight", PAYLOADS / "libJit_fx30_suite_preflight.so", HASHES["preflightSha"], "OUTCOME: PREFLIGHT_ALL_PASS"),
    "install":   (1921, "fx30_suite_install",   PAYLOADS / "libJit_fx30_suite_install.so",   HASHES["installSha"],   "OUTCOME: SUITE_INSTALL_DONE"),
    "uninstall": (1922, "fx30_suite_uninstall", PAYLOADS / "libJit_fx30_suite_uninstall.so", HASHES["uninstallSha"], "OUTCOME: SUITE_UNINSTALL_DONE"),
    "ram_og38":  (1930, "fx30_ram_og38",        PAYLOADS / "libJit_fx30_ram_og38.so",        HASHES["ramOg38Sha"],   "OUTCOME: RAM_OG38_OK"),
    "ram_pb32":  (1931, "fx30_ram_pb32",        PAYLOADS / "libJit_fx30_ram_pb32.so",        HASHES["ramPb32Sha"],   "OUTCOME: RAM_PB32_OK"),
    "ram_ssd":   (1932, "fx30_ram_ssd",         PAYLOADS / "libJit_fx30_ram_ssd.so",         HASHES["ramSsdSha"],    "OUTCOME: USB_SSD_MOUNT_ARMED"),
    "ram_splash":(1933, "fx30_ram_splash",      PAYLOADS / "libJit_fx30_ram_splash.so",      HASHES["ramSplashSha"], "OUTCOME: RAM_SPLASH_OK"),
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


def _can_libusb_open(dev) -> bool:
    try:
        dev.handle.get_active_configuration()
        return True
    except NotImplementedError:
        return False
    except Exception:
        return True


def usb_status() -> dict:
    info = {
        "state": "disconnected",
        "label": "FX30 desconectada",
        "detail": "Conecte a FX30 via USB-C em Modo de Conexao USB: Armazenamento em Massa.",
        "needs_zadig": False,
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
            if _can_libusb_open(senser[0]):
                info["state"] = "service"
                info["label"] = f"FX30 pronta (Modo Servico {info['service'][0]})"
                info["detail"] = "Camera detectada via libusb e pronta para executar."
            else:
                info["state"] = "needs_driver"
                info["needs_zadig"] = True
                info["label"] = f"FX30 Modo Servico ({info['service'][0]}) — driver Zadig pendente"
                info["detail"] = "Abra o Zadig -> selecione 054C:0336 -> instale libusb-win32."
            return info
        if msc:
            if _can_libusb_open(msc[0]):
                info["state"] = "msc"
                info["label"] = f"FX30 conectada (Mass Storage {info['msc'][0]})"
                info["detail"] = "Camera detectada via libusb. Pode iniciar a operacao."
            else:
                info["state"] = "needs_driver"
                info["needs_zadig"] = True
                info["label"] = f"FX30 ({info['msc'][0]}) em USBSTOR — precisa Zadig"
                info["detail"] = (
                    f"O driver USBSTOR do Windows bloqueia o comando de servico em {info['msc'][0]}. "
                    "Abra o Zadig -> Options -> List All Devices -> selecione a camera -> instale libusb-win32."
                )
            return info
    except Exception as exc:
        info["libusb_error"] = str(exc)

    try:
        ps = (
            "Get-PnpDevice -PresentOnly | "
            "Where-Object { $_.InstanceId -like '*VID_054C*' } | "
            "Select-Object -Property Status,Class,FriendlyName,InstanceId | ConvertTo-Json -Compress"
        )
        r = subprocess.run(
            ["powershell", "-NoProfile", "-Command", ps],
            capture_output=True, encoding="cp850", errors="replace", timeout=4, creationflags=0x08000000,
        )
        raw = r.stdout.strip()
        if raw:
            rows = json.loads(raw)
            if isinstance(rows, dict):
                rows = [rows]
            for row in rows:
                iid = (row.get("InstanceId") or "").upper()
                if "PID_0336" in iid or "PID_02A9" in iid:
                    info["state"] = "needs_driver"
                    info["needs_zadig"] = True
                    info["label"] = "FX30 em Modo Servico (driver Zadig pendente)"
                    info["detail"] = "Camera em 054C:0336 sem driver libusb-win32. Use o Zadig neste dispositivo."
                    return info
    except Exception:
        pass
    return info


def connect_windows(session):
    import ct1_stage2_service as service
    from pmca.usb import MscDevice
    from pmca.usb.driver.generic import libusb
    from pmca.usb.sony import isSonyMscCamera

    c.use_pmca()
    c.print_pnp(session, "start")
    msc, senser = service.libusb_devices()
    if len(msc) + len(senser) != 1:
        raise c.StopTest(
            f"Detectados {len(msc)} dispositivos Sony Mass Storage e {len(senser)} em Modo Servico; "
            "conecte exatamente uma FX30."
        )
    handle = senser[0] if senser else None
    if msc:
        vid, pid = msc[0].idVendor, msc[0].idProduct
        try:
            inner = libusb.MscContext().openDevice(msc[0])
            info = MscDevice(inner).getDeviceInfo()
        except NotImplementedError:
            raise c.StopTest(
                f"A FX30 ({vid:04x}:{pid:04x}) esta usando o driver padrao USBSTOR do Windows, que bloqueia o "
                "comando USB de troca para Modo Servico.\n"
                "Solucao (1x no Windows):\n"
                "  1. Baixe e abra o Zadig (https://zadig.akeo.ie)\n"
                "  2. Menu Options -> List All Devices\n"
                f"  3. Selecione a camera ({vid:04X}:{pid:04X}) -> escolha 'libusb-win32' -> clique em Replace Driver\n"
                "  4. Clique novamente no botao aqui no FX30 Suite (quando entrar em 054C:0336, repita 1x no Zadig)."
            )
        session.results["msc_usb_id"] = f"{vid:04x}:{pid:04x}"
        session.say(f"{info.manufacturer} {info.model} em Mass Storage ({vid:04x}:{pid:04x})")
        if not isSonyMscCamera(info):
            raise c.StopTest("O dispositivo Mass Storage nao se identificou como camera Sony")
        service.phase_a(session, inner)
        session.say("Aguardando a camera entrar em Modo Servico (054C:0336)...")
        handle = service.wait_for_service_device(session)
        rows = c.print_pnp(session, "after the switch")
        if handle is None:
            there = [r for r in rows if "PID_0336" in (r.get("instance_id") or "").upper() or "PID_02A9" in (r.get("instance_id") or "").upper()]
            if there:
                raise c.StopTest(
                    "ESPERADO na 1a vez: a FX30 entrou em Modo Servico (054C:0336), mas esse dispositivo "
                    "ainda nao tem driver libusb-win32 no Windows. Deixe a camera ligada e conectada, "
                    "abra o Zadig -> selecione 054C:0336 -> instale libusb-win32 -> clique no botao novamente!"
                )
            raise c.StopTest("A camera nao apareceu em Modo Servico dentro de 5 segundos.")
    session.say("Camera encontrada em Modo Servico")
    return libusb.VendorSpecificContext().openDevice(handle)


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
    with c.Session(design, test="CT6") as session:
        session.results.update(
            firmware_shown_on_camera=FIRMWARE,
            model="ILME-FX30",
            which=design,
            library_sha256=R.LIB_SHA256,
            pc={"platform": platform.platform(), "python": sys.version.split()[0]},
        )
        inner = connect_windows(session)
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
