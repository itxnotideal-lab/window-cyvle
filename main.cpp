// main.cpp: Window Cycle.
// Alt+1 sends the front window on the mouse monitor into the mouse pointer,
// and the window behind it comes forward. Press again and it repeats.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>
#include "renderer.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

static const UINT WM_TRAY = WM_APP + 1;
static const int HOTKEY_ID = 1;
static HINSTANCE g_inst;
static HWND g_main;
static NOTIFYICONDATAW g_nid = {};

// ---------- settings (WindowCycle.ini next to the exe) ----------
struct Config {
    int style = 0;          // 0 flow, 1 narrow, 2 hole, 3 box, 4 corners, 5 curtain
    int easing = 0;         // 0 smooth, 1 spring, 2 liquid
    int duration = 450;     // milliseconds
    int boxSize = 12;       // size of the pointer box the window shrinks into
    std::wstring hotkey = L"Alt+1";
    std::wstring skipApps;  // lower case exe names, comma separated
};
static Config cfg;

static std::wstring IniPath() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p;
    size_t k = s.find_last_of(L'\\');
    return s.substr(0, k + 1) + L"WindowCycle.ini";
}

static std::wstring ReadStr(const wchar_t* key, const wchar_t* def) {
    wchar_t b[512];
    GetPrivateProfileStringW(L"settings", key, def, b, 512, IniPath().c_str());
    return b;
}

static void EnsureIni() {
    std::wstring p = IniPath();
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    WritePrivateProfileStringW(L"settings", L"hotkey", L"Alt+1", p.c_str());
    WritePrivateProfileStringW(L"settings", L"style", L"flow", p.c_str());
    WritePrivateProfileStringW(L"settings", L"easing", L"smooth", p.c_str());
    WritePrivateProfileStringW(L"settings", L"duration", L"450", p.c_str());
    WritePrivateProfileStringW(L"settings", L"cursorBox", L"12", p.c_str());
    WritePrivateProfileStringW(L"settings", L"skipApps", L"", p.c_str());
}

static void LoadConfig() {
    Config c;
    std::wstring s = ReadStr(L"style", L"flow");
    c.style = s == L"narrow" ? 1 : s == L"hole" ? 2 : s == L"box" ? 3 : s == L"corners" ? 4 : s == L"curtain" ? 5 : 0;
    s = ReadStr(L"easing", L"smooth");
    c.easing = s == L"spring" ? 1 : s == L"liquid" ? 2 : 0;
    c.duration = std::clamp((int)GetPrivateProfileIntW(L"settings", L"duration", 450, IniPath().c_str()), 80, 2000);
    c.boxSize = std::clamp((int)GetPrivateProfileIntW(L"settings", L"cursorBox", 12, IniPath().c_str()), 2, 80);
    c.hotkey = ReadStr(L"hotkey", L"Alt+1");
    std::wstring a = ReadStr(L"skipApps", L""), t;
    for (wchar_t ch : a) if (!iswspace(ch)) t += (wchar_t)towlower(ch);
    c.skipApps = t;
    cfg = c;
}

// "Alt+1", "Ctrl+Shift+F2" and so on
static bool ParseHotkey(const std::wstring& s, UINT& mod, UINT& vk) {
    mod = MOD_NOREPEAT; vk = 0;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t e = s.find(L'+', pos);
        if (e == std::wstring::npos) e = s.size();
        std::wstring t = s.substr(pos, e - pos);
        for (auto& ch : t) ch = (wchar_t)towlower(ch);
        if (t == L"alt") mod |= MOD_ALT;
        else if (t == L"ctrl" || t == L"control") mod |= MOD_CONTROL;
        else if (t == L"shift") mod |= MOD_SHIFT;
        else if (t == L"win") mod |= MOD_WIN;
        else if (t.size() == 1) vk = (UINT)towupper(t[0]);
        else if (t.size() >= 2 && t[0] == L'f') vk = VK_F1 + (_wtoi(t.c_str() + 1) - 1);
        pos = e + 1;
    }
    return vk != 0;
}

