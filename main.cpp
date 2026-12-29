// main.cpp v3: Window Cycle with a settings window.
// Alt+1: the front window on the mouse monitor shrinks into the mouse pointer,
//        the window behind it comes forward.
// Alt+2: the window that Alt+1 sent back last comes out of the pointer, to the front.
// Tray: double click or right click, Settings.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <objbase.h>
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
#pragma comment(lib, "ole32.lib")

static const UINT WM_TRAY = WM_APP + 1;
static const UINT WM_RELOAD = WM_APP + 2;   // the settings window posts this after Apply and on close
static const int HOTKEY_NEXT = 1;
static const int HOTKEY_BACK = 2;
static HINSTANCE g_inst;
static HWND g_main;
static NOTIFYICONDATAW g_nid = {};

// ---------- settings (WindowCycle.ini next to the exe) ----------
struct Config {
    bool animate = true;            // false: windows swap with no animation
    int style = 0;                  // 0 flow, 1 narrow, 2 hole, 3 box, 4 corners, 5 curtain
    int easing = 0;                 // 0 smooth, 1 spring, 2 liquid
    int duration = 450;             // milliseconds
    bool separateBack = false;      // Alt+2 uses its own style
    int styleBack = 0;
    int easingBack = 0;
    int durationBack = 450;
    int boxSize = 12;               // size of the pointer box
    bool follow = true;             // the animation follows the mouse
    std::wstring hotkey = L"Alt+1";
    std::wstring hotkeyBack = L"Alt+2";
    std::wstring skipApps;          // lower case exe names, comma separated
};
static Config cfg;

static std::wstring ExeDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p;
    size_t k = s.find_last_of(L'\\');
    return s.substr(0, k + 1);
}

static std::wstring IniPath() { return ExeDir() + L"WindowCycle.ini"; }

static std::wstring ReadStr(const wchar_t* key, const wchar_t* def) {
    wchar_t b[512];
    GetPrivateProfileStringW(L"settings", key, def, b, 512, IniPath().c_str());
    return b;
}

static bool ReadBool(const wchar_t* key, bool def) {
    std::wstring v = ReadStr(key, def ? L"true" : L"false");
    return v == L"true" || v == L"1";
}

static int ReadInt(const wchar_t* key, int def, int lo, int hi) {
    int v = (int)GetPrivateProfileIntW(L"settings", key, def, IniPath().c_str());
    return std::clamp(v, lo, hi);
}

static int StyleIdx(const std::wstring& s) {
    return s == L"narrow" ? 1 : s == L"hole" ? 2 : s == L"box" ? 3 : s == L"corners" ? 4 : s == L"curtain" ? 5 : 0;
}
static int EaseIdx(const std::wstring& s) {
    return s == L"spring" ? 1 : s == L"liquid" ? 2 : 0;
}

// Writes every key that the file does not have yet, so old ini files get the new keys too.
static void EnsureIni() {
    std::wstring p = IniPath();
    struct KV { const wchar_t* k; const wchar_t* v; };
    KV defs[] = {
        { L"hotkey", L"Alt+1" }, { L"hotkeyBack", L"Alt+2" },
        { L"animate", L"true" },
        { L"style", L"flow" }, { L"easing", L"smooth" }, { L"duration", L"450" },
        { L"separateBack", L"false" },
        { L"styleBack", L"flow" }, { L"easingBack", L"smooth" }, { L"durationBack", L"450" },
        { L"cursorBox", L"12" }, { L"followMouse", L"true" }, { L"skipApps", L"" },
    };
    for (auto& d : defs) {
        wchar_t tmp[8] = {};
        GetPrivateProfileStringW(L"settings", d.k, L"\x01missing", tmp, 8, p.c_str());
        if (tmp[0] == 1) WritePrivateProfileStringW(L"settings", d.k, d.v, p.c_str());
    }
}

