#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Control IDs ---- */
#define ID_BTN_PREFLIGHT  101
#define ID_BTN_INSTALL    102
#define ID_BTN_UNINSTALL  103
#define ID_BTN_SELFTEST   104
#define ID_BTN_DRIVER     110
#define ID_BTN_REVERTDRV  114
#define ID_TAB_PERM       111
#define ID_TAB_RAM        112
#define ID_BTN_PT         105
#define ID_BTN_EN         106
#define ID_BTN_COPY       107
#define ID_BTN_OPENOUT    108
#define ID_BTN_MAKEBMP    113
#define ID_EDIT_LOG       109

#define WM_APP_LOGLINE    (WM_APP + 1)
#define WM_APP_JOBDONE    (WM_APP + 2)
#define WM_APP_USBSTATUS  (WM_APP + 3)

#define TIMER_INTRO       1
#define TIMER_USB         2

/* ---- Colors (R36S dark cinema theme) ---- */
#define RGB_BG            RGB(10, 14, 20)
#define RGB_HDR           RGB(15, 23, 42)
#define RGB_PANEL         RGB(17, 24, 34)
#define RGB_PANEL2        RGB(22, 31, 44)
#define RGB_BORDER        RGB(35, 48, 68)
#define RGB_TEXT          RGB(230, 237, 243)
#define RGB_MUTED         RGB(139, 155, 180)
#define RGB_ACCENT        RGB(56, 189, 248)
#define RGB_GREEN         RGB(34, 197, 94)
#define RGB_AMBER         RGB(245, 158, 11)
#define RGB_RED           RGB(239, 68, 68)
#define RGB_SLATE         RGB(100, 116, 139)
#define RGB_LOGBG         RGB(7, 10, 15)

/* ---- App state ---- */
static HWND g_hwnd = NULL;
static HWND g_logEdit = NULL;
static HWND g_btns[13];
static HFONT g_fTitle, g_fSub, g_fBtn, g_fSmall, g_fMono, g_fIntro, g_fTag;
static HBRUSH g_brBg, g_brLog;

static int g_lang = 0; /* 0 = PT, 1 = EN */
static int g_tab  = 0; /* 0 = Permanent Suite, 1 = RAM-Only */
static int g_intro = 1;
static int g_introTick = 0;
static volatile LONG g_busy = 0;
static int g_usbState = 0; /* 0=off, 1=ok, 2=warn */
static wchar_t g_usbText[160] = L"Verificando USB...";
static wchar_t g_usbHint[320] = L"";
static wchar_t g_statusLine[160] = L"Pronto";
static wchar_t g_workDir[MAX_PATH] = L"";

/* ---- Strings (PT / EN) ---- */
typedef struct {
    const wchar_t *appTitle, *appSub, *tabPerm, *tabRam, *scHdr;
    const wchar_t *b1t, *b1tag, *b1d;
    const wchar_t *b2t, *b2tag, *b2d;
    const wchar_t *b3t, *b3tag, *b3d;
    const wchar_t *r1t, *r1tag, *r1d;
    const wchar_t *r2t, *r2tag, *r2d;
    const wchar_t *r3t, *r3tag, *r3d;
    const wchar_t *r4t, *r4tag, *r4d;
    const wchar_t *b4t, *b4tag, *b4d;
    const wchar_t *b5t, *b5tag, *b5d;
    const wchar_t *b6t, *b6tag, *b6d;
    const wchar_t *sc1k, *sc1v, *sc2k, *sc2v, *sc3k, *sc3v, *sc4k, *sc4v;
    const wchar_t *btnCopy, *btnOut, *btnBmp, *footLeft, *ready, *running, *doneOk, *doneErr;
    const wchar_t *confirmInst, *confirmUninst, *welcome;
    const wchar_t *usbOff, *usbMsc, *usbSvc, *usbDrv, *usbDrvHint;
} LangPack;