static bool AppSkipped(HWND w) {
    if (cfg.skipApps.empty()) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(p, 0, path, &n);
    CloseHandle(p);
    if (!ok) return false;
    const wchar_t* base = path;
    for (const wchar_t* q = path; *q; q++) if (*q == L'\\') base = q + 1;
    std::wstring name = base;
    for (auto& ch : name) ch = (wchar_t)towlower(ch);
    size_t pos = 0;
    while (pos <= cfg.skipApps.size()) {
        size_t e = cfg.skipApps.find(L',', pos);
        if (e == std::wstring::npos) e = cfg.skipApps.size();
        if (cfg.skipApps.substr(pos, e - pos) == name) return true;
        pos = e + 1;
    }
    return false;
}

// ---------- renderer, one per monitor ----------
static Renderer* g_ren = nullptr;

static void DropRenderer() {
    if (!g_ren) return;
    if (g_ren->wnd) DestroyWindow(g_ren->wnd);
    delete g_ren;
    g_ren = nullptr;
}

static bool EnsureRenderer(const RECT& mon) {
    if (g_ren && g_ren->monX == mon.left && g_ren->monY == mon.top &&
        g_ren->W == mon.right - mon.left && g_ren->H == mon.bottom - mon.top)
        return true;
    DropRenderer();
    Renderer* r = new Renderer();
    if (!r->Init(g_inst, mon)) {
        if (r->wnd) DestroyWindow(r->wnd);
        delete r;
        return false;
    }
    g_ren = r;
    return true;
}

// ---------- windows on the monitor, front first ----------
static HMONITOR g_mon;
static std::vector<HWND> g_list;

static bool Wanted(HWND w) {
    if (!IsWindowVisible(w) || IsIconic(w)) return false;
    if (g_ren && w == g_ren->wnd) return false;
    if (GetWindowTextLengthW(w) == 0) return false;
    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE)) return false;
    if (GetWindow(w, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    int cloaked = 0;
    DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return false;
    wchar_t cls[64]; GetClassNameW(w, cls, 64);
    if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd") ||
        !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return false;
    if (MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) != g_mon) return false;
    if (AppSkipped(w)) return false;
    return true;
}

static BOOL CALLBACK EnumProc(HWND w, LPARAM) {
    if (Wanted(w)) g_list.push_back(w);
    return TRUE;
}

// ---------- photo of the front window ----------
// Fills out with the window picture (BGRA, alpha 255), cropped to the visible frame.
static bool Capture(HWND w, const RECT& frame, std::vector<DWORD>& out, int& cw, int& ch) {
    RECT wr;
    GetWindowRect(w, &wr);
    int fw = wr.right - wr.left, fh = wr.bottom - wr.top;
    cw = frame.right - frame.left; ch = frame.bottom - frame.top;
    int sx = frame.left - wr.left, sy = frame.top - wr.top;
    if (fw < 2 || fh < 2 || fw > 8192 || fh > 8192) return false;
    if (sx < 0 || sy < 0 || cw < 2 || ch < 2 || sx + cw > fw || sy + ch > fh) {
        sx = 0; sy = 0; cw = fw; ch = fh;
    }
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = fw;
    bi.bmiHeader.biHeight = -fh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC sdc = GetDC(nullptr);
    HBITMAP dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC mdc = CreateCompatibleDC(sdc);
    HGDIOBJ old = SelectObject(mdc, dib);
    BOOL ok = dib && bits && PrintWindow(w, mdc, 2);   // 2 = full content, works for modern apps
    SelectObject(mdc, old);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
    if (ok) {
        out.resize((size_t)cw * ch);
        for (int y = 0; y < ch; y++) {
            const DWORD* row = (const DWORD*)bits + (size_t)(sy + y) * fw + sx;
            for (int x = 0; x < cw; x++) out[(size_t)y * cw + x] = row[x] | 0xFF000000;
        }
    }
    if (dib) DeleteObject(dib);
    return ok != FALSE;
}

// ---------- bring forward, send back ----------
static void Activate(HWND w) {
    if (!IsWindow(w)) return;
    DWORD ct = GetCurrentThreadId();
    DWORD ft = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    if (ft && ft != ct) AttachThreadInput(ct, ft, TRUE);
    BringWindowToTop(w);
    SetForegroundWindow(w);
    if (ft && ft != ct) AttachThreadInput(ct, ft, FALSE);
}

