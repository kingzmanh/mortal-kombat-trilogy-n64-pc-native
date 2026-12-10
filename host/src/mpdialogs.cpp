// Host / Join dialogs for online versus (MKTrilogyPC --mp host|join, the Start-menu shortcuts).
// Same dialogs as our SNES ports' Multiplayer menu (Radmin VPN address first, games found on the
// network by UDP broadcast, lan.c). The game boots once the partner is connected.

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "../res/resource.h"
#include "mpdialogs.hpp"
#include "netplay.hpp"

extern "C" {
#include "lan.h"
}

namespace {
    int port = mkt::net::default_port, delay = mkt::net::default_delay;
    char address[64] = "";
    std::filesystem::path settings_file;
    lan_game found[16];
    int nfound = 0;
    bool edited = false;
    std::string wait_text;

    void load_settings() {
        std::ifstream f(settings_file);
        std::string k, v;
        while (f >> k >> v) {
            if (k == "port") port = std::atoi(v.c_str());
            else if (k == "delay") delay = std::atoi(v.c_str());
            else if (k == "last_host") std::snprintf(address, sizeof address, "%s", v.c_str());
        }
        if (port < 1 || port > 65535) port = mkt::net::default_port;
        if (delay < 1 || delay > 30) delay = mkt::net::default_delay;
    }

    void save_settings() {
        std::ofstream f(settings_file);
        f << "port " << port << "\n" << "delay " << delay << "\n";
        if (address[0]) f << "last_host " << address << "\n";
    }

    INT_PTR CALLBACK host_proc(HWND d, UINT msg, WPARAM wp, LPARAM) {
        switch (msg) {
        case WM_INITDIALOG: {
            char a[64];
            int radmin = 0;
            lan_best_address(a, sizeof a, &radmin);
            SetDlgItemTextA(d, IDC_ADDR, a);
            SetDlgItemTextA(d, IDC_NOTE, radmin ? "Radmin VPN found: your partner will see this game in the Join list."
                : "No Radmin VPN found: this is your network address. A partner on another network needs Radmin VPN or a forwarded TCP port.");
            SetDlgItemInt(d, IDC_PORT, (UINT)port, FALSE);
            SetDlgItemInt(d, IDC_DELAY, (UINT)delay, FALSE);
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_COPY) {
                char a[64];
                GetDlgItemTextA(d, IDC_ADDR, a, sizeof a);
                if (OpenClipboard(d)) {
                    EmptyClipboard();
                    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, std::strlen(a) + 1);
                    std::memcpy(GlobalLock(g), a, std::strlen(a) + 1);
                    GlobalUnlock(g);
                    SetClipboardData(CF_TEXT, g);
                    CloseClipboard();
                }
                return TRUE;
            }
            if (LOWORD(wp) == IDOK) {
                int p = (int)GetDlgItemInt(d, IDC_PORT, nullptr, FALSE), dl = (int)GetDlgItemInt(d, IDC_DELAY, nullptr, FALSE);
                if (p < 1 || p > 65535) { MessageBoxA(d, "The port must be between 1 and 65535.", "Host a game", MB_OK); return TRUE; }
                port = p;
                delay = dl < 1 ? 1 : (dl > 30 ? 30 : dl);
                EndDialog(d, 1);
                return TRUE;
            }
            if (LOWORD(wp) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
            break;
        }
        return FALSE;
    }