static const LangPack g_LP[2] = {
    {
        L"Su\x00EDte Permanente \x00B7 Windows",
        L"Open Gate 3:2 3.8K + Playback 3:2 (P29) + SSD USB-C Slot 2",
        L"Su\x00EDte Permanente",
        L"Modo RAM (Sem Instalar)",
        L"ATALHOS ATIVOS NA FX30 AP\x00D3S INSTALAR",
        L"1. Pr\x00E9-voo / Atualizar Su\x00EDte", L"ZERO /usr",
        L"Atualiza /setting/fx30_suited, valida 6/6 (P29) e l\x00EA fx30_boot.log.",
        L"2. Instalar Su\x00EDte Permanente", L"503 B in-place",
        L"Grava /setting/fx30_suited + 1 linha em startBTCore.sh. Bateria > 70%.",
        L"3. Desinstalar (Voltar de F\x00E1brica)", L"REVERS\x00CDVEL",
        L"Restaura os 503 B originais de startBTCore.sh e remove fx30_suited.",
        L"1. Open Gate 3:2 3.8K (RAM)", L"100% RAM",
        L"Aplica Open Gate 3840x2560 s\x00F3 em RAM (zero flash; reiniciar desfaz).",
        L"2. Playback 3:2 P29 (RAM)", L"100% RAM",
        L"Aplica decodificador 3:2 da A7 IV s\x00F3 em RAM (zero flash; reiniciar desfaz).",
        L"3. SSD USB-C Slot 2 (RAM)", L"100% RAM",
        L"Arma USB-C 3.0 Host + Slot 2 (/dev/sda) s\x00F3 em RAM (zero flash).",
        L"4. Boot Splash (RAM \x00B7 Experimental)", L"N\x00C3O RECOM.",
        L"EXPERIMENTAL \x2014 n\x00E3o recomendado usar. Exibe OPENGATE_BOOT.BMP do SD ou logo TRIES.",
        L"4. Simula\x00E7\x00E3o CT6 (15/15)", L"7 M\x00D3DULOS",
        L"Testa todas as 15 travas CT6 nos 7 m\x00F3dulos (Permanente + RAM).",
        L"5. Instalar Driver USB", L"ZADIG",
        L"Abre embutido em libusb-win32 (054C:0E0E / 0336).",
        L"Restaurar USB (SD)", L"USBSTOR",
        L"Remove Zadig e volta a ler o SD no Windows Explorer.",
        L"Focus Mag (5) >= 1,2 s", L"Open Gate 3:2 ON <-> 16:9 OFF",
        L"Bot\x00E3o do Meio (OK) >= 1,0 s", L"Atualiza tela (REFRESH LIVE VIEW)",
        L"Lixeira (4) >= 1,5 s", L"SSD USB-C Slot 2 ON <-> OFF (SD)",
        L"Playback 3:2 (P29)", L"Sempre ativo p/ clipes 3840x2560",
        L"Copiar log", L"Pasta out/", L"Criar BMP",
        L"CT6 \x00B7 15/15 travas",
        L"Pronto \x00B7 Aguardando comando",
        L"Executando...", L"Conclu\x00EDdo com sucesso", L"Finalizado com erro",
        L"Instalar Su\x00EDte Permanente na FX30 6.01?\n\nConfirme bateria > 70% e n\x00E3o desconecte o cabo USB.",
        L"Desinstalar a Su\x00EDte Permanente e restaurar startBTCore.sh de f\x00E1brica?",
        L"TRIES PROJECT \x00B7 FX30 6.01 Su\x00EDte Permanente (Execut\x00E1vel \x00DAnico Nativo)\r\n"
        L"\x2022 Conecte a FX30 via USB-C em Modo de Conex\x00E3o USB: Armazenamento em Massa.\r\n"
        L"\x2022 Emerg\x00EAncia no SD: FX30_SUITE.OFF (desativa tudo) ou FX30_OG.OFF (pula Open Gate).\r\n"
        L"\x2022 Dica: rode '4. Simula\x00E7\x00E3o CT6' para validar os 3 m\x00F3dulos sem plugar a c\x00E2mera.\r\n",
        L"FX30 desconectada", L"FX30 conectada (Mass Storage)", L"FX30 pronta (Modo Servi\x00E7o)",
        L"FX30 detectada (precisa driver libusb-win32)",
        L"Driver USBSTOR do Windows bloqueia o comando EP0. No Zadig: Options -> List All Devices -> selecione a FX30 -> libusb-win32 -> Replace Driver."
    },
    {
        L"Permanent Suite \x00B7 Windows",
        L"3:2 3.8K Open Gate + 3:2 Playback (P29) + USB-C SSD Slot 2",
        L"Permanent Suite",
        L"RAM-Only (No Install)",
        L"ACTIVE FX30 SHORTCUTS AFTER INSTALL",
        L"1. Pre-flight / Update Suite", L"ZERO /usr",
        L"Updates /setting/fx30_suited, checks 6/6 (P29) and reads fx30_boot.log.",
        L"2. Install Permanent Suite", L"503 B in-place",
        L"Writes /setting/fx30_suited + 1 line in startBTCore.sh. Battery > 70%.",
        L"3. Uninstall (Factory Stock)", L"REVERSIBLE",
        L"Restores exact 503 B factory startBTCore.sh and removes fx30_suited.",
        L"1. Open Gate 3:2 3.8K (RAM)", L"100% RAM",
        L"Applies 3840x2560 Open Gate in RAM only (zero flash; reboot restores).",
        L"2. 3:2 Playback P29 (RAM)", L"100% RAM",
        L"Applies A7 IV 3:2 decoder in RAM only (zero flash; reboot restores).",
        L"3. USB-C SSD Slot 2 (RAM)", L"100% RAM",
        L"Arms USB-C 3.0 Host + Slot 2 (/dev/sda) in RAM only (zero flash).",
        L"4. Boot Splash (RAM \x00B7 Experimental)", L"NOT RECOMM.",
        L"EXPERIMENTAL \x2014 not recommended for use. Shows SD OPENGATE_BOOT.BMP or TRIES logo.",
        L"4. CT6 Simulation (15/15)", L"7 MODULES",
        L"Runs all 15/15 CT6 safety checks locally on all 7 modules (Perm + RAM).",
        L"5. Install USB Driver", L"ZADIG",
        L"Opens built-in tool pre-set to libusb-win32.",
        L"Restore USB (SD)", L"USBSTOR",
        L"Reverts Zadig so SD card shows in Explorer again.",
        L"Focus Mag (5) >= 1.2 s", L"Toggle Open Gate 3:2 ON <-> 16:9 OFF",
        L"Center Button (OK) >= 1.0 s", L"Refresh Live View instantly",
        L"Trash (4) >= 1.5 s", L"Toggle USB-C SSD Slot 2 ON <-> OFF",
        L"3:2 Playback (P29)", L"Always active for 3840x2560 clips",
        L"Copy log", L"Open out/", L"Make BMP",
        L"CT6 \x00B7 15/15 guards",
        L"Ready \x00B7 Waiting for command",
        L"Running...", L"Completed successfully", L"Finished with error",
        L"Install Permanent Suite on FX30 6.01?\n\nEnsure battery > 70% and do not unplug USB.",
        L"Uninstall Permanent Suite and restore factory stock startBTCore.sh?",
        L"TRIES PROJECT \x00B7 FX30 6.01 Permanent Suite (Single Native Executable)\r\n"
        L"\x2022 Connect FX30 via USB-C in USB Connection Mode: Mass Storage.\r\n"
        L"\x2022 SD emergency overrides: FX30_SUITE.OFF (disable all) or FX30_OG.OFF (skip Open Gate).\r\n"
        L"\x2022 Tip: run '4. CT6 Simulation' anytime to verify all 3 modules offline.\r\n",
        L"FX30 disconnected", L"FX30 connected (Mass Storage)", L"FX30 ready (Service Mode)",
        L"FX30 detected (needs libusb-win32 driver)",
        L"Windows USBSTOR blocks EP0 service request. In Zadig: Options -> List All Devices -> select FX30 -> libusb-win32 -> Replace Driver."
    }
};

/* ---- Self-extracting overlay: footer "FX30SFX1" + uint64 zip_offset + uint64 zip_size + uint32 tag ---- */
#pragma pack(push, 1)
typedef struct {
    char magic[8];
    uint64_t offset;
    uint64_t size;
    uint32_t ver_tag;
} SfxFooter;
#pragma pack(pop)