static void SendBottom(HWND w) {
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------- the cycle ----------
static bool g_busy = false;

static void Cycle() {
    if (g_busy) return;
    g_busy = true;
    POINT pt;
    GetCursorPos(&pt);
    g_mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(g_mon, &mi);
    g_list.clear();
    EnumWindows(EnumProc, 0);          // top of the stack comes first
    if (g_list.size() >= 2) {
        HWND front = g_list[0], next = g_list[1];
        RECT frame;
        if (FAILED(DwmGetWindowAttribute(front, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
            GetWindowRect(front, &frame);

        std::vector<DWORD> px;
        int cw = 0, ch = 0;
        bool ok = Capture(front, frame, px, cw, ch) && EnsureRenderer(mi.rcMonitor) &&
                  g_ren->SetPicture(px.data(), cw, ch, cw * 4);
        // After the crop the picture is exactly the frame rectangle.
        if (ok) { frame.right = frame.left + cw; frame.bottom = frame.top + ch; }

        int half = cfg.boxSize / 2;
        RECT box = { pt.x - half, pt.y - half, pt.x + half, pt.y + half };

        if (ok && RendererDraw(*g_ren, 1.0f, box, frame, cfg.style, cfg.easing)) {
            RendererShow(*g_ren);      // the picture now covers the real window
            DwmFlush();
            SendBottom(front);         // the real front window goes to the back
            Activate(next);            // the one behind it is now in front
            bool alive = RendererPlay(*g_ren, box, frame, cfg.style, cfg.easing, cfg.duration, false);
            RendererHide(*g_ren);
            if (!alive) DropRenderer();
        } else {
            // no picture or no GPU: do the swap without animation
            SendBottom(front);
            Activate(next);
        }
    }
    g_busy = false;
}

// ---------- tray, autostart ----------
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* RUN_NAME = L"WindowCycle";

static bool AutostartOn() {
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

static void SetAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t p[MAX_PATH];
        GetModuleFileNameW(nullptr, p, MAX_PATH);
        std::wstring v = std::wstring(L"\"") + p + L"\"";
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}

static bool RegisterTheHotkey() {
    UnregisterHotKey(g_main, HOTKEY_ID);
    UINT mod, vk;
    if (!ParseHotkey(cfg.hotkey, mod, vk)) return false;
    return RegisterHotKey(g_main, HOTKEY_ID, mod, vk) != FALSE;
}

static void AddTrayIcon() {
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_main;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
    wcscpy(g_nid.szTip, L"Window Cycle");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static UINT g_taskbarCreated;

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == g_taskbarCreated) { AddTrayIcon(); return 0; }
    switch (m) {
    case WM_HOTKEY:
        if (wp == HOTKEY_ID) Cycle();
        return 0;
    case WM_TRAY:
        if (lp == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            bool on = AutostartOn();
            AppendMenuW(menu, MF_STRING | (on ? MF_CHECKED : 0), 1, L"Start with Windows");
            AppendMenuW(menu, MF_STRING, 2, L"Open settings file");
            AppendMenuW(menu, MF_STRING, 3, L"Reload settings");
            AppendMenuW(menu, MF_STRING, 4, L"Exit");
            POINT p; GetCursorPos(&p);
            SetForegroundWindow(h);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, p.x, p.y, 0, h, nullptr);
            PostMessageW(h, WM_NULL, 0, 0);
            DestroyMenu(menu);
            if (cmd == 1) SetAutostart(!on);
            if (cmd == 2) ShellExecuteW(nullptr, L"open", IniPath().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (cmd == 3) { LoadConfig(); if (!RegisterTheHotkey()) MessageBoxW(h, L"The hotkey could not be set.", L"Window Cycle", MB_OK); }
            if (cmd == 4) DestroyWindow(h);
        }
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(h, HOTKEY_ID);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE mx = CreateMutexW(nullptr, TRUE, L"WindowCycleSingle");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    EnsureIni();
    LoadConfig();

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"WindowCycleMain";
    RegisterClassW(&wc);
    g_main = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    AddTrayIcon();
    if (!RegisterTheHotkey())
        MessageBoxW(nullptr, L"The hotkey is already used by another app. Change it in WindowCycle.ini.", L"Window Cycle", MB_OK);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DropRenderer();
    CloseHandle(mx);
    return 0;
}