    // Host: announce the game and accept the partner; closes with 1 when connected.
    INT_PTR CALLBACK wait_proc(HWND d, UINT msg, WPARAM wp, LPARAM) {
        switch (msg) {
        case WM_INITDIALOG:
            SetDlgItemTextA(d, IDC_WAITTEXT, wait_text.c_str());
            SetTimer(d, 1, 200, nullptr);
            return TRUE;
        case WM_TIMER:
            lan_announce(port, 2, 1);
            if (mkt::net::host_poll(0)) {
                KillTimer(d, 1);
                lan_announce_stop();
                EndDialog(d, 1);
            }
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) { KillTimer(d, 1); lan_announce_stop(); EndDialog(d, 0); return TRUE; }
            break;
        }
        return FALSE;
    }

    INT_PTR CALLBACK join_proc(HWND d, UINT msg, WPARAM wp, LPARAM) {
        switch (msg) {
        case WM_INITDIALOG:
            SetDlgItemTextA(d, IDC_ADDR, address);
            SetDlgItemInt(d, IDC_PORT, (UINT)port, FALSE);
            edited = false;
            nfound = 0;
            if (lan_listen()) SetDlgItemTextA(d, IDC_FOUND, "Games found: (search not available - another copy is already searching)");
            SetTimer(d, 1, 300, nullptr);
            return TRUE;
        case WM_TIMER: {
            lan_game g[16];
            int n = lan_poll(g, 16);
            bool changed = n != nfound;
            for (int i = 0; i < n && !changed; i++) {
                if (std::strcmp(g[i].addr, found[i].addr) || g[i].port != found[i].port || g[i].joined != found[i].joined) changed = true;
            }
            if (changed) {
                int sel = (int)SendDlgItemMessageA(d, IDC_LIST, LB_GETCURSEL, 0, 0);
                SendDlgItemMessageA(d, IDC_LIST, LB_RESETCONTENT, 0, 0);
                for (int i = 0; i < n; i++) {
                    char t[160];
                    std::snprintf(t, sizeof t, "%s  -  %s%s  -  %d of %d players", g[i].name, g[i].addr, g[i].radmin ? " (Radmin)" : "", g[i].joined, g[i].total);
                    SendDlgItemMessageA(d, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)t);
                }
                std::memcpy(found, g, sizeof g);
                nfound = n;
                if (n) {
                    if (sel < 0 || sel >= n) sel = 0;
                    SendDlgItemMessageA(d, IDC_LIST, LB_SETCURSEL, (WPARAM)sel, 0);
                    if (!edited) { SetDlgItemTextA(d, IDC_ADDR, found[sel].addr); SetDlgItemInt(d, IDC_PORT, (UINT)found[sel].port, FALSE); }
                }
            }
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_SELCHANGE) {
                int sel = (int)SendDlgItemMessageA(d, IDC_LIST, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < nfound) { SetDlgItemTextA(d, IDC_ADDR, found[sel].addr); SetDlgItemInt(d, IDC_PORT, (UINT)found[sel].port, FALSE); edited = false; }
                return TRUE;
            }
            if (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_DBLCLK) { PostMessageA(d, WM_COMMAND, IDOK, 0); return TRUE; }
            if (LOWORD(wp) == IDC_ADDR && HIWORD(wp) == EN_CHANGE && GetFocus() == GetDlgItem(d, IDC_ADDR)) { edited = true; return TRUE; }
            if (LOWORD(wp) == IDOK) {
                char a[64];
                GetDlgItemTextA(d, IDC_ADDR, a, sizeof a);
                int p = (int)GetDlgItemInt(d, IDC_PORT, nullptr, FALSE);
                if (!a[0] || std::strchr(a, ' ') || std::strchr(a, '"')) {
                    MessageBoxA(d, "Type the host's address, or wait for the game to appear in the list.", "Join a game", MB_OK);
                    return TRUE;
                }
                if (p < 1 || p > 65535) { MessageBoxA(d, "The port must be between 1 and 65535.", "Join a game", MB_OK); return TRUE; }
                port = p;
                std::snprintf(address, sizeof address, "%s", a);
                KillTimer(d, 1);
                lan_listen_stop();
                EndDialog(d, 1);
                return TRUE;
            }
            if (LOWORD(wp) == IDCANCEL) { KillTimer(d, 1); lan_listen_stop(); EndDialog(d, 0); return TRUE; }
            break;
        }
        return FALSE;
    }
}

