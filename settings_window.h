// settings_window.h: a plain Win32 window that hosts WebView2 and shows the settings page.
// The page (settings.html) is built into the exe by build.yml, so there is no separate file.
// It is included by main.cpp after ExeDir, IniPath, ReadStr, g_main and WM_RELOAD exist.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <wrl.h>
#include <string>
#include "WebView2.h"

#pragma comment(lib, "WebView2LoaderStatic.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// The page text, made from settings.html by the build (settings_data.cpp).
extern const unsigned char g_htmlBytes[];
extern const unsigned int g_htmlLen;

static HWND g_setWnd = nullptr;
static ComPtr<ICoreWebView2Controller> g_wvController;
static ComPtr<ICoreWebView2> g_wv;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

// Writes one key to WindowCycle.ini. Booleans arrive as true or false.
static void SaveSettingRaw(const std::wstring& key, const std::wstring& val) {
    WritePrivateProfileStringW(L"settings", key.c_str(), val.c_str(), IniPath().c_str());
}

// Reads a string field like "cmd":"apply" from the flat JSON.
static std::wstring JsonString(const std::wstring& js, const wchar_t* key) {
    std::wstring pat = std::wstring(L"\"") + key + L"\"";
    size_t p = js.find(pat);
    if (p == std::wstring::npos) return L"";
    p = js.find(L':', p);
    if (p == std::wstring::npos) return L"";
    p++;
    while (p < js.size() && js[p] == L' ') p++;
    std::wstring out;
    if (p < js.size() && js[p] == L'"') {
        size_t e = p + 1;
        while (e < js.size() && js[e] != L'"') {
            if (js[e] == L'\\' && e + 1 < js.size()) e++;
            out += js[e];
            e++;
        }
    } else {
        size_t e = p;
        while (e < js.size() && js[e] != L',' && js[e] != L'}') out += js[e++];
    }
    return out;
}

// {"cmd":"apply","values":{"k":v,...}} : every value goes into the ini file.
static void ApplyFromJson(const std::wstring& js) {
    if (JsonString(js, L"cmd") != L"apply") return;
    size_t p = js.find(L"\"values\"");
    if (p == std::wstring::npos) return;
    p = js.find(L'{', p);
    if (p == std::wstring::npos) return;
    p++;
    while (p < js.size()) {
        size_t q1 = js.find(L'"', p);
        if (q1 == std::wstring::npos) break;
        size_t q2 = js.find(L'"', q1 + 1);
        if (q2 == std::wstring::npos) break;
        std::wstring key = js.substr(q1 + 1, q2 - q1 - 1);
        size_t c = js.find(L':', q2);
        if (c == std::wstring::npos) break;
        c++;
        while (c < js.size() && js[c] == L' ') c++;
        if (c >= js.size()) break;
        std::wstring val;
        size_t end;
        if (js[c] == L'"') {
            size_t e = c + 1;
            while (e < js.size() && js[e] != L'"') {
                if (js[e] == L'\\' && e + 1 < js.size()) e++;
                val += js[e];
                e++;
            }
            end = e + 1;
        } else {
            end = c;
            while (end < js.size() && js[end] != L',' && js[end] != L'}') end++;
            val = js.substr(c, end - c);
        }
        SaveSettingRaw(key, val);
        p = end;
        if (p < js.size() && js[p] == L'}') break;
    }
    PostMessageW(g_main, WM_RELOAD, 0, 0);   // main reads the ini again
}

// Builds the script that fills the page with the saved values.
static std::wstring BuildLoadScript() {
    static const wchar_t* textKeys[] = { L"hotkey", L"hotkeyBack", L"style", L"easing",
                                         L"styleBack", L"easingBack", L"skipApps" };
    static const wchar_t* boolKeys[] = { L"animate", L"separateBack", L"followMouse" };
    static const wchar_t* intKeys[]  = { L"duration", L"durationBack", L"cursorBox" };
    std::wstring s = L"window.loadSettings({";
    bool first = true;
    auto add = [&](const wchar_t* k, int kind) {
        std::wstring v = ReadStr(k, L"");
        if (!first) s += L",";
        first = false;
        s += L"\""; s += k; s += L"\":";
        if (kind == 0) {
            std::wstring e;
            for (wchar_t ch : v) { if (ch == L'"' || ch == L'\\') e += L'\\'; e += ch; }
            s += L"\"" + e + L"\"";
        } else if (kind == 1) {
            s += (v == L"true" || v == L"1") ? L"true" : L"false";
        } else {
            s += std::to_wstring(_wtoi(v.c_str()));
        }
    };
    for (auto k : textKeys) add(k, 0);
    for (auto k : boolKeys) add(k, 1);
    for (auto k : intKeys) add(k, 2);
    s += L"});";
    return s;
}