static int file_exists_w(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static int prepare_runtime_dir(void) {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);

    /* Check if running next to unpacked suite_runner.py (dev mode) */
    wchar_t exeDir[MAX_PATH];
    wcscpy(exeDir, exePath);
    wchar_t *sl = wcsrchr(exeDir, L'\\');
    if (sl) *sl = L'\0';

    /* Inspect SFX footer at end of own EXE */
    HANDLE hExe = CreateFileW(exePath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (hExe != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER fsz;
        if (GetFileSizeEx(hExe, &fsz) && fsz.QuadPart > (LONGLONG)sizeof(SfxFooter)) {
            LARGE_INTEGER pos;
            pos.QuadPart = fsz.QuadPart - (LONGLONG)sizeof(SfxFooter);
            SetFilePointerEx(hExe, pos, NULL, FILE_BEGIN);
            SfxFooter ft;
            DWORD rd = 0;
            if (ReadFile(hExe, &ft, sizeof(ft), &rd, NULL) && rd == sizeof(ft) && memcmp(ft.magic, "FX30SFX1", 8) == 0) {
                wchar_t appData[MAX_PATH];
                if (GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH) == 0) wcscpy(appData, exeDir);
                _snwprintf(g_workDir, MAX_PATH, L"%ls\\TRIES_FX30_Suite", appData);
                CreateDirectoryW(g_workDir, NULL);
                _snwprintf(g_workDir, MAX_PATH, L"%ls\\TRIES_FX30_Suite\\v_%08x", appData, ft.ver_tag);

                wchar_t marker[MAX_PATH];
                _snwprintf(marker, MAX_PATH, L"%ls\\suite_runner.py", g_workDir);
                if (!file_exists_w(marker)) {
                    CreateDirectoryW(g_workDir, NULL);
                    wchar_t zipPath[MAX_PATH];
                    _snwprintf(zipPath, MAX_PATH, L"%ls\\payload.zip", g_workDir);
                    HANDLE hZip = CreateFileW(zipPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                    if (hZip != INVALID_HANDLE_VALUE) {
                        pos.QuadPart = (LONGLONG)ft.offset;
                        SetFilePointerEx(hExe, pos, NULL, FILE_BEGIN);
                        uint8_t *buf = (uint8_t *)malloc(65536);
                        uint64_t left = ft.size;
                        while (left > 0 && buf) {
                            DWORD chunk = (left > 65536) ? 65536 : (DWORD)left;
                            DWORD got = 0, wr = 0;
                            if (!ReadFile(hExe, buf, chunk, &got, NULL) || got == 0) break;
                            WriteFile(hZip, buf, got, &wr, NULL);
                            left -= got;
                        }
                        free(buf);
                        CloseHandle(hZip);

                        wchar_t cmd[1024];
                        _snwprintf(cmd, 1024, L"\"C:\\Windows\\System32\\tar.exe\" -xf \"%ls\" -C \"%ls\"", zipPath, g_workDir);
                        STARTUPINFOW si; PROCESS_INFORMATION pi;
                        memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
                        si.cb = sizeof(si);
                        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_workDir, &si, &pi)) {
                            WaitForSingleObject(pi.hProcess, 60000);
                            CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
                        }
                        DeleteFileW(zipPath);
                    }
                }
                CloseHandle(hExe);
                return file_exists_w(marker);
            }
        }
        CloseHandle(hExe);
    }

    /* Fallback: local directory */
    wcscpy(g_workDir, exeDir);
    wchar_t probe[MAX_PATH];
    _snwprintf(probe, MAX_PATH, L"%ls\\suite_runner.py", g_workDir);
    return file_exists_w(probe);
}

/* ---- Log helper ---- */
static void log_append_w(const wchar_t *text) {
    if (!g_logEdit || !text) return;
    int len = GetWindowTextLengthW(g_logEdit);
    SendMessageW(g_logEdit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(g_logEdit, EM_REPLACESEL, FALSE, (LPARAM)text);
    SendMessageW(g_logEdit, EM_SCROLLCARET, 0, 0);
}

static wchar_t *utf8_to_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

/* ---- Background worker: run suite_runner.py via anonymous pipe (ZERO server!) ---- */
static void run_cmd_stream(const wchar_t *cmdLine, DWORD *outExit) {
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    HANDLE hRd = NULL, hWr = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, 0)) { *outExit = 1; return; }
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWr;
    si.hStdError = hWr;
    si.wShowWindow = SW_HIDE;

    wchar_t mutCmd[1200];
    wcsncpy(mutCmd, cmdLine, 1199);
    mutCmd[1199] = L'\0';

    if (!CreateProcessW(NULL, mutCmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_workDir, &si, &pi)) {
        CloseHandle(hRd); CloseHandle(hWr);
        *outExit = 1;
        return;
    }
    CloseHandle(hWr);

    char buf[1024];
    DWORD got = 0;
    while (ReadFile(hRd, buf, sizeof(buf) - 1, &got, NULL) && got > 0) {
        buf[got] = '\0';
        /* Convert bare \n to \r\n for Win32 EDIT */
        char *crlf = (char *)malloc(got * 2 + 2);
        if (crlf) {
            DWORD j = 0;
            for (DWORD i = 0; i < got; i++) {
                if (buf[i] == '\n' && (i == 0 || buf[i - 1] != '\r')) crlf[j++] = '\r';
                crlf[j++] = buf[i];
            }
            crlf[j] = '\0';
            wchar_t *w = utf8_to_wide(crlf);
            free(crlf);
            if (w) PostMessageW(g_hwnd, WM_APP_LOGLINE, 0, (LPARAM)w);
        }
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRd);
    *outExit = rc;
}

static DWORD WINAPI job_thread(LPVOID param) {
    int packed = (int)(intptr_t)param;
    int action = packed & 0xFFFF;
    int tab = (packed >> 16) & 0xFF;
    DWORD rc = 0;
    wchar_t cmd[1200];
    if (tab == 0 && action == ID_BTN_SELFTEST) {
        const wchar_t *modes[7] = { L"preflight", L"install", L"uninstall", L"ram_og38", L"ram_pb32", L"ram_ssd", L"ram_splash" };
        for (int i = 0; i < 7; i++) {
            _snwprintf(cmd, 1200, L"\"%ls\\runtime\\python.exe\" -u \"%ls\\suite_runner.py\" --mode %ls --selftest",
                       g_workDir, g_workDir, modes[i]);
            run_cmd_stream(cmd, &rc);
            if (rc != 0) break;
        }
    } else {
        const wchar_t *m = L"preflight";
        if (tab == 1) {
            m = (action == ID_BTN_PREFLIGHT) ? L"ram_og38"
              : (action == ID_BTN_INSTALL)   ? L"ram_pb32"
              : (action == ID_BTN_UNINSTALL) ? L"ram_ssd" : L"ram_splash";
        } else {
            m = (action == ID_BTN_PREFLIGHT) ? L"preflight"
              : (action == ID_BTN_INSTALL)   ? L"install" : L"uninstall";
        }
        _snwprintf(cmd, 1200, L"\"%ls\\runtime\\python.exe\" -u \"%ls\\suite_runner.py\" --mode %ls --go",
                   g_workDir, g_workDir, m);
        run_cmd_stream(cmd, &rc);
    }
    PostMessageW(g_hwnd, WM_APP_JOBDONE, (WPARAM)rc, 0);
    return 0;
}