bool mkt::mp::connect(bool join, const std::filesystem::path& settings) {
    settings_file = settings;
    load_settings();
    HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!join) {
        if (DialogBoxParamA(inst, MAKEINTRESOURCEA(IDD_HOST), nullptr, host_proc, 0) != 1) return false;
        save_settings();
        if (!mkt::net::host_listen(port, delay)) {
            MessageBoxA(nullptr, "Could not use that port (another program has it?). Try another port.", "Host a game", MB_OK | MB_ICONWARNING);
            return false;
        }
        char a[64];
        lan_best_address(a, sizeof a, nullptr);
        wait_text = "Hosting at " + std::string(a) + ":" + std::to_string(port) +
            ". Waiting for player 2 to join; the game starts as soon as they do.";
        if (DialogBoxParamA(inst, MAKEINTRESOURCEA(IDD_WAIT), nullptr, wait_proc, 0) != 1) {
            mkt::net::close();
            return false;
        }
        return true;
    }
    if (DialogBoxParamA(inst, MAKEINTRESOURCEA(IDD_JOIN), nullptr, join_proc, 0) != 1) return false;
    save_settings();
    std::string target = std::string(address) + ":" + std::to_string(port);
    if (!mkt::net::join(target, 10)) {
        MessageBoxA(nullptr, ("Could not join " + target + ".\nIs the host waiting, and running the same game?").c_str(),
            "Join a game", MB_OK | MB_ICONWARNING);
        return false;
    }
    return true;
}

// --mp-selftest: the Host and Join dialogs created hidden (nothing on screen); a game announced on
// this PC must show up in the Join list. Prints what the dialogs filled in; 0 = passed.
int mkt::mp::selftest() {
    HINSTANCE inst = GetModuleHandleA(nullptr);
    port = mkt::net::default_port;
    delay = mkt::net::default_delay;
    HWND h = CreateDialogParamA(inst, MAKEINTRESOURCEA(IDD_HOST), nullptr, host_proc, 0);
    if (!h) { std::printf("selftest: host dialog not created (%lu)\n", GetLastError()); return 1; }
    char a[64] = "", note[200] = "";
    GetDlgItemTextA(h, IDC_ADDR, a, sizeof a);
    GetDlgItemTextA(h, IDC_NOTE, note, sizeof note);
    std::printf("host dialog: address %s, port %u, delay %u\n  note: %s\n", a, GetDlgItemInt(h, IDC_PORT, nullptr, FALSE),
        GetDlgItemInt(h, IDC_DELAY, nullptr, FALSE), note);
    DestroyWindow(h);
    HWND j = CreateDialogParamA(inst, MAKEINTRESOURCEA(IDD_JOIN), nullptr, join_proc, 0);
    if (!j) { std::printf("selftest: join dialog not created\n"); return 1; }
    int listed = 0;
    for (int i = 0; i < 20 && listed == 0; i++) {
        lan_announce(port, 2, 1);
        MSG m;
        DWORD until = GetTickCount() + 150;
        while (GetTickCount() < until) {
            while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
            Sleep(10);
        }
        listed = (int)SendDlgItemMessageA(j, IDC_LIST, LB_GETCOUNT, 0, 0);
    }
    char line[200] = "", addr[64] = "";
    if (listed > 0) SendDlgItemMessageA(j, IDC_LIST, LB_GETTEXT, 0, (LPARAM)line);
    GetDlgItemTextA(j, IDC_ADDR, addr, sizeof addr);
    std::printf("join dialog: %d game(s) listed: %s\n  address field: %s, port %u\n", listed, line, addr, GetDlgItemInt(j, IDC_PORT, nullptr, FALSE));
    KillTimer(j, 1);
    lan_listen_stop();
    lan_announce_stop();
    DestroyWindow(j);
    return listed > 0 ? 0 : 1;
}