static void LoadConfig() {
    Config c;
    c.animate = ReadBool(L"animate", true);
    c.style = StyleIdx(ReadStr(L"style", L"flow"));
    c.easing = EaseIdx(ReadStr(L"easing", L"smooth"));
    c.duration = ReadInt(L"duration", 450, 80, 2000);
    c.separateBack = ReadBool(L"separateBack", false);
    c.styleBack = StyleIdx(ReadStr(L"styleBack", L"flow"));
    c.easingBack = EaseIdx(ReadStr(L"easingBack", L"smooth"));
    c.durationBack = ReadInt(L"durationBack", 450, 80, 2000);
    c.boxSize = ReadInt(L"cursorBox", 12, 2, 80);
    c.follow = ReadBool(L"followMouse", true);
    c.hotkey = ReadStr(L"hotkey", L"Alt+1");
    c.hotkeyBack = ReadStr(L"hotkeyBack", L"Alt+2");
    std::wstring a = ReadStr(L"skipApps", L""), t;
    for (wchar_t ch : a) if (!iswspace(ch)) t += (wchar_t)towlower(ch);
    c.skipApps = t;
    cfg = c;
}

// "Alt+1", "Ctrl+Shift+F2", "Win+Space" and so on
static bool ParseHotkey(const std::wstring& s, UINT& mod, UINT& vk) {
    struct Named { const wchar_t* n; UINT vk; };
    static const Named named[] = {
        { L"space", VK_SPACE }, { L"tab", VK_TAB }, { L"enter", VK_RETURN }, { L"esc", VK_ESCAPE },
        { L"left", VK_LEFT }, { L"right", VK_RIGHT }, { L"up", VK_UP }, { L"down", VK_DOWN },
        { L"home", VK_HOME }, { L"end", VK_END }, { L"pageup", VK_PRIOR }, { L"pagedown", VK_NEXT },
        { L"insert", VK_INSERT }, { L"delete", VK_DELETE }, { L"backspace", VK_BACK },
    };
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
        else if (t.size() >= 2 && t[0] == L'f' && iswdigit(t[1])) vk = VK_F1 + (_wtoi(t.c_str() + 1) - 1);
        else for (auto& n : named) if (t == n.n) vk = n.vk;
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

// The settings window (settings_window.h) uses ExeDir, IniPath, ReadStr, g_main and WM_RELOAD from above.
#include "settings_window.h"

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
static std::vector<HWND> g_history;   // windows that Alt+1 sent back, newest last

static bool Wanted(HWND w) {
    if (!IsWindowVisible(w) || IsIconic(w)) return false;
    if (g_ren && w == g_ren->wnd) return false;
    if (g_setWnd && w == g_setWnd) return false;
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

// ---------- photo of a window ----------
// out gets the window picture (BGRA, alpha 255), cropped to the visible frame.
// PrintWindow with flag 2 also works for a window that is covered by others.
static bool Capture(HWND w, RECT& frame, std::vector<DWORD>& out, int& cw, int& ch) {
    RECT wr;
    GetWindowRect(w, &wr);
    int fw = wr.right - wr.left, fh = wr.bottom - wr.top;
    cw = frame.right - frame.left; ch = frame.bottom - frame.top;
    int sx = frame.left - wr.left, sy = frame.top - wr.top;
    if (fw < 2 || fh < 2 || fw > 8192 || fh > 8192) return false;
    if (sx < 0 || sy < 0 || cw < 2 || ch < 2 || sx + cw > fw || sy + ch > fh) {
        sx = 0; sy = 0; cw = fw; ch = fh;
        frame = wr;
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
    BOOL ok = dib && bits && PrintWindow(w, mdc, 2);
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

static RECT FrameOf(HWND w) {
    RECT f;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof(f))))
        GetWindowRect(w, &f);
    return f;
}

// ---------- bring forward, send back ----------
static void Activate(HWND w) {
    if (!IsWindow(w)) return;
    DWORD ct = GetCurrentThreadId();
    DWORD ft = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    if (ft && ft != ct) AttachThreadInput(ct, ft, TRUE);
    SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(w);
    SetForegroundWindow(w);
    if (ft && ft != ct) AttachThreadInput(ct, ft, FALSE);
}

static void SendBottom(HWND w) {
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------- the animation, with the mouse box that follows the pointer ----------
struct Anim { int style, easing, duration; };
static Anim g_anim = { 0, 0, 450 };

// Alt+1 uses the main style. Alt+2 uses its own style when "separateBack" is on.
static Anim GetAnim(bool back) {
    if (back && cfg.separateBack) return { cfg.styleBack, cfg.easingBack, cfg.durationBack };
    return { cfg.style, cfg.easing, cfg.duration };
}

static POINT g_startPt;

static RECT BoxAt(POINT p) {
    int h = cfg.boxSize / 2;
    RECT b = { p.x - h, p.y - h, p.x + h, p.y + h };
    return b;
}

// opening true: pointer to window. opening false: window into the pointer.
// Returns false if the GPU device was lost.
static bool PlayFollow(const RECT& frame, bool opening) {
    RendererShow(*g_ren);
    LARGE_INTEGER f, t0, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    for (;;) {
        QueryPerformanceCounter(&t);
        float x = (float)((t.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart) / g_anim.duration;
        if (x > 1.0f) x = 1.0f;
        POINT p = g_startPt;
        if (cfg.follow) GetCursorPos(&p);
        RECT box = BoxAt(p);
        float prog = opening ? x : 1.0f - x;
        if (!RendererDraw(*g_ren, prog, box, frame, g_anim.style, g_anim.easing))
            return false;
        if (x >= 1.0f) break;
    }
    return true;
}

// ---------- Alt+1: front window into the pointer, next one forward ----------
static bool g_busy = false;

static void Cycle() {
    if (g_busy) return;
    g_busy = true;
    g_anim = GetAnim(false);
    POINT pt;
    GetCursorPos(&pt);
    g_startPt = pt;
    g_mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(g_mon, &mi);
    g_list.clear();
    EnumWindows(EnumProc, 0);          // top of the stack comes first
    {
        // the window that has focus counts as the front one
        HWND fg = GetAncestor(GetForegroundWindow(), GA_ROOT);
        auto it = std::find(g_list.begin(), g_list.end(), fg);
        if (it != g_list.end() && it != g_list.begin()) {
            HWND f = *it;
            g_list.erase(it);
            g_list.insert(g_list.begin(), f);
        }
    }
    if (g_list.size() >= 2) {
        HWND front = g_list[0], next = g_list[1];
        RECT frame = FrameOf(front);
        std::vector<DWORD> px;
        int cw = 0, ch = 0;
        bool ok = cfg.animate && Capture(front, frame, px, cw, ch) && EnsureRenderer(mi.rcMonitor) &&
                  g_ren->SetPicture(px.data(), cw, ch, cw * 4);
        if (ok) { frame.right = frame.left + cw; frame.bottom = frame.top + ch; }

        if (ok && RendererDraw(*g_ren, 1.0f, BoxAt(pt), frame, g_anim.style, g_anim.easing)) {
            RendererShow(*g_ren);      // the picture now covers the real window
            DwmFlush();
            SendBottom(front);         // the real front window goes to the back
            Activate(next);            // the one behind it is now in front
            g_history.push_back(front);
            if (g_history.size() > 50) g_history.erase(g_history.begin());
            bool alive = PlayFollow(frame, false);
            RendererHide(*g_ren);
            if (!alive) DropRenderer();
        } else {
            SendBottom(front);         // animation off, no picture or no GPU: plain swap
            Activate(next);
            g_history.push_back(front);
            if (g_history.size() > 50) g_history.erase(g_history.begin());
        }
    }
    g_busy = false;
}

// ---------- Alt+2: the window that Alt+1 sent back last comes out of the pointer ----------
static void CycleBack() {
    if (g_busy) return;
    g_busy = true;
    g_anim = GetAnim(true);
    POINT pt;
    GetCursorPos(&pt);
    g_startPt = pt;
    g_mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(g_mon, &mi);

    // newest first: skip windows that are gone, minimized, or on another monitor
    HWND w = nullptr;
    for (int i = (int)g_history.size() - 1; i >= 0; i--) {
        HWND c = g_history[i];
        if (!IsWindow(c)) { g_history.erase(g_history.begin() + i); continue; }
        if (!IsWindowVisible(c) || IsIconic(c)) { g_history.erase(g_history.begin() + i); continue; }
        if (MonitorFromWindow(c, MONITOR_DEFAULTTONEAREST) != g_mon) continue;
        w = c;
        g_history.erase(g_history.begin() + i);
        break;
    }
    if (w) {
        RECT frame = FrameOf(w);
        std::vector<DWORD> px;
        int cw = 0, ch = 0;
        bool ok = cfg.animate && Capture(w, frame, px, cw, ch) && EnsureRenderer(mi.rcMonitor) &&
                  g_ren->SetPicture(px.data(), cw, ch, cw * 4);
        if (ok) { frame.right = frame.left + cw; frame.bottom = frame.top + ch; }
        if (ok && RendererDraw(*g_ren, 0.0f, BoxAt(pt), frame, g_anim.style, g_anim.easing)) {
            bool alive = PlayFollow(frame, true);
            Activate(w);               // the real window comes to the front under the picture
            DwmFlush();
            Sleep(40);
            RendererHide(*g_ren);
            if (!alive) DropRenderer();
        } else {
            Activate(w);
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

static bool RegisterTheHotkeys() {
    UnregisterHotKey(g_main, HOTKEY_NEXT);
    UnregisterHotKey(g_main, HOTKEY_BACK);
    UINT mod, vk;
    bool ok = true;
    if (ParseHotkey(cfg.hotkey, mod, vk)) ok &= RegisterHotKey(g_main, HOTKEY_NEXT, mod, vk) != FALSE; else ok = false;
    if (ParseHotkey(cfg.hotkeyBack, mod, vk)) ok &= RegisterHotKey(g_main, HOTKEY_BACK, mod, vk) != FALSE; else ok = false;
    return ok;
}

// While the settings window is open the hotkeys are released, so the page can catch the keys
// you press. They come back when the window closes.
static void OpenSettings() {
    UnregisterHotKey(g_main, HOTKEY_NEXT);
    UnregisterHotKey(g_main, HOTKEY_BACK);
    OpenSettingsWindow(g_inst);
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
        if (wp == HOTKEY_NEXT) Cycle();
        if (wp == HOTKEY_BACK) CycleBack();
        return 0;
    case WM_RELOAD:
        LoadConfig();
        if (!g_setWnd && !RegisterTheHotkeys())
            MessageBoxW(h, L"A hotkey could not be set. It may be used by another app.", L"Window Cycle", MB_OK);
        return 0;
    case WM_TRAY:
        if (lp == WM_LBUTTONDBLCLK) {
            OpenSettings();
        } else if (lp == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            bool on = AutostartOn();
            AppendMenuW(menu, MF_STRING, 1, L"Settings");
            AppendMenuW(menu, MF_STRING | (on ? MF_CHECKED : 0), 2, L"Start with Windows");
            AppendMenuW(menu, MF_STRING, 3, L"Open settings file");
            AppendMenuW(menu, MF_STRING, 4, L"Reload settings");
            AppendMenuW(menu, MF_STRING, 5, L"Exit");
            POINT p; GetCursorPos(&p);
            SetForegroundWindow(h);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, p.x, p.y, 0, h, nullptr);
            PostMessageW(h, WM_NULL, 0, 0);
            DestroyMenu(menu);
            if (cmd == 1) OpenSettings();
            if (cmd == 2) SetAutostart(!on);
            if (cmd == 3) ShellExecuteW(nullptr, L"open", IniPath().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (cmd == 4) PostMessageW(h, WM_RELOAD, 0, 0);
            if (cmd == 5) DestroyWindow(h);
        }
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(h, HOTKEY_NEXT);
        UnregisterHotKey(h, HOTKEY_BACK);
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
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // WebView2 needs this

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
    if (!RegisterTheHotkeys())
        MessageBoxW(nullptr, L"A hotkey is already used by another app. Change it in Settings.", L"Window Cycle", MB_OK);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DropRenderer();
    CoUninitialize();
    CloseHandle(mx);
    return 0;
}