/* ---- Background USB status poller ---- */
static volatile LONG g_usbPolling = 0;
static DWORD WINAPI usb_poll_thread(LPVOID param) {
    (void)param;
    if (InterlockedCompareExchange(&g_usbPolling, 1, 0) != 0) return 0;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hRd = NULL, hWr = NULL;
    if (CreatePipe(&hRd, &hWr, &sa, 0)) {
        SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si; PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof(si)); memset(&pi, 0, sizeof(pi));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.hStdOutput = hWr; si.hStdError = hWr; si.wShowWindow = SW_HIDE;
        wchar_t cmd[1200];
        _snwprintf(cmd, 1200, L"\"%ls\\runtime\\python.exe\" \"%ls\\suite_runner.py\" --status", g_workDir, g_workDir);
        if (CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_workDir, &si, &pi)) {
            CloseHandle(hWr);
            char out[1024]; DWORD tot = 0, got = 0;
            while (tot < sizeof(out) - 1 && ReadFile(hRd, out + tot, sizeof(out) - 1 - tot, &got, NULL) && got > 0) tot += got;
            out[tot] = '\0';
            WaitForSingleObject(pi.hProcess, 4000);
            CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
            int st = 0;
            if (strstr(out, "\"state\": \"service\"")) st = 3;
            else if (strstr(out, "\"state\": \"msc\"")) st = 1;
            else if (strstr(out, "\"state\": \"needs_driver\"")) st = 2;
            PostMessageW(g_hwnd, WM_APP_USBSTATUS, (WPARAM)st, 0);
        } else {
            CloseHandle(hWr);
        }
        CloseHandle(hRd);
    }
    InterlockedExchange(&g_usbPolling, 0);
    return 0;
}