// The page text as a wide string, for NavigateToString.
static std::wstring HtmlText() {
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char*)g_htmlBytes, (int)g_htmlLen, nullptr, 0);
    std::wstring html(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, (const char*)g_htmlBytes, (int)g_htmlLen, &html[0], n);
    return html;
}

static void DarkTitleBar(HWND hwnd) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    COLORREF cap = RGB(25, 25, 25), txt = RGB(235, 235, 235);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &txt, sizeof(txt));
}

// Window size and place are kept in the ini file, in their own section.
static void PutWin(const wchar_t* k, int v) {
    WritePrivateProfileStringW(L"window", k, std::to_wstring(v).c_str(), IniPath().c_str());
}
static int GetWin(const wchar_t* k, int def) {
    return (int)GetPrivateProfileIntW(L"window", k, def, IniPath().c_str());
}
static void SaveWindowRect(HWND hwnd) {
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(hwnd, &wp)) return;
    RECT r = wp.rcNormalPosition;
    PutWin(L"x", r.left);
    PutWin(L"y", r.top);
    PutWin(L"w", r.right - r.left);
    PutWin(L"h", r.bottom - r.top);
    PutWin(L"max", wp.showCmd == SW_SHOWMAXIMIZED ? 1 : 0);
}

static LRESULT CALLBACK SetProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        if (g_wvController) {
            RECT r;
            GetClientRect(hwnd, &r);
            g_wvController->put_Bounds(r);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = 720;
        mm->ptMinTrackSize.y = 480;
        return 0;
    }
    case WM_CLOSE:
        SaveWindowRect(hwnd);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_wvController) { g_wvController->Close(); g_wvController.Reset(); }
        g_wv.Reset();
        g_setWnd = nullptr;
        PostMessageW(g_main, WM_RELOAD, 0, 0);   // main takes the hotkeys back
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void OpenSettingsWindow(HINSTANCE inst) {
    if (g_setWnd) {
        if (IsIconic(g_setWnd)) ShowWindow(g_setWnd, SW_RESTORE);
        ShowWindow(g_setWnd, SW_SHOW);
        SetForegroundWindow(g_setWnd);
        return;
    }
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = SetProc;
        wc.hInstance = inst;
        wc.lpszClassName = L"WindowCycleSettings";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(31, 31, 31));
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
        RegisterClassW(&wc);
        reg = true;
    }
    int w = std::max(GetWin(L"w", 960), 720), h = std::max(GetWin(L"h", 640), 480);
    int x = GetWin(L"x", -32768), y = GetWin(L"y", -32768);
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    bool off = (x == -32768) || x < vx - 50 || y < vy - 50 || x > vx + vw - 100 || y > vy + vh - 100;
    if (off) {
        x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    }
    g_setWnd = CreateWindowExW(0, L"WindowCycleSettings", L"Window Cycle Settings",
                               WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, inst, nullptr);
    DarkTitleBar(g_setWnd);
    HWND wnd = g_setWnd;
    bool wasMax = GetWin(L"max", 0) != 0;
    ShowWindow(g_setWnd, wasMax ? SW_SHOWMAXIMIZED : SW_SHOW);

    std::wstring userData = ExeDir() + L"webview_data";
    CreateCoreWebView2EnvironmentWithOptions(
        nullptr, userData.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [wnd, wasMax](HRESULT, ICoreWebView2Environment* env) -> HRESULT {
                if (!IsWindow(wnd)) return S_OK;
                if (!env) {
                    MessageBoxW(wnd, L"WebView2 runtime was not found.", L"Window Cycle", MB_OK);
                    return S_OK;
                }
                env->CreateCoreWebView2Controller(wnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [wnd, wasMax](HRESULT, ICoreWebView2Controller* ctl) -> HRESULT {
                            if (!IsWindow(wnd) || !ctl) return S_OK;
                            g_wvController = ctl;
                            g_wvController->get_CoreWebView2(&g_wv);
                            ComPtr<ICoreWebView2Controller2> c2;
                            if (SUCCEEDED(g_wvController.As(&c2)) && c2) {
                                COREWEBVIEW2_COLOR bg = { 255, 31, 31, 31 };
                                c2->put_DefaultBackgroundColor(bg);
                            }
                            RECT r;
                            GetClientRect(wnd, &r);
                            g_wvController->put_Bounds(r);
                            g_wv->add_WebMessageReceived(
                                Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                                        LPWSTR raw = nullptr;
                                        if (SUCCEEDED(a->TryGetWebMessageAsString(&raw)) && raw) {
                                            ApplyFromJson(raw);
                                            CoTaskMemFree(raw);
                                        }
                                        return S_OK;
                                    }).Get(), nullptr);
                            g_wv->add_NavigationCompleted(
                                Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                    [](ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                                        sender->ExecuteScript(BuildLoadScript().c_str(), nullptr);
                                        return S_OK;
                                    }).Get(), nullptr);
                            g_wv->NavigateToString(HtmlText().c_str());
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());
}