static void refresh_usb_labels(int st) {
    const LangPack *L = &g_LP[g_lang];
    g_usbState = (st == 1 || st == 3) ? 1 : (st == 2 ? 2 : 0);
    if (st == 3) wcscpy(g_usbText, L->usbSvc);
    else if (st == 1) wcscpy(g_usbText, L->usbMsc);
    else if (st == 2) wcscpy(g_usbText, L->usbDrv);
    else wcscpy(g_usbText, L->usbOff);
    wcscpy(g_usbHint, (st == 2) ? L->usbDrvHint : L"");
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void set_controls_visible(int vis) {
    int cmd = vis ? SW_SHOW : SW_HIDE;
    for (int i = 0; i < 13; i++) if (g_btns[i]) ShowWindow(g_btns[i], cmd);
    if (g_logEdit) ShowWindow(g_logEdit, cmd);
}

static void set_buttons_enabled(int en) {
    for (int i = 0; i < 4; i++) if (g_btns[i]) EnableWindow(g_btns[i], en);
}

static void apply_lang(int lang) {
    g_lang = lang ? 1 : 0;
    const LangPack *L = &g_LP[g_lang];
    if (!g_busy) wcscpy(g_statusLine, L->ready);
    if (GetWindowTextLengthW(g_logEdit) == 0 || !g_busy) {
        if (wcsstr(g_statusLine, L->ready) != NULL) SetWindowTextW(g_logEdit, L->welcome);
    }
    refresh_usb_labels(g_usbState == 1 ? 1 : (g_usbState == 2 ? 2 : 0));
    InvalidateRect(g_hwnd, NULL, TRUE);
    for (int i = 0; i < 13; i++) if (g_btns[i]) InvalidateRect(g_btns[i], NULL, TRUE);
}

/* ---- Owner-drawn R36S buttons ---- */
static void draw_round_rect(HDC dc, RECT r, int rad, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void draw_button(const DRAWITEMSTRUCT *dis) {
    HDC dc = dis->hDC;
    RECT r = dis->rcItem;
    int id = (int)dis->CtlID;
    int pressed = (dis->itemState & ODS_SELECTED) != 0;
    int disabled = (dis->itemState & ODS_DISABLED) != 0;
    const LangPack *L = &g_LP[g_lang];

    SetBkMode(dc, TRANSPARENT);

    if (id == ID_BTN_PT || id == ID_BTN_EN || id == ID_BTN_COPY || id == ID_BTN_OPENOUT || id == ID_BTN_MAKEBMP || id == ID_TAB_PERM || id == ID_TAB_RAM) {
        int active = (id == ID_BTN_PT && g_lang == 0) || (id == ID_BTN_EN && g_lang == 1)
                  || (id == ID_TAB_PERM && g_tab == 0) || (id == ID_TAB_RAM && g_tab == 1);
        COLORREF bg = active ? (id == ID_TAB_RAM ? RGB(16, 62, 46) : RGB(30, 58, 95))
                             : (id == ID_BTN_MAKEBMP ? RGB(45, 28, 72) : (pressed ? RGB(30, 41, 59) : RGB_PANEL2));
        COLORREF bd = active ? (id == ID_TAB_RAM ? RGB_GREEN : RGB_ACCENT)
                             : (id == ID_BTN_MAKEBMP ? RGB(168, 85, 247) : RGB_BORDER);
        draw_round_rect(dc, r, 8, bg, bd);
        SelectObject(dc, g_fTag);
        SetTextColor(dc, (active || id == ID_BTN_MAKEBMP) ? RGB(238, 242, 255) : RGB_MUTED);
        const wchar_t *txt = (id == ID_BTN_PT) ? L"PT" : (id == ID_BTN_EN) ? L"EN"
                           : (id == ID_TAB_PERM) ? L->tabPerm : (id == ID_TAB_RAM) ? L->tabRam
                           : (id == ID_BTN_MAKEBMP) ? L->btnBmp
                           : (id == ID_BTN_COPY) ? L->btnCopy : L->btnOut;
        DrawTextW(dc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    COLORREF stripe = RGB_ACCENT;
    const wchar_t *title = L"", *tag = L"", *desc = L"";
    if (g_tab == 1) {
        if (id == ID_BTN_PREFLIGHT)      { stripe = RGB_GREEN;  title = L->r1t; tag = L->r1tag; desc = L->r1d; }
        else if (id == ID_BTN_INSTALL)   { stripe = RGB_ACCENT; title = L->r2t; tag = L->r2tag; desc = L->r2d; }
        else if (id == ID_BTN_UNINSTALL) { stripe = RGB_AMBER;  title = L->r3t; tag = L->r3tag; desc = L->r3d; }
        else if (id == ID_BTN_SELFTEST)  { stripe = RGB(168, 85, 247); title = L->r4t; tag = L->r4tag; desc = L->r4d; }
        else if (id == ID_BTN_DRIVER)    { stripe = RGB_ACCENT; title = L->b5t; tag = L->b5tag; desc = L->b5d; }
        else if (id == ID_BTN_REVERTDRV) { stripe = RGB_GREEN;  title = L->b6t; tag = L->b6tag; desc = L->b6d; }
    } else {
        if (id == ID_BTN_PREFLIGHT)      { stripe = RGB_GREEN;  title = L->b1t; tag = L->b1tag; desc = L->b1d; }
        else if (id == ID_BTN_INSTALL)   { stripe = RGB_AMBER;  title = L->b2t; tag = L->b2tag; desc = L->b2d; }
        else if (id == ID_BTN_UNINSTALL) { stripe = RGB_RED;    title = L->b3t; tag = L->b3tag; desc = L->b3d; }
        else if (id == ID_BTN_SELFTEST)  { stripe = RGB_SLATE;  title = L->b4t; tag = L->b4tag; desc = L->b4d; }
        else if (id == ID_BTN_DRIVER)    { stripe = RGB_ACCENT; title = L->b5t; tag = L->b5tag; desc = L->b5d; }
        else if (id == ID_BTN_REVERTDRV) { stripe = RGB_GREEN;  title = L->b6t; tag = L->b6tag; desc = L->b6d; }
    }

    draw_round_rect(dc, r, 10, pressed ? RGB_PANEL2 : RGB_PANEL, disabled ? RGB(25, 32, 44) : RGB_BORDER);
    RECT bar = { r.left + 1, r.top + 6, r.left + 6, r.bottom - 6 };
    HBRUSH sb = CreateSolidBrush(disabled ? RGB(60, 70, 85) : stripe);
    FillRect(dc, &bar, sb);
    DeleteObject(sb);

    int compact = (r.right - r.left < 220);
    RECT rt = { r.left + 14, r.top + 9, compact ? (r.right - 8) : (r.right - 98), r.top + 30 };
    SelectObject(dc, compact ? g_fTag : g_fBtn);
    SetTextColor(dc, disabled ? RGB_MUTED : RGB_TEXT);
    DrawTextW(dc, title, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (!compact) {
        RECT rtag = { r.right - 96, r.top + 11, r.right - 10, r.top + 30 };
        draw_round_rect(dc, rtag, 6, RGB_PANEL2, RGB_BORDER);
        SelectObject(dc, g_fTag);
        SetTextColor(dc, RGB_MUTED);
        DrawTextW(dc, tag, -1, &rtag, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    RECT rd = { r.left + 14, r.top + 32, r.right - 10, r.bottom - 6 };
    SelectObject(dc, g_fSmall);
    SetTextColor(dc, RGB_MUTED);
    DrawTextW(dc, desc, -1, &rd, DT_LEFT | DT_WORDBREAK);
}

/* ---- Main window paint (Intro TRIES PROJECT or Main R36S layout) ---- */
static void paint_window(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);

    if (g_intro) {
        HBRUSH bg = CreateSolidBrush(RGB(7, 10, 15));
        FillRect(dc, &cr, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);

        int cx = (cr.right - cr.left) / 2, cy = (cr.bottom - cr.top) / 2 - 24;
        HPEN pen = CreatePen(PS_SOLID, 2, RGB_ACCENT);
        HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Ellipse(dc, cx - 36, cy - 92, cx + 36, cy - 20);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);

        RECT rfx = { cx - 36, cy - 92, cx + 36, cy - 20 };
        SelectObject(dc, g_fBtn); SetTextColor(dc, RGB_ACCENT);
        DrawTextW(dc, L"FX30", -1, &rfx, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        RECT rsig = { 0, cy, cr.right, cy + 44 };
        SelectObject(dc, g_fIntro); SetTextColor(dc, RGB_TEXT);
        DrawTextW(dc, L"T R I E S   P R O J E C T", -1, &rsig, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        RECT rsub = { 0, cy + 48, cr.right, cy + 72 };
        SelectObject(dc, g_fSmall); SetTextColor(dc, RGB_MUTED);
        DrawTextW(dc, L"FX30 6.01  \x00B7  PERMANENT SUITE", -1, &rsub, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        int bw = 220, fill = (g_introTick * bw) / 36;
        if (fill > bw) fill = bw;
        RECT rbarBg = { cx - bw / 2, cy + 86, cx + bw / 2, cy + 90 };
        RECT rbarFg = { cx - bw / 2, cy + 86, cx - bw / 2 + fill, cy + 90 };
        HBRUSH b1 = CreateSolidBrush(RGB_PANEL2), b2 = CreateSolidBrush(RGB_ACCENT);
        FillRect(dc, &rbarBg, b1); FillRect(dc, &rbarFg, b2);
        DeleteObject(b1); DeleteObject(b2);

        EndPaint(hwnd, &ps);
        return;
    }

    const LangPack *L = &g_LP[g_lang];
    FillRect(dc, &cr, g_brBg);
    SetBkMode(dc, TRANSPARENT);

    /* Header bar */
    RECT rh = { 0, 0, cr.right, 64 };
    HBRUSH bh = CreateSolidBrush(RGB_HDR);
    FillRect(dc, &rh, bh); DeleteObject(bh);
    HPEN pdiv = CreatePen(PS_SOLID, 1, RGB_BORDER);
    HGDIOBJ op = SelectObject(dc, pdiv);
    MoveToEx(dc, 0, 64, NULL); LineTo(dc, cr.right, 64);

    RECT rbadge = { 18, 17, 102, 46 };
    draw_round_rect(dc, rbadge, 6, RGB(29, 78, 216), RGB(59, 130, 246));
    SelectObject(dc, g_fTag); SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, L"FX30 6.01", -1, &rbadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT rt = { 114, 12, 540, 35 };
    SelectObject(dc, g_fTitle); SetTextColor(dc, RGB_TEXT);
    DrawTextW(dc, L->appTitle, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT rs = { 114, 36, 540, 56 };
    SelectObject(dc, g_fSmall); SetTextColor(dc, RGB_MUTED);
    DrawTextW(dc, L->appSub, -1, &rs, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* USB status pill */
    RECT rpill = { 656, 16, cr.right - 18, 48 };
    COLORREF pcol = (g_usbState == 1) ? RGB_GREEN : (g_usbState == 2 ? RGB_AMBER : RGB_MUTED);
    draw_round_rect(dc, rpill, 16, RGB_PANEL2, g_usbState ? pcol : RGB_BORDER);
    HBRUSH db = CreateSolidBrush(pcol);
    HGDIOBJ ob = SelectObject(dc, db);
    Ellipse(dc, rpill.left + 12, rpill.top + 11, rpill.left + 22, rpill.top + 21);
    SelectObject(dc, ob); DeleteObject(db);
    RECT rpt = { rpill.left + 28, rpill.top, rpill.right - 10, rpill.bottom };
    SelectObject(dc, g_fTag); SetTextColor(dc, g_usbState == 1 ? RGB(187, 247, 208) : (g_usbState == 2 ? RGB(253, 230, 138) : RGB_TEXT));
    DrawTextW(dc, g_usbText, -1, &rpt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* Left column tabs sit at y=74..102 */

    /* Optional Zadig driver hint box under buttons */
    if (g_usbHint[0]) {
        RECT rhint = { 20, 524, 386, 636 };
        draw_round_rect(dc, rhint, 8, RGB(36, 28, 12), RGB_AMBER);
        RECT rht = { rhint.left + 10, rhint.top + 8, rhint.right - 10, rhint.bottom - 8 };
        SelectObject(dc, g_fSmall); SetTextColor(dc, RGB(253, 230, 138));
        DrawTextW(dc, g_usbHint, -1, &rht, DT_LEFT | DT_WORDBREAK);
    }

    /* Right column: shortcuts card */
    RECT rsc = { 404, 78, cr.right - 20, 224 };
    draw_round_rect(dc, rsc, 10, RGB_PANEL, RGB_BORDER);
    RECT rsch = { rsc.left + 14, rsc.top + 10, rsc.right - 14, rsc.top + 28 };
    SelectObject(dc, g_fTag); SetTextColor(dc, RGB_MUTED);
    DrawTextW(dc, L->scHdr, -1, &rsch, DT_LEFT | DT_SINGLELINE);

    const wchar_t *sk[4] = { L->sc1k, L->sc2k, L->sc3k, L->sc4k };
    const wchar_t *sv[4] = { L->sc1v, L->sc2v, L->sc3v, L->sc4v };
    int cw = (rsc.right - rsc.left - 36) / 2;
    for (int i = 0; i < 4; i++) {
        int col = i % 2, row = i / 2;
        RECT c = { rsc.left + 14 + col * (cw + 8), rsc.top + 34 + row * 52,
                   rsc.left + 14 + col * (cw + 8) + cw, rsc.top + 34 + row * 52 + 45 };
        draw_round_rect(dc, c, 7, RGB_PANEL2, RGB(31, 43, 61));
        RECT ck = { c.left + 9, c.top + 5, c.right - 6, c.top + 22 };
        RECT cv = { c.left + 9, c.top + 22, c.right - 6, c.bottom - 4 };
        SelectObject(dc, g_fTag); SetTextColor(dc, RGB_ACCENT);
        DrawTextW(dc, sk[i], -1, &ck, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, g_fSmall); SetTextColor(dc, RGB_MUTED);
        DrawTextW(dc, sv[i], -1, &cv, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    /* Log header bar */
    RECT rlh = { 404, 236, cr.right - 20, 272 };
    draw_round_rect(dc, rlh, 8, RGB_PANEL, RGB_BORDER);
    RECT rls = { rlh.left + 12, rlh.top, rlh.right - 180, rlh.bottom };
    SelectObject(dc, g_fSmall); SetTextColor(dc, RGB_TEXT);
    DrawTextW(dc, g_statusLine, -1, &rls, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Footer */
    RECT rf = { 0, cr.bottom - 30, cr.right, cr.bottom };
    HBRUSH bf = CreateSolidBrush(RGB(13, 18, 26));
    FillRect(dc, &rf, bf); DeleteObject(bf);
    MoveToEx(dc, 0, cr.bottom - 30, NULL); LineTo(dc, cr.right, cr.bottom - 30);
    SelectObject(dc, op); DeleteObject(pdiv);

    RECT rfl = { 18, cr.bottom - 30, 210, cr.bottom };
    SelectObject(dc, g_fSmall); SetTextColor(dc, RGB_MUTED);
    DrawTextW(dc, L->footLeft, -1, &rfl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT rfc = { 215, cr.bottom - 30, cr.right - 165, cr.bottom };
    SelectObject(dc, g_fSmall); SetTextColor(dc, RGB(148, 163, 184));
    DrawTextW(dc, L"based on [SonyHax] FX3A features  https://github.com/SonyHax", -1, &rfc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT rfr = { cr.right - 160, cr.bottom - 30, cr.right - 18, cr.bottom };
    SelectObject(dc, g_fTag); SetTextColor(dc, RGB_ACCENT);
    DrawTextW(dc, L"TRIES PROJECT", -1, &rfr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_brBg = CreateSolidBrush(RGB_BG);
        g_brLog = CreateSolidBrush(RGB_LOGBG);
        g_fTitle = CreateFontW(-17, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fBtn   = CreateFontW(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fSmall = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fTag   = CreateFontW(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fMono  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        g_fIntro = CreateFontW(-28, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        DWORD bs = WS_CHILD | BS_OWNERDRAW;
        g_btns[9]  = CreateWindowW(L"BUTTON", L"", bs, 20,  72, 179, 28, hwnd, (HMENU)ID_TAB_PERM,      NULL, NULL);
        g_btns[10] = CreateWindowW(L"BUTTON", L"", bs, 207, 72, 179, 28, hwnd, (HMENU)ID_TAB_RAM,       NULL, NULL);
        g_btns[0]  = CreateWindowW(L"BUTTON", L"", bs, 20, 108, 366, 75, hwnd, (HMENU)ID_BTN_PREFLIGHT, NULL, NULL);
        g_btns[1]  = CreateWindowW(L"BUTTON", L"", bs, 20, 191, 366, 75, hwnd, (HMENU)ID_BTN_INSTALL,   NULL, NULL);
        g_btns[2]  = CreateWindowW(L"BUTTON", L"", bs, 20, 274, 366, 75, hwnd, (HMENU)ID_BTN_UNINSTALL, NULL, NULL);
        g_btns[3]  = CreateWindowW(L"BUTTON", L"", bs, 20, 357, 366, 75, hwnd, (HMENU)ID_BTN_SELFTEST,  NULL, NULL);
        g_btns[8]  = CreateWindowW(L"BUTTON", L"", bs, 20,  440, 179, 75, hwnd, (HMENU)ID_BTN_DRIVER,    NULL, NULL);
        g_btns[12] = CreateWindowW(L"BUTTON", L"", bs, 207, 440, 179, 75, hwnd, (HMENU)ID_BTN_REVERTDRV, NULL, NULL);
        g_btns[4]  = CreateWindowW(L"BUTTON", L"", bs, 560, 18, 42, 28, hwnd, (HMENU)ID_BTN_PT,         NULL, NULL);
        g_btns[5]  = CreateWindowW(L"BUTTON", L"", bs, 606, 18, 42, 28, hwnd, (HMENU)ID_BTN_EN,         NULL, NULL);
        g_btns[11] = CreateWindowW(L"BUTTON", L"", bs, 678, 241, 82, 26, hwnd, (HMENU)ID_BTN_MAKEBMP,   NULL, NULL);
        g_btns[6]  = CreateWindowW(L"BUTTON", L"", bs, 766, 241, 78, 26, hwnd, (HMENU)ID_BTN_COPY,      NULL, NULL);
        g_btns[7]  = CreateWindowW(L"BUTTON", L"", bs, 850, 241, 82, 26, hwnd, (HMENU)ID_BTN_OPENOUT,   NULL, NULL);

        g_logEdit = CreateWindowExW(
            0, L"EDIT", g_LP[0].welcome,
            WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            404, 276, 536, 326, hwnd, (HMENU)ID_EDIT_LOG, NULL, NULL
        );
        SendMessageW(g_logEdit, WM_SETFONT, (WPARAM)g_fMono, TRUE);

        set_controls_visible(0);
        SetTimer(hwnd, TIMER_INTRO, 50, NULL);
        SetTimer(hwnd, TIMER_USB, 2600, NULL);
        CreateThread(NULL, 0, usb_poll_thread, NULL, 0, NULL);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_INTRO) {
            g_introTick++;
            InvalidateRect(hwnd, NULL, FALSE);
            if (g_introTick >= 38) {
                KillTimer(hwnd, TIMER_INTRO);
                g_intro = 0;
                set_controls_visible(1);
                apply_lang(g_lang);
            }
        } else if (wp == TIMER_USB && !g_busy) {
            CreateThread(NULL, 0, usb_poll_thread, NULL, 0, NULL);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (g_intro) {
            KillTimer(hwnd, TIMER_INTRO);
            g_intro = 0;
            set_controls_visible(1);
            apply_lang(g_lang);
        } else {
            int mx = (int)(short)LOWORD(lp), my = (int)(short)HIWORD(lp);
            RECT cr; GetClientRect(hwnd, &cr);
            if (my >= cr.bottom - 30 && mx >= 215 && mx <= cr.right - 165) {
                ShellExecuteW(hwnd, L"open", L"https://github.com/SonyHax", NULL, NULL, SW_SHOWNORMAL);
            }
        }
        return 0;
    case WM_DRAWITEM:
        draw_button((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        if ((HWND)lp == g_logEdit) {
            SetTextColor((HDC)wp, RGB(203, 213, 225));
            SetBkColor((HDC)wp, RGB_LOGBG);
            return (LRESULT)g_brLog;
        }
        break;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_BTN_PT) { apply_lang(0); return 0; }
        if (id == ID_BTN_EN) { apply_lang(1); return 0; }
        if (id == ID_TAB_PERM || id == ID_TAB_RAM) {
            g_tab = (id == ID_TAB_RAM) ? 1 : 0;
            for (int i = 0; i < 13; i++) if (g_btns[i]) InvalidateRect(g_btns[i], NULL, TRUE);
            return 0;
        }
        if (id == ID_BTN_REVERTDRV) {
            wchar_t psArgs[1024];
            _snwprintf(psArgs, 1024, L"-NoProfile -ExecutionPolicy Bypass -File \"%ls\\revert_driver.ps1\"", g_workDir);
            ShellExecuteW(hwnd, L"runas", L"powershell.exe", psArgs, g_workDir, SW_SHOWNORMAL);
            log_append_w(g_lang == 0
                ? L"\r\n[USB RESTORE] Restaurando driver padrao USBSTOR da FX30 (aceite o aviso de Administrador).\r\n"
                  L"Em 3 segundos o cartao SD voltara a aparecer no Windows Explorer (ou desplugue/replugue o cabo).\r\n"
                : L"\r\n[USB RESTORE] Restoring stock Windows USBSTOR driver for FX30 (approve UAC prompt).\r\n"
                  L"Your SD card will reappear in Windows Explorer in ~3s (or unplug/replug USB).\r\n");
            return 0;
        }
        if (id == ID_BTN_MAKEBMP) {
            wchar_t srcFile[MAX_PATH] = L"", dstFile[MAX_PATH] = L"OPENGATE_BOOT.BMP";
            OPENFILENAMEW ofn;
            memset(&ofn, 0, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = srcFile;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrTitle = g_lang == 0 ? L"Escolha a imagem para o Boot Splash (PNG/JPG/BMP)" : L"Select image for Boot Splash (PNG/JPG/BMP)";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (!GetOpenFileNameW(&ofn)) return 0;

            OPENFILENAMEW sfn;
            memset(&sfn, 0, sizeof(sfn));
            sfn.lStructSize = sizeof(sfn);
            sfn.hwndOwner = hwnd;
            sfn.lpstrFilter = L"FX30 Boot Splash (OPENGATE_BOOT.BMP)\0*.bmp\0";
            sfn.lpstrFile = dstFile;
            sfn.nMaxFile = MAX_PATH;
            sfn.lpstrDefExt = L"bmp";
            sfn.lpstrTitle = g_lang == 0 ? L"Salvar OPENGATE_BOOT.BMP (escolha a raiz do cartao SD)" : L"Save OPENGATE_BOOT.BMP (pick your SD card root)";
            sfn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (!GetSaveFileNameW(&sfn)) return 0;

            wchar_t cmd[1600];
            _snwprintf(cmd, 1600,
                L"powershell -NoProfile -ExecutionPolicy Bypass -File \"%ls\\make_splash.ps1\" -Src \"%ls\" -Dst \"%ls\"",
                g_workDir, srcFile, dstFile);
            DWORD rc = 1;
            run_cmd_stream(cmd, &rc);
            if (rc == 0) {
                log_append_w(g_lang == 0
                    ? L"[SPLASH] OPENGATE_BOOT.BMP (640x480 24-bit) criado com sucesso! Coloque na raiz do cartao SD da FX30.\r\n"
                    : L"[SPLASH] OPENGATE_BOOT.BMP (640x480 24-bit) created! Place it on your FX30 SD card root.\r\n");
            } else {
                log_append_w(g_lang == 0
                    ? L"[SPLASH] Erro ao converter imagem.\r\n"
                    : L"[SPLASH] Failed to convert image.\r\n");
            }
            return 0;
        }
        if (id == ID_BTN_COPY) {
            int len = GetWindowTextLengthW(g_logEdit);
            if (len > 0 && OpenClipboard(hwnd)) {
                EmptyClipboard();
                HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (size_t)(len + 1) * sizeof(wchar_t));
                if (hg) {
                    wchar_t *p = (wchar_t *)GlobalLock(hg);
                    GetWindowTextW(g_logEdit, p, len + 1);
                    GlobalUnlock(hg);
                    SetClipboardData(CF_UNICODETEXT, hg);
                }
                CloseClipboard();
            }
            return 0;
        }
        if (id == ID_BTN_DRIVER) {
            wchar_t drvExe[MAX_PATH], drvDir[MAX_PATH];
            _snwprintf(drvDir, MAX_PATH, L"%ls\\driver", g_workDir);
            _snwprintf(drvExe, MAX_PATH, L"%ls\\driver\\zadig.exe", g_workDir);
            ShellExecuteW(hwnd, L"runas", drvExe, NULL, drvDir, SW_SHOWNORMAL);
            log_append_w(g_lang == 0
                ? L"\r\n[DRIVER] Instalador embutido aberto (List All Devices + libusb-win32 ja selecionados).\r\n"
                  L"Selecione a FX30 (054C:0E0E ou 054C:0336) e clique em Replace/Install Driver.\r\n"
                : L"\r\n[DRIVER] Built-in driver installer opened (List All Devices + libusb-win32 pre-selected).\r\n"
                  L"Select FX30 (054C:0E0E or 054C:0336) and click Replace/Install Driver.\r\n");
            return 0;
        }
        if (id == ID_BTN_OPENOUT) {
            wchar_t outDir[MAX_PATH];
            _snwprintf(outDir, MAX_PATH, L"%ls\\out", g_workDir);
            CreateDirectoryW(outDir, NULL);
            ShellExecuteW(hwnd, L"open", outDir, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (id >= ID_BTN_PREFLIGHT && id <= ID_BTN_SELFTEST) {
            if (g_busy) return 0;
            const LangPack *L = &g_LP[g_lang];
            if (g_tab == 0 && id == ID_BTN_INSTALL && MessageBoxW(hwnd, L->confirmInst, L"TRIES PROJECT", MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
            if (g_tab == 0 && id == ID_BTN_UNINSTALL && MessageBoxW(hwnd, L->confirmUninst, L"TRIES PROJECT", MB_YESNO | MB_ICONWARNING) != IDYES) return 0;
            g_busy = 1;
            set_buttons_enabled(0);
            wcscpy(g_statusLine, L->running);
            SetWindowTextW(g_logEdit, L"");
            InvalidateRect(hwnd, NULL, FALSE);
            int packed = (id & 0xFFFF) | ((g_tab & 0xFF) << 16);
            CreateThread(NULL, 0, job_thread, (LPVOID)(intptr_t)packed, 0, NULL);
            return 0;
        }
        break;
    }
    case WM_APP_LOGLINE: {
        wchar_t *w = (wchar_t *)lp;
        log_append_w(w);
        free(w);
        return 0;
    }
    case WM_APP_JOBDONE: {
        DWORD rc = (DWORD)wp;
        const LangPack *L = &g_LP[g_lang];
        g_busy = 0;
        set_buttons_enabled(1);
        wcscpy(g_statusLine, rc == 0 ? L->doneOk : L->doneErr);
        log_append_w(rc == 0 ? L"\r\n[TRIES PROJECT] OK\r\n" : L"\r\n[TRIES PROJECT] ERRO\r\n");
        InvalidateRect(hwnd, NULL, FALSE);
        CreateThread(NULL, 0, usb_poll_thread, NULL, 0, NULL);
        return 0;
    }
    case WM_APP_USBSTATUS:
        refresh_usb_labels((int)wp);
        return 0;
    case WM_PAINT:
        paint_window(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmd, int nShow) {
    (void)hPrev; (void)lpCmd;
    if (!prepare_runtime_dir()) {
        MessageBoxW(NULL, L"Falha ao preparar o runtime interno do FX30 Suite.", L"TRIES PROJECT", MB_OK | MB_ICONERROR);
        return 1;
    }
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB_BG);
    wc.lpszClassName = L"TriesFX30SuiteWin";
    RegisterClassW(&wc);

    int w = 968, h = 682;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"FX30 6.01 \x2014 TRIES PROJECT",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        sx, sy, w, h, NULL, NULL, hInst, NULL
    );
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
