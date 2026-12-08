// QuickShot —— 极轻量截图工具（Win32 原生 C++）
// 功能：Alt+A 截图、窗口自动识别、矩形/椭圆/箭头/画笔/文字/马赛克标注、复制/保存/钉图、
//       手动滚动长截图拼接、GIF 录制（Alt+S）、Windows 自带 OCR + 在线翻译（微软 → Google → MyMemory）
//
// Copyright (C) 2026 apaidcover26-sketch
// SPDX-License-Identifier: GPL-3.0-or-later
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License as published by the Free Software Foundation, either version 3
// of the License, or (at your option) any later version. See the LICENSE file for details.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <winhttp.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.media.ocr.h>
#include <windows.graphics.imaging.h>
#include <windows.globalization.h>
#include <windows.foundation.collections.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>
#include <algorithm>
#include <thread>
#include <mutex>
#include <unordered_map>
#include <climits>
#include <condition_variable>
#include <mmsystem.h>
namespace Gdiplus { using std::min; using std::max; }
#include <objidl.h>
#include <gdiplus.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif
#ifndef DROPEFFECT_COPY
#define DROPEFFECT_COPY 1
#endif

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;

// ---------------------------------------------------------------- 基础
enum { WM_TRAY = WM_APP + 1, WM_APP_CAPTURE, WM_OCR_DONE, WM_TR_DONE, WM_LONG_END, WM_INPLACE_DONE, WM_GIF_DONE, WM_APP_SETTINGS };
enum { T_NONE = 0, T_RECT = 1, T_ELLIPSE, T_ARROW, T_PEN, T_TEXT, T_MOSAIC };
enum { B_UNDO = 10, B_LONG, B_OCR, B_PIN, B_SAVE, B_CANCEL, B_OK, B_EXTRACT, B_GIF };
static const COLORREF ACCENT = RGB(26, 173, 25);

static HINSTANCE g_inst;
static HWND g_main;
static UINT g_msgTaskbarCreated;
static ULONG_PTR g_gdipToken;
static std::wstring g_lastDir;

struct Image { int w = 0, h = 0; std::vector<uint32_t> px; };

struct Dib {
    HDC dc = nullptr; HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; uint32_t* px = nullptr; int w = 0, h = 0;
    bool create(int W, int H) {
        destroy();
        if (W <= 0 || H <= 0) return false;
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp) return false;
        px = (uint32_t*)bits; dc = CreateCompatibleDC(nullptr); old = SelectObject(dc, bmp); w = W; h = H;
        return true;
    }
    void destroy() {
        if (dc) { SelectObject(dc, old); DeleteDC(dc); }
        if (bmp) DeleteObject(bmp);
        dc = nullptr; bmp = nullptr; px = nullptr; w = h = 0;
    }
};

static inline int RW(const RECT& r) { return r.right - r.left; }
static inline int RH(const RECT& r) { return r.bottom - r.top; }
static inline bool PtIn(const RECT& r, POINT p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }
static RECT NormRect(POINT a, POINT b) {
    RECT r{ std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y) };
    return r;
}
static void FixAlpha(std::vector<uint32_t>& v) { for (auto& p : v) p |= 0xFF000000u; }
static void TrimMemory() { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }

static float DpiScaleAt(POINT sp) {
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(MonitorFromPoint(sp, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    return dx / 96.f;
}
static RECT WorkAreaAt(POINT sp) {
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(sp, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}
static HFONT MakeFont(float s, int px, int weight = FW_NORMAL) {
    return CreateFontW(-(int)(px * s + 0.5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
}

static std::string U8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring W16(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::wstring ToCRLF(const std::wstring& s) {
    std::wstring o; o.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) o += L'\r';
        o += s[i];
    }
    return o;
}

static void Balloon(const wchar_t* title, const wchar_t* text) {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main; nid.uID = 1; nid.uFlags = NIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(nid.szInfo, text, _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ---------------------------------------------------------------- 剪贴板 / 保存
static bool CopyImage(const Image& im) {
    if (im.w <= 0 || im.h <= 0) return false;
    size_t bytes = (size_t)im.w * im.h * 4;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
    if (!hg) return false;
    auto* bi = (BITMAPINFOHEADER*)GlobalLock(hg);
    ZeroMemory(bi, sizeof *bi);
    bi->biSize = sizeof *bi; bi->biWidth = im.w; bi->biHeight = im.h; bi->biPlanes = 1;
    bi->biBitCount = 32; bi->biCompression = BI_RGB; bi->biSizeImage = (DWORD)bytes;
    auto* dst = (uint32_t*)(bi + 1);
    for (int y = 0; y < im.h; y++) memcpy(dst + (size_t)(im.h - 1 - y) * im.w, im.px.data() + (size_t)y * im.w, (size_t)im.w * 4);
    GlobalUnlock(hg);
    for (int i = 0; i < 10; i++) {
        if (OpenClipboard(g_main)) {
            EmptyClipboard();
            bool ok = SetClipboardData(CF_DIB, hg) != nullptr;
            CloseClipboard();
            if (!ok) GlobalFree(hg);
            return ok;
        }
        Sleep(20);
    }
    GlobalFree(hg);
    return false;
}
static void CopyText(HWND owner, const std::wstring& t) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (t.size() + 1) * 2);
    if (hg) {
        memcpy(GlobalLock(hg), t.c_str(), (t.size() + 1) * 2);
        GlobalUnlock(hg);
        if (!SetClipboardData(CF_UNICODETEXT, hg)) GlobalFree(hg);
    }
    CloseClipboard();
}
static bool EncoderClsid(const wchar_t* mime, CLSID* out) {
    UINT n = 0, sz = 0;
    Gdiplus::GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    std::vector<BYTE> buf(sz);
    auto* ci = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(n, sz, ci);
    for (UINT i = 0; i < n; i++) if (wcscmp(ci[i].MimeType, mime) == 0) { *out = ci[i].Clsid; return true; }
    return false;
}
// ---------------------------------------------------------------- 设置（程序旁的 QuickShot.ini）
struct Config {
    UINT shotMod = MOD_ALT, shotVk = 'A';
    UINT gifMod = MOD_ALT, gifVk = 'S';
    int gifFps = 15, gifMaxSec = 60;
    bool gifCursor = true;
    std::wstring gifDir;          // 空 = 程序旁的 GIF 文件夹
    bool jpg = false;             // 截图保存默认格式
};
static Config g_cfg;
static std::wstring CfgPath() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; size_t k = s.find_last_of(L'\\');
    return (k == std::wstring::npos ? std::wstring(L".") : s.substr(0, k)) + L"\\QuickShot.ini";
}
static int IniInt(const wchar_t* sec, const wchar_t* key, int def) { return (int)GetPrivateProfileIntW(sec, key, def, CfgPath().c_str()); }
static void LoadConfig() {
    Config c;
    c.shotMod = IniInt(L"Hotkey", L"ShotMod", c.shotMod); c.shotVk = IniInt(L"Hotkey", L"ShotKey", c.shotVk);
    c.gifMod = IniInt(L"Hotkey", L"GifMod", c.gifMod);    c.gifVk = IniInt(L"Hotkey", L"GifKey", c.gifVk);
    c.gifFps = IniInt(L"Gif", L"Fps", c.gifFps);
    if (c.gifFps != 10 && c.gifFps != 15 && c.gifFps != 20 && c.gifFps != 25) c.gifFps = 15;
    c.gifMaxSec = std::max(5, std::min(300, IniInt(L"Gif", L"MaxSeconds", c.gifMaxSec)));
    c.gifCursor = IniInt(L"Gif", L"Cursor", 1) != 0;
    wchar_t buf[MAX_PATH] = {};
    GetPrivateProfileStringW(L"Gif", L"Folder", L"", buf, MAX_PATH, CfgPath().c_str());
    c.gifDir = buf;
    c.jpg = IniInt(L"General", L"SaveJpg", 0) != 0;
    g_cfg = c;
}
static void SaveConfig() {
    std::wstring f = CfgPath();
    if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES) {   // 先建 UTF-16 文件，路径里有中文也能正确保存
        HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD w; const BYTE bom[2] = { 0xFF, 0xFE }; WriteFile(h, bom, 2, &w, nullptr); CloseHandle(h); }
    }
    auto put = [&](const wchar_t* sec, const wchar_t* key, const std::wstring& v) { WritePrivateProfileStringW(sec, key, v.c_str(), f.c_str()); };
    auto num = [&](const wchar_t* sec, const wchar_t* key, int v) { put(sec, key, std::to_wstring(v)); };
    num(L"Hotkey", L"ShotMod", g_cfg.shotMod); num(L"Hotkey", L"ShotKey", g_cfg.shotVk);
    num(L"Hotkey", L"GifMod", g_cfg.gifMod);   num(L"Hotkey", L"GifKey", g_cfg.gifVk);
    num(L"Gif", L"Fps", g_cfg.gifFps); num(L"Gif", L"MaxSeconds", g_cfg.gifMaxSec); num(L"Gif", L"Cursor", g_cfg.gifCursor);
    put(L"Gif", L"Folder", g_cfg.gifDir);
    num(L"General", L"SaveJpg", g_cfg.jpg);
}
static std::wstring KeyName(UINT mod, UINT vk) {
    if (!vk) return L"";
    std::wstring s;
    if (mod & MOD_CONTROL) s += L"Ctrl+";
    if (mod & MOD_ALT) s += L"Alt+";
    if (mod & MOD_SHIFT) s += L"Shift+";
    if (mod & MOD_WIN) s += L"Win+";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) s += (wchar_t)vk;
    else if (vk >= VK_F1 && vk <= VK_F24) s += L"F" + std::to_wstring(vk - VK_F1 + 1);
    else {
        wchar_t b[64] = {};
        LONG sc = (LONG)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16;
        if (vk == VK_PRIOR || vk == VK_NEXT || vk == VK_END || vk == VK_HOME || vk == VK_LEFT || vk == VK_UP || vk == VK_RIGHT ||
            vk == VK_DOWN || vk == VK_INSERT || vk == VK_DELETE || vk == VK_SNAPSHOT) sc |= 1 << 24;
        if (GetKeyNameTextW(sc, b, 64)) s += b; else s += L"#" + std::to_wstring(vk);
    }
    return s;
}

static void SaveImage(const Image& im) {
    if (im.w <= 0 || im.h <= 0) return;
    if (g_lastDir.empty()) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) { g_lastDir = p; CoTaskMemFree(p); }
    }
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t file[MAX_PATH];
    swprintf_s(file, L"QuickShot_%04d%02d%02d_%02d%02d%02d.%s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_cfg.jpg ? L"jpg" : L"png");
    OPENFILENAMEW ofn{ sizeof ofn };
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0JPG 图片 (*.jpg)\0*.jpg\0";
    ofn.nFilterIndex = g_cfg.jpg ? 2 : 1;
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = g_cfg.jpg ? L"jpg" : L"png";
    ofn.lpstrInitialDir = g_lastDir.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    SetForegroundWindow(g_main);
    if (!GetSaveFileNameW(&ofn)) return;
    std::wstring path = file;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) g_lastDir = path.substr(0, slash);
    std::wstring ext = path.size() > 4 ? path.substr(path.size() - 4) : L"";
    for (auto& c : ext) c = towlower(c);
    bool jpg = (ext == L".jpg" || ext == L"jpeg");
    CLSID clsid;
    if (!EncoderClsid(jpg ? L"image/jpeg" : L"image/png", &clsid)) return;
    Gdiplus::Bitmap bmp(im.w, im.h, im.w * 4, PixelFormat32bppRGB, (BYTE*)im.px.data());
    if (jpg) {
        Gdiplus::EncoderParameters ep; ULONG q = 92;
        ep.Count = 1; ep.Parameter[0].Guid = Gdiplus::EncoderQuality; ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1; ep.Parameter[0].Value = &q;
        bmp.Save(path.c_str(), &clsid, &ep);
    } else {
        bmp.Save(path.c_str(), &clsid, nullptr);
    }
}

// ---------------------------------------------------------------- 迷你 JSON 解析
struct JV {
    int t = 0; // 0 null 1 bool 2 num 3 str 4 arr 5 obj
    std::string s; double n = 0; std::vector<JV> a; std::vector<std::pair<std::string, JV>> o;
    const JV* at(size_t i) const { return (t == 4 && i < a.size()) ? &a[i] : nullptr; }
    const JV* get(const char* k) const {
        if (t != 5) return nullptr;
        for (auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
};
static void PutUtf8(std::string& s, uint32_t c) {
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 0x3F)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
}
struct JP {
    const char* p; const char* e; int depth = 0;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
    bool hex4(uint32_t& v) {
        if (e - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; i++) {
            char c = *p++; v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool str(std::string& out) {
        if (p >= e || *p != '"') return false;
        p++;
        while (p < e) {
            char c = *p++;
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (p >= e) return false;
            char x = *p++;
            switch (x) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                uint32_t c1;
                if (!hex4(c1)) return false;
                if (c1 >= 0xD800 && c1 < 0xDC00 && e - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    p += 2; uint32_t c2;
                    if (!hex4(c2)) return false;
                    c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                }
                PutUtf8(out, c1);
                break;
            }
            default: out += x;
            }
        }
        return false;
    }
    bool val(JV& v) {
        if (++depth > 64) return false;
        ws();
        if (p >= e) return false;
        bool ok = true; char c = *p;
        if (c == '{') {
            v.t = 5; p++; ws();
            if (p < e && *p == '}') p++;
            else for (;;) {
                ws(); std::string k;
                if (!str(k)) { ok = false; break; }
                ws();
                if (p >= e || *p != ':') { ok = false; break; }
                p++;
                JV x;
                if (!val(x)) { ok = false; break; }
                v.o.emplace_back(std::move(k), std::move(x));
                ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; break; }
                ok = false; break;
            }
        } else if (c == '[') {
            v.t = 4; p++; ws();
            if (p < e && *p == ']') p++;
            else for (;;) {
                JV x;
                if (!val(x)) { ok = false; break; }
                v.a.push_back(std::move(x));
                ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; break; }
                ok = false; break;
            }
        } else if (c == '"') {
            v.t = 3; ok = str(v.s);
        } else if (c == 't' || c == 'f' || c == 'n') {
            v.t = (c == 'n') ? 0 : 1; v.n = (c == 't');
            while (p < e && isalpha((unsigned char)*p)) p++;
        } else {
            v.t = 2; char* end = nullptr; v.n = strtod(p, &end);
            if (end == p) ok = false;
            p = end;
        }
        depth--;
        return ok;
    }
};
static bool ParseJson(const std::string& s, JV& v) { JP jp{ s.c_str(), s.c_str() + s.size() }; return jp.val(v); }

// ---------------------------------------------------------------- HTTP / 翻译
// 一个 WinHTTP 会话（同一会话内自动保存 Cookie）。开启 HTTP/2：Google 会拒绝 WinHTTP 的 HTTP/1.1 请求（429）
struct HttpSession {
    HINTERNET s = nullptr;
    std::wstring lastHost;
    HttpSession() {
        const wchar_t* ua = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36";
        s = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!s) s = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (s) {
            DWORD p = WINHTTP_PROTOCOL_FLAG_HTTP2;
            WinHttpSetOption(s, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &p, sizeof p);
            WinHttpSetTimeouts(s, 5000, 5000, 10000, 15000);
        }
    }
    ~HttpSession() { if (s) WinHttpCloseHandle(s); }
    bool req(const wchar_t* host, const std::wstring& path, const wchar_t* verb, const std::string& body,
             const std::wstring& headers, std::string& out, DWORD& status) {
        out.clear(); status = 0;
        if (!s) return false;
        bool ok = false;
        HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!c) return false;
        HINTERNET r = WinHttpOpenRequest(c, verb, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (r) {
            BOOL sent = WinHttpSendRequest(r,
                headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : (DWORD)-1L,
                body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0);
            if (sent && WinHttpReceiveResponse(r, nullptr)) {
                DWORD sz = sizeof status;
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                wchar_t url[2048]; DWORD ul = sizeof url;
                if (WinHttpQueryOption(r, WINHTTP_OPTION_URL, url, &ul)) {   // 记录重定向后的域名
                    URL_COMPONENTS uc{ sizeof uc }; wchar_t hn[256];
                    uc.lpszHostName = hn; uc.dwHostNameLength = 256;
                    if (WinHttpCrackUrl(url, 0, 0, &uc)) lastHost.assign(hn, uc.dwHostNameLength);
                }
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                    size_t old = out.size(); out.resize(old + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(r, &out[old], avail, &got)) { out.resize(old); break; }
                    out.resize(old + got);
                }
                ok = true;
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
        return ok;
    }
};
static std::string UrlEncode(const std::string& s) {
    static const char* hx = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; }
    }
    return o;
}
static bool IsCjk(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xAC00 && c <= 0xD7AF);
}
static void CountScript(const std::wstring& t, int& cjk, int& latin) {
    cjk = latin = 0;
    for (wchar_t c : t) {
        if (c >= 0x4E00 && c <= 0x9FFF) cjk++;
        else if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) latin++;
    }
}
// 按行把长文本切成不超过 maxLen 个字符的段
static std::vector<std::wstring> SplitChunks(const std::wstring& t, size_t maxLen) {
    std::vector<std::wstring> out;
    std::wstring cur;
    size_t i = 0;
    while (i < t.size()) {
        size_t nl = t.find(L'\n', i);
        std::wstring line = t.substr(i, nl == std::wstring::npos ? std::wstring::npos : nl - i + 1);
        i = (nl == std::wstring::npos) ? t.size() : nl + 1;
        while (line.size() > maxLen) {
            if (!cur.empty()) { out.push_back(cur); cur.clear(); }
            size_t cut = line.rfind(L' ', maxLen);
            if (cut == std::wstring::npos || cut < maxLen / 2) cut = maxLen;
            out.push_back(line.substr(0, cut));
            line = line.substr(cut);
        }
        if (cur.size() + line.size() > maxLen) { out.push_back(cur); cur.clear(); }
        cur += line;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static bool GoogleChunk(HttpSession& hs, const std::wstring& text, bool toEn, std::wstring& out) {
    std::wstring path = std::wstring(L"/translate_a/single?client=gtx&sl=auto&tl=") + (toEn ? L"en" : L"zh-CN") + L"&dt=t";
    std::string body = "q=" + UrlEncode(U8(text));
    std::string resp; DWORD st = 0;
    if (!hs.req(L"translate.googleapis.com", path, L"POST", body, L"Content-Type: application/x-www-form-urlencoded;charset=UTF-8", resp, st) || st != 200) return false;
    JV v;
    if (!ParseJson(resp, v)) return false;
    const JV* segs = v.at(0);
    if (!segs || segs->t != 4) return false;
    std::string acc;
    for (auto& seg : segs->a) { const JV* s0 = seg.at(0); if (s0 && s0->t == 3) acc += s0->s; }
    out = W16(acc);
    return !out.empty();
}

// MyMemory 免费翻译（兜底；匿名每天约 5000 字，单次最多 500 字）
static bool MyMemoryChunk(HttpSession& hs, const std::wstring& text, bool toEn, std::wstring& out) {
    std::wstring path = L"/get?q=" + W16(UrlEncode(U8(text))) + L"&langpair=" + (toEn ? L"zh-CN%7Cen" : L"en%7Czh-CN");
    std::string resp; DWORD st = 0;
    if (!hs.req(L"api.mymemory.translated.net", path, L"GET", "", L"", resp, st) || st != 200) return false;
    JV v;
    if (!ParseJson(resp, v)) return false;
    const JV* rs = v.get("responseStatus");
    if (rs && rs->t == 2 && rs->n != 200) return false;
    const JV* rd = v.get("responseData"); if (!rd) return false;
    const JV* tx = rd->get("translatedText"); if (!tx || tx->t != 3) return false;
    out = W16(tx->s);
    return !out.empty();
}
static std::wstring ExeDir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; size_t k = s.find_last_of(L'\\');
    return k == std::wstring::npos ? L"." : s.substr(0, k);
}
// ---- 微软翻译（Edge 浏览器网页翻译用的接口：免费、免 Key、国内直连）
static void JsonStr(std::string& o, const std::wstring& w) {
    static const char* hx = "0123456789abcdef";
    o += '"';
    for (unsigned char c : U8(w)) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c == '\r') {}
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) { o += "\\u00"; o += hx[c >> 4]; o += hx[c & 15]; }
        else o += (char)c;
    }
    o += '"';
}
static bool MsBatch(HttpSession& hs, const std::vector<std::wstring>& items, size_t b, size_t e, bool toEn, std::vector<std::wstring>& out) {
    std::string body = "[";
    for (size_t i = b; i < e; i++) { if (i > b) body += ','; JsonStr(body, items[i]); }
    body += ']';
    std::wstring path = std::wstring(L"/translate/translatetext?to=") + (toEn ? L"en" : L"zh-Hans");
    std::string resp; DWORD st = 0;
    for (int tries = 0; tries < 2; tries++) {
        if (hs.req(L"edge.microsoft.com", path, L"POST", body, L"Content-Type: application/json; charset=utf-8", resp, st) && st == 200) break;
        if (st && st != 429 && st < 500) return false;
    }
    if (st != 200) return false;
    JV v;
    if (!ParseJson(resp, v) || v.t != 4 || v.a.size() != e - b) return false;
    for (size_t i = b; i < e; i++) {
        const JV* tr = v.a[i - b].get("translations"); if (!tr) return false;
        const JV* t0 = tr->at(0); if (!t0) return false;
        const JV* tx = t0->get("text"); if (!tx || tx->t != 3) return false;
        out[i] = W16(tx->s);
    }
    return true;
}
// 逐条翻译（条目内的换行会保留），一次请求最多约 8000 字
static bool MsTranslate(HttpSession& hs, const std::vector<std::wstring>& items, bool toEn, std::vector<std::wstring>& out) {
    if (GetEnvironmentVariableW(L"QS_SKIP_MS", nullptr, 0)) return false;   // 仅用于测试备用引擎
    out.assign(items.size(), L"");
    size_t b = 0, len = 0;
    for (size_t i = 0; i <= items.size(); i++) {
        if (i == items.size() || (i > b && len + items[i].size() > 8000)) {
            if (i > b && !MsBatch(hs, items, b, i, toEn, out)) return false;
            b = i; len = 0;
        }
        if (i < items.size()) len += items[i].size() + 4;
    }
    return true;
}
// Google（质量好）；环境变量 QS_SKIP_GOOGLE 仅用于测试兜底
static bool GoogleText(HttpSession& hs, const std::wstring& text, bool toEn, std::wstring& out) {
    if (GetEnvironmentVariableW(L"QS_SKIP_GOOGLE", nullptr, 0)) return false;
    std::wstring acc;
    for (auto& c : SplitChunks(text, 4000)) {
        std::wstring r;
        if (!GoogleChunk(hs, c, toEn, r)) return false;
        acc += r;
    }
    if (acc.empty()) return false;
    out = acc; return true;
}
// MyMemory 兜底（按行分段）
static bool MyMemoryText(HttpSession& hs, const std::wstring& text, bool toEn, std::wstring& out) {
    std::wstring acc;
    for (auto& c : SplitChunks(text, 450)) {
        std::wstring body = c; bool nl = !body.empty() && body.back() == L'\n';
        while (!body.empty() && (body.back() == L'\n' || body.back() == L'\r')) body.pop_back();
        if (body.empty()) { acc += L'\n'; continue; }
        std::wstring r;
        if (!MyMemoryChunk(hs, body, toEn, r)) return false;
        acc += r;
        if (nl) acc += L'\n';
    }
    if (acc.empty()) return false;
    out = acc; return true;
}

// 原图翻译用：每条单独翻译。微软 → Google（按行合并一次请求）→ MyMemory
static bool TranslateItems(const std::vector<std::wstring>& items, bool toEn, std::vector<std::wstring>& out) {
    HttpSession hs;
    std::vector<std::wstring> clean;
    for (auto& s : items) { std::wstring t = s; for (auto& c : t) if (c == L'\n' || c == L'\r') c = L' '; clean.push_back(t); }
    if (MsTranslate(hs, clean, toEn, out)) return true;
    std::wstring joined;
    for (auto& t : clean) { joined += t; joined += L'\n'; }
    std::wstring r;
    if (GoogleText(hs, joined, toEn, r)) {
        std::vector<std::wstring> parts; std::wstring cur;
        for (wchar_t c : r) { if (c == L'\n') { parts.push_back(cur); cur.clear(); } else if (c != L'\r') cur += c; }
        if (!cur.empty()) parts.push_back(cur);
        if (parts.size() == items.size()) { out = parts; return true; }
    }
    bool all = true;
    out.assign(items.size(), L"");
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].empty()) continue;
        if (!MyMemoryText(hs, items[i], toEn, out[i])) { out[i] = items[i]; all = false; }
    }
    return all || !out.empty();
}

static bool Translate(const std::wstring& text, std::wstring& out, std::wstring& engine) {
    int cjk, latin; CountScript(text, cjk, latin);
    bool toEn = cjk > latin;
    HttpSession hs;
    std::vector<std::wstring> res;
    auto ch = SplitChunks(text, 6000);
    if (MsTranslate(hs, ch, toEn, res)) {
        out.clear();
        for (size_t i = 0; i < res.size(); i++) {   // 段与段之间的换行可能被翻译吃掉，补回来
            out += res[i];
            if (!ch[i].empty() && ch[i].back() == L'\n' && (res[i].empty() || res[i].back() != L'\n')) out += L'\n';
        }
        if (!out.empty()) { engine = L"微软翻译"; return true; }
    }
    if (GoogleText(hs, text, toEn, out)) { engine = L"Google 翻译"; return true; }
    if (MyMemoryText(hs, text, toEn, out)) { engine = L"MyMemory 翻译"; return true; }
    return false;
}

// ---------------------------------------------------------------- Windows OCR
MIDL_INTERFACE("5b0d3235-4dba-4d44-865e-8f1d0e4fd04d")
IQsMemoryBufferByteAccess : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetBuffer(BYTE** value, UINT32* capacity) = 0;
};

namespace WMO = ABI::Windows::Media::Ocr;
namespace WGI = ABI::Windows::Graphics::Imaging;
namespace WF = ABI::Windows::Foundation;
namespace WFC = ABI::Windows::Foundation::Collections;
namespace WG = ABI::Windows::Globalization;

struct OLine { std::wstring t; float x, y, h, w; };

static ComPtr<WMO::IOcrEngine> MakeEngine(WMO::IOcrEngineStatics* st, WG::ILanguageFactory* lf, const wchar_t* tag) {
    ComPtr<WG::ILanguage> lang;
    if (FAILED(lf->CreateLanguage(HStringReference(tag, (UINT)wcslen(tag)).Get(), &lang))) return nullptr;
    boolean sup = false;
    if (FAILED(st->IsLanguageSupported(lang.Get(), &sup)) || !sup) return nullptr;
    ComPtr<WMO::IOcrEngine> e;
    st->TryCreateFromLanguage(lang.Get(), &e);
    return e;
}

static bool RecognizeBuf(WMO::IOcrEngine* eng, const uint32_t* px, int w, int h, float inv, float yoff, std::vector<OLine>& out) {
    ComPtr<WGI::ISoftwareBitmapFactory> sbf;
    if (FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Imaging_SoftwareBitmap).Get(), IID_PPV_ARGS(&sbf)))) return false;
    ComPtr<WGI::ISoftwareBitmap> sb;
    if (FAILED(sbf->Create(WGI::BitmapPixelFormat_Bgra8, w, h, &sb))) return false;
    {
        ComPtr<WGI::IBitmapBuffer> bb;
        if (FAILED(sb->LockBuffer(WGI::BitmapBufferAccessMode_Write, &bb))) return false;
        WGI::BitmapPlaneDescription pd{};
        bb->GetPlaneDescription(0, &pd);
        ComPtr<WF::IMemoryBuffer> mb; bb.As(&mb);
        ComPtr<WF::IMemoryBufferReference> ref;
        if (!mb || FAILED(mb->CreateReference(&ref))) return false;
        ComPtr<IQsMemoryBufferByteAccess> ba; ref.As(&ba);
        BYTE* data = nullptr; UINT32 cap = 0;
        if (!ba || FAILED(ba->GetBuffer(&data, &cap))) return false;
        for (int y = 0; y < h; y++) {
            uint32_t* d = (uint32_t*)(data + pd.StartIndex + (size_t)y * pd.Stride);
            const uint32_t* s = px + (size_t)y * w;
            for (int x = 0; x < w; x++) d[x] = s[x] | 0xFF000000u;
        }
        ComPtr<WF::IClosable> c;
        if (SUCCEEDED(ref.As(&c))) c->Close();
        if (SUCCEEDED(bb.As(&c))) c->Close();
    }
    ComPtr<WF::IAsyncOperation<WMO::OcrResult*>> op;
    if (FAILED(eng->RecognizeAsync(sb.Get(), &op))) return false;
    ComPtr<WF::IAsyncInfo> info; op.As(&info);
    ABI::Windows::Foundation::AsyncStatus status = ABI::Windows::Foundation::AsyncStatus::Started;
    for (int i = 0; i < 6000; i++) {
        if (FAILED(info->get_Status(&status)) || status != ABI::Windows::Foundation::AsyncStatus::Started) break;
        Sleep(5);
    }
    if (status != ABI::Windows::Foundation::AsyncStatus::Completed) return false;
    ComPtr<WMO::IOcrResult> res;
    if (FAILED(op->GetResults(&res)) || !res) return false;
    ComPtr<WFC::IVectorView<WMO::OcrLine*>> lines;
    if (FAILED(res->get_Lines(&lines))) return false;
    unsigned n = 0; lines->get_Size(&n);
    for (unsigned i = 0; i < n; i++) {
        ComPtr<WMO::IOcrLine> ln;
        if (FAILED(lines->GetAt(i, &ln))) continue;
        HSTRING hs = nullptr; ln->get_Text(&hs);
        UINT32 len = 0; const wchar_t* p = WindowsGetStringRawBuffer(hs, &len);
        OLine L{ std::wstring(p ? p : L"", len), 0, 0, 0, 0 };
        WindowsDeleteString(hs);
        ComPtr<WFC::IVectorView<WMO::OcrWord*>> words;
        float x0 = 1e9f, y0 = 1e9f, y1 = -1e9f, x1 = -1e9f;
        if (SUCCEEDED(ln->get_Words(&words))) {
            unsigned wn = 0; words->get_Size(&wn);
            for (unsigned k = 0; k < wn; k++) {
                ComPtr<WMO::IOcrWord> wd;
                if (FAILED(words->GetAt(k, &wd))) continue;
                WF::Rect rc{};
                wd->get_BoundingRect(&rc);
                x0 = std::min(x0, rc.X); y0 = std::min(y0, rc.Y); y1 = std::max(y1, rc.Y + rc.Height);
                x1 = std::max(x1, rc.X + rc.Width);
            }
        }
        if (y1 < y0) { x0 = 0; y0 = 0; y1 = 0; x1 = 0; }
        L.x = x0 * inv; L.y = y0 * inv + yoff; L.h = (y1 - y0) * inv; L.w = (x1 - x0) * inv;
        out.push_back(std::move(L));
    }
    return true;
}

static bool RowUniform(const Image& im, int y) {
    const uint32_t* r = im.px.data() + (size_t)y * im.w;
    uint32_t f = r[0] & 0xFFFFFF;
    for (int x = 1; x < im.w; x++) if ((r[x] & 0xFFFFFF) != f) return false;
    return true;
}

static std::wstring CleanSpaces(const std::wstring& t) {
    std::wstring o;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == L' ' && i > 0 && i + 1 < t.size() && (IsCjk(t[i - 1]) || IsCjk(t[i + 1]))) continue;
        o += t[i];
    }
    return o;
}
static std::wstring JoinLines(const std::vector<OLine>& L) {
    std::wstring out;
    for (size_t i = 0; i < L.size(); i++) {
        std::wstring t = CleanSpaces(L[i].t);
        if (t.empty()) continue;
        if (out.empty()) { out = t; continue; }
        const OLine& p = L[i - 1];
        wchar_t last = out.back(), first = t[0];
        float gap = L[i].y - (p.y + p.h);
        bool merge = p.h > 0 && gap < p.h * 0.8f && !wcschr(L".!?:;。！？：；\"”)", last) && first >= L'a' && first <= L'z';
        out += merge ? L" " : L"\n";
        out += t;
    }
    return out;
}

static bool OcrWith(WMO::IOcrEngine* eng, UINT32 maxDim, const Image& im, std::vector<OLine>& lines) {
    lines.clear();
    int k = (im.w * 2 <= (int)maxDim && im.w < 2400) ? 2 : 1;   // 小字放大 2 倍识别更准
    int tileH = std::max(64, (int)maxDim / k - 16);
    int y = 0;
    while (y < im.h) {
        int y1 = std::min(im.h, y + tileH);
        if (y1 < im.h) {
            for (int yy = y1; yy > y1 - 300 && yy > y + 64; yy--) if (RowUniform(im, yy)) { y1 = yy; break; }
        }
        int th = y1 - y;
        if (k == 1) {
            if (!RecognizeBuf(eng, im.px.data() + (size_t)y * im.w, im.w, th, 1.f, (float)y, lines)) return false;
        } else {
            Dib a, b;
            if (!a.create(im.w, th) || !b.create(im.w * k, th * k)) return false;
            memcpy(a.px, im.px.data() + (size_t)y * im.w, (size_t)im.w * th * 4);
            SetStretchBltMode(b.dc, HALFTONE); SetBrushOrgEx(b.dc, 0, 0, nullptr);
            StretchBlt(b.dc, 0, 0, b.w, b.h, a.dc, 0, 0, a.w, a.h, SRCCOPY);
            GdiFlush();
            bool ok = RecognizeBuf(eng, b.px, b.w, b.h, 1.f / k, (float)y, lines);
            a.destroy(); b.destroy();
            if (!ok) return false;
        }
        y = y1;
    }
    return true;
}
static std::wstring LinesText(const std::vector<OLine>& L) {
    std::wstring s;
    for (auto& l : L) { s += l.t; s += L'\n'; }
    return s;
}

static bool OcrImageLines(const Image& im, std::vector<OLine>& lines, std::wstring& err) {
    ComPtr<WMO::IOcrEngineStatics> st;
    ComPtr<WG::ILanguageFactory> lf;
    if (FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Media_Ocr_OcrEngine).Get(), IID_PPV_ARGS(&st))) ||
        FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Globalization_Language).Get(), IID_PPV_ARGS(&lf)))) {
        err = L"无法加载 Windows OCR 组件（需要 Windows 10 及以上）。"; return false;
    }
    UINT32 maxDim = 0; st->get_MaxImageDimension(&maxDim);
    if (maxDim < 512) maxDim = 4096;
    auto zh = MakeEngine(st.Get(), lf.Get(), L"zh-Hans-CN");
    if (!zh) zh = MakeEngine(st.Get(), lf.Get(), L"zh-Hans");
    auto en = MakeEngine(st.Get(), lf.Get(), L"en-US");
    if (!en) en = MakeEngine(st.Get(), lf.Get(), L"en-GB");
    if (!zh && !en) {
        ComPtr<WMO::IOcrEngine> any;
        st->TryCreateFromUserProfileLanguages(&any);
        if (!any) { err = L"系统没有安装任何 OCR 语言包。\r\n请到 设置 → 时间和语言 → 语言和区域，给「英语(美国)」或「中文(简体)」添加「光学字符识别」功能。"; return false; }
        if (!OcrWith(any.Get(), maxDim, im, lines)) { err = L"OCR 识别失败。"; return false; }
        return true;
    }
    if (zh) {
        // 先用中文引擎；如果识别出的内容基本是英文，再用英文引擎重识别（英文准确率更高）
        if (!OcrWith(zh.Get(), maxDim, im, lines)) { err = L"OCR 识别失败。"; return false; }
        int cjk, latin; CountScript(LinesText(lines), cjk, latin);
        if (en && cjk * 5 < latin) {
            std::vector<OLine> l2;
            if (OcrWith(en.Get(), maxDim, im, l2) && !l2.empty()) lines.swap(l2);
        }
        return true;
    }
    if (!OcrWith(en.Get(), maxDim, im, lines)) { err = L"OCR 识别失败。"; return false; }
    return true;
}
static bool OcrImage(const Image& im, std::wstring& text, std::wstring& err) {
    std::vector<OLine> lines;
    if (!OcrImageLines(im, lines, err)) return false;
    text = JoinLines(lines);
    return true;
}

// ---------------------------------------------------------------- 翻译窗口
struct TrResult { bool ok; std::wstring text, engine; };
struct TransData { HWND eSrc, eDst, lSrc, lDst, lEng, bRe, bCs, bCd; HFONT font; HBRUSH white; float s; bool autoTr; };
static const wchar_t* kTransClass = L"QuickShotTrans";

static void TranslatePost(HWND h, const std::wstring& text) {
    auto* r = new TrResult{};
    r->ok = Translate(text, r->text, r->engine);
    if (!r->ok) r->text = L"翻译失败：微软翻译、Google、MyMemory 都连不上。请检查网络后点「重新翻译」。";
    if (!PostMessageW(h, WM_TR_DONE, 0, (LPARAM)r)) delete r;
}
static void StartTranslate(Image&& im, bool autoTranslate = true) {
    if (im.w <= 0 || im.h <= 0) return;
    POINT cp; GetCursorPos(&cp);
    float s = DpiScaleAt(cp);
    RECT wa = WorkAreaAt(cp);
    int W = (int)(640 * s), H = (int)(580 * s);
    W = std::min(W, RW(wa)); H = std::min(H, RH(wa));
    HWND h = CreateWindowExW(0, kTransClass, autoTranslate ? L"QuickShot · 识别与翻译" : L"QuickShot · 提取文字", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        wa.left + (RW(wa) - W) / 2, wa.top + (RH(wa) - H) / 2, W, H, nullptr, nullptr, g_inst, (LPVOID)(INT_PTR)(autoTranslate ? 1 : 0));
    if (!h) return;
    SetForegroundWindow(h);
    auto* job = new Image(std::move(im));
    std::thread([h, job, autoTranslate]() {
        RoInitialize(RO_INIT_MULTITHREADED);
        std::wstring text, err;
        bool ok = OcrImage(*job, text, err);
        delete job;
        auto* r = new TrResult{ ok, ok ? text : err, L"" };
        if (!PostMessageW(h, WM_OCR_DONE, 0, (LPARAM)r)) delete r;
        if (ok && !text.empty() && autoTranslate) TranslatePost(h, text);
        RoUninitialize();
    }).detach();
}
static void TransLayout(HWND h, TransData* d) {
    RECT cr; GetClientRect(h, &cr);
    float s = d->s;
    int m = (int)(12 * s), lh = (int)(24 * s), bh = (int)(32 * s), bw = (int)(96 * s);
    int W = cr.right - 2 * m;
    int avail = cr.bottom - m * 4 - lh * 2 - bh;
    int srcH = std::max(40, avail * 2 / 5), dstH = std::max(40, avail - srcH);
    int y = m;
    MoveWindow(d->lSrc, m, y, W, lh, TRUE); y += lh;
    MoveWindow(d->eSrc, m, y, W, srcH, TRUE); y += srcH + m;
    MoveWindow(d->lDst, m, y, W, lh, TRUE); y += lh;
    MoveWindow(d->eDst, m, y, W, dstH, TRUE); y += dstH + m;
    int x = cr.right - m - bw;
    MoveWindow(d->bCd, x, y, bw, bh, TRUE); x -= bw + m / 2;
    MoveWindow(d->bCs, x, y, bw, bh, TRUE); x -= bw + m / 2;
    MoveWindow(d->bRe, x, y, bw, bh, TRUE);
    MoveWindow(d->lEng, m, y + (bh - lh) / 2, std::max(10, x - 2 * m), lh, TRUE);
}
static std::wstring GetText(HWND e) {
    int n = GetWindowTextLengthW(e);
    std::wstring t(n + 1, 0);
    GetWindowTextW(e, &t[0], n + 1);
    t.resize(n);
    return t;
}
static LRESULT CALLBACK TransProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* d = (TransData*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_CREATE: {
        d = new TransData{};
        d->s = GetDpiForWindow(h) / 96.f;
        d->autoTr = ((CREATESTRUCTW*)l)->lpCreateParams != nullptr;
        d->font = MakeFont(d->s, 15);
        d->white = CreateSolidBrush(RGB(255, 255, 255));
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)d);
        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int id) {
            HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, h, (HMENU)(INT_PTR)id, g_inst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)d->font, TRUE);
            return c;
        };
        d->lSrc = mk(L"STATIC", d->autoTr ? L"识别出的原文（可以直接修改，再点「重新翻译」）" : L"识别出的文字（可以直接修改、复制）", SS_LEFT, 0);
        d->eSrc = mk(L"EDIT", L"正在识别文字…", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, 200);
        d->lDst = mk(L"STATIC", L"译文", SS_LEFT, 0);
        d->eDst = mk(L"EDIT", L"", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, 201);
        d->lEng = mk(L"STATIC", L"", SS_LEFT, 0);
        d->bRe = mk(L"BUTTON", d->autoTr ? L"重新翻译" : L"翻译", BS_PUSHBUTTON, 103);
        d->bCs = mk(L"BUTTON", L"复制原文", BS_PUSHBUTTON, 101);
        d->bCd = mk(L"BUTTON", L"复制译文", BS_PUSHBUTTON, 102);
        SendMessageW(d->eSrc, EM_SETLIMITTEXT, 0, 0);
        SendMessageW(d->eDst, EM_SETLIMITTEXT, 0, 0);
        TransLayout(h, d);
        return 0;
    }
    case WM_SIZE: if (d) TransLayout(h, d); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)l; mm->ptMinTrackSize = { 360, 300 }; return 0; }
    case WM_DPICHANGED: {
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, RW(*r), RH(*r), SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        if ((HWND)l == d->eDst) { SetBkColor(dc, RGB(255, 255, 255)); return (LRESULT)d->white; }
        if ((HWND)l == d->lEng) SetTextColor(dc, RGB(120, 120, 120));
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_ERASEBKGND: {
        RECT cr; GetClientRect(h, &cr);
        FillRect((HDC)w, &cr, GetSysColorBrush(COLOR_BTNFACE));
        return 1;
    }
    case WM_OCR_DONE: {
        auto* r = (TrResult*)l;
        SetWindowTextW(d->eSrc, ToCRLF(r->text).c_str());
        if (!r->ok) SetWindowTextW(d->eDst, L"");
        else if (r->text.empty()) SetWindowTextW(d->eDst, L"图片里没有识别到文字。");
        else SetWindowTextW(d->eDst, d->autoTr ? L"正在翻译…" : L"需要译文请点「翻译」。");
        delete r;
        return 0;
    }
    case WM_TR_DONE: {
        auto* r = (TrResult*)l;
        SetWindowTextW(d->eDst, ToCRLF(r->text).c_str());
        SetWindowTextW(d->lEng, r->ok ? (L"由 " + r->engine + L" 提供").c_str() : L"");
        delete r;
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) {
            int id = LOWORD(w);
            if (id == 101) CopyText(h, GetText(d->eSrc));
            else if (id == 102) CopyText(h, GetText(d->eDst));
            else if (id == 103) {
                std::wstring t = GetText(d->eSrc);
                if (!t.empty()) {
                    SetWindowTextW(d->eDst, L"正在翻译…");
                    SetWindowTextW(d->bRe, L"重新翻译");
                    std::thread([h, t]() { TranslatePost(h, t); }).detach();
                }
            }
        }
        return 0;
    case WM_DESTROY:
        if (d) { DeleteObject(d->font); DeleteObject(d->white); delete d; }
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        TrimMemory();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- 钉图窗口
struct PinData { Image im; float z = 1.f; };
static const wchar_t* kPinClass = L"QuickShotPin";

static void PinResize(HWND h, PinData* p) {
    RECT r; GetWindowRect(h, &r);
    int w = std::max(16, (int)(p->im.w * p->z)) + 2, hh = std::max(16, (int)(p->im.h * p->z)) + 2;
    SetWindowPos(h, nullptr, r.left, r.top, w, hh, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(h, nullptr, FALSE);
}
static void CreatePin(Image&& im, int x, int y) {
    if (im.w <= 0 || im.h <= 0) return;
    auto* p = new PinData{ std::move(im), 1.f };
    RECT wa = WorkAreaAt(POINT{ x, y });
    float fit = std::min((float)RH(wa) * 0.9f / p->im.h, (float)RW(wa) * 0.9f / p->im.w);
    if (fit < 1.f) p->z = fit;
    int w = (int)(p->im.w * p->z) + 2, hh = (int)(p->im.h * p->z) + 2;
    x = std::max((int)wa.left, std::min(x - 1, (int)wa.right - w));
    y = std::max((int)wa.top, std::min(y - 1, (int)wa.bottom - hh));
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kPinClass, L"QuickShot 钉图", WS_POPUP,
        x, y, w, hh, nullptr, nullptr, g_inst, p);
    if (!h) { delete p; return; }
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
}
static LRESULT CALLBACK PinProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* p = (PinData*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCCREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        break;
    case WM_NCHITTEST: return HTCAPTION;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT cr; GetClientRect(h, &cr);
        HBRUSH b = CreateSolidBrush(ACCENT); FrameRect(dc, &cr, b); DeleteObject(b);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = p->im.w; bi.bmiHeader.biHeight = -p->im.h; bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(dc, p->z < 1.f ? HALFTONE : COLORONCOLOR); SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchDIBits(dc, 1, 1, cr.right - 2, cr.bottom - 2, 0, 0, p->im.w, p->im.h, p->im.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        float f = GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1.1f : 1.f / 1.1f;
        p->z = std::max(0.05f, std::min(8.f, p->z * f));
        PinResize(h, p);
        return 0;
    }
    case WM_NCLBUTTONDBLCLK: DestroyWindow(h); return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) DestroyWindow(h);
        else if (w == 'C' && GetKeyState(VK_CONTROL) < 0) CopyImage(p->im);
        return 0;
    case WM_NCRBUTTONUP: case WM_CONTEXTMENU: {
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, L"复制\tCtrl+C");
        AppendMenuW(mn, MF_STRING, 2, L"保存…");
        AppendMenuW(mn, MF_STRING, 3, L"识别并翻译");
        AppendMenuW(mn, MF_STRING, 4, L"原始大小");
        AppendMenuW(mn, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(mn, MF_STRING, 5, L"关闭\tEsc / 双击");
        POINT pt; GetCursorPos(&pt);
        int cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
        DestroyMenu(mn);
        if (cmd == 1) CopyImage(p->im);
        else if (cmd == 2) SaveImage(p->im);
        else if (cmd == 3) { Image c = p->im; StartTranslate(std::move(c)); }
        else if (cmd == 4) { p->z = 1.f; PinResize(h, p); }
        else if (cmd == 5) DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY:
        delete p; SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        TrimMemory();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- 长截图（手动滚动拼接）
struct LongCap {
    RECT r{}; int w = 0, h = 0; float s = 1.f;
    std::vector<uint32_t> img; int ih = 0;
    std::vector<uint64_t> prevH, curH; std::vector<char> prevU, curU;
    Dib frame; HWND panel = nullptr; HWND border[4]{}; HFONT font = nullptr;
    int hx0 = 0, hx1 = 0, warm = 3, btnTop = 0; bool full = false;
    std::wstring status;
    std::vector<uint64_t> lastH;   // 上一次抓到的帧（用来判断画面是否已经稳定）
};
static LongCap* g_long;
static const wchar_t* kLongClass = L"QuickShotLong";
static const wchar_t* kBorderClass = L"QuickShotBorder";
static const int kLongMaxH = 40000;

static void HashRows(const uint32_t* px, int w, int h, int x0, int x1, std::vector<uint64_t>& H, std::vector<char>& U) {
    H.resize(h); U.resize(h);
    for (int y = 0; y < h; y++) {
        const uint32_t* row = px + (size_t)y * w;
        uint64_t hv = 1469598103934665603ULL;
        uint32_t first = row[x0] & 0xFFFFFF; bool uni = true;
        for (int x = x0; x < x1; x++) {
            uint32_t v = row[x] & 0xFFFFFF;
            if (v != first) uni = false;
            hv = (hv ^ v) * 1099511628211ULL;
        }
        H[y] = hv; U[y] = uni;
    }
}
static void LongSetStatus(LongCap* L) {
    wchar_t b[256];
    if (L->full) swprintf_s(b, L"已达到最大长度 %d 像素，请点「完成」。", L->ih);
    else swprintf_s(b, L"把鼠标放在绿框里，慢慢向下滚动滚轮\n已拼接：%d × %d", L->w, L->ih);
    L->status = b;
}
static void LongTick() {
    LongCap* L = g_long;
    if (!L || L->full) return;
    if (L->warm > 0) { L->warm--; return; }   // 等截图遮罩完全消失
    HDC sdc = GetDC(nullptr);
    BitBlt(L->frame.dc, 0, 0, L->w, L->h, sdc, L->r.left, L->r.top, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, sdc);
    GdiFlush();
    const int w = L->w, h = L->h;
    if (L->ih == 0) {
        L->img.assign(L->frame.px, L->frame.px + (size_t)w * h);
        L->ih = h;
        HashRows(L->frame.px, w, h, L->hx0, L->hx1, L->prevH, L->prevU);
        LongSetStatus(L);
        InvalidateRect(L->panel, nullptr, FALSE);
        return;
    }
    HashRows(L->frame.px, w, h, L->hx0, L->hx1, L->curH, L->curU);
    if (L->curH == L->prevH) { L->lastH = L->curH; return; }
    // 画面还在变化（滚动动画中、或刚滚动还没重绘完）时先不拼，等连续两帧相同再处理
    if (L->curH != L->lastH) { L->lastH = L->curH; return; }
    const auto& C = L->curH; const auto& P = L->prevH; const auto& U = L->curU;
    int t = 0; while (t < h && C[t] == P[t]) t++;               // 固定的顶部（标题栏等）
    int b = 0; while (b < h - t && C[h - 1 - b] == P[h - 1 - b]) b++; // 固定的底部（输入框等）
    int bandEnd = h - b;
    int bestD = 0, bestM = 0;
    for (int d = 1; d < bandEnd - t; d++) {
        int n = 0, mm = 0;
        for (int i = t; i < bandEnd - d; i++) {
            if (U[i]) continue;
            n++;
            if (C[i] == P[i + d]) mm++;
        }
        if (n >= 6 && mm * 100 >= n * 85 && mm > bestM) { bestM = mm; bestD = d; }
    }
    if (!bestD) return;   // 往回滚、或内容变化但不是滚动：保持参考帧不变
    int d = bestD;
    size_t keep = (size_t)(L->ih - b) * w;
    L->img.resize(keep);
    L->img.insert(L->img.end(), L->frame.px + (size_t)(h - b - d) * w, L->frame.px + (size_t)h * w);
    L->ih += d;
    L->prevH.swap(L->curH); L->prevU.swap(L->curU);
    if (L->ih >= kLongMaxH) L->full = true;
    LongSetStatus(L);
    InvalidateRect(L->panel, nullptr, FALSE);
}
static void LongPaint(HWND h) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    LongCap* L = g_long;
    RECT cr; GetClientRect(h, &cr);
    Dib mem;
    if (L && mem.create(cr.right, cr.bottom)) {
        float s = L->s; int m = (int)(10 * s);
        HBRUSH bg = CreateSolidBrush(RGB(250, 250, 250)); FillRect(mem.dc, &cr, bg); DeleteObject(bg);
        HBRUSH fr = CreateSolidBrush(RGB(210, 210, 210)); FrameRect(mem.dc, &cr, fr);
        HGDIOBJ of = SelectObject(mem.dc, L->font);
        SetBkMode(mem.dc, TRANSPARENT); SetTextColor(mem.dc, RGB(50, 50, 50));
        RECT tr{ m, m, cr.right - m, m + (int)(44 * s) };
        DrawTextW(mem.dc, L->status.c_str(), -1, &tr, DT_LEFT | DT_WORDBREAK);
        RECT pr{ m, tr.bottom + m / 2, cr.right - m, L->btnTop - m };
        FrameRect(mem.dc, &pr, fr);
        InflateRect(&pr, -1, -1);
        if (L->ih > 0 && RW(pr) > 0 && RH(pr) > 0) {
            float sc = (float)RW(pr) / L->w;
            int rows = std::min(L->ih, (int)(RH(pr) / sc));
            int start = L->ih - rows;
            int dh = (int)(rows * sc);
            BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = L->w; bi.bmiHeader.biHeight = -rows; bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(mem.dc, HALFTONE); SetBrushOrgEx(mem.dc, 0, 0, nullptr);
            StretchDIBits(mem.dc, pr.left, pr.top, RW(pr), dh, 0, 0, L->w, rows, L->img.data() + (size_t)start * L->w, &bi, DIB_RGB_COLORS, SRCCOPY);
        }
        DeleteObject(fr);
        SelectObject(mem.dc, of);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem.dc, 0, 0, SRCCOPY);
        mem.destroy();
    }
    EndPaint(h, &ps);
}
static void EndLong(int act) {   // 1 完成复制 2 保存 3 翻译 4 取消
    LongCap* L = g_long;
    if (!L) return;
    g_long = nullptr;
    UnregisterHotKey(g_main, 2);
    KillTimer(L->panel, 1);
    Image im;
    if (act != 4 && L->ih > 0) { im.w = L->w; im.h = L->ih; im.px = std::move(L->img); FixAlpha(im.px); }
    for (HWND b : L->border) if (b) DestroyWindow(b);
    DestroyWindow(L->panel);
    L->frame.destroy();
    DeleteObject(L->font);
    delete L;
    TrimMemory();
    if (im.w <= 0) return;
    if (act == 1) {
        if (CopyImage(im)) {
            wchar_t b[128]; swprintf_s(b, L"长截图 %d × %d 已复制到剪贴板", im.w, im.h);
            Balloon(L"QuickShot", b);
        }
    } else if (act == 2) SaveImage(im);
    else if (act == 3) StartTranslate(std::move(im));
}
static LRESULT CALLBACK LongProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_TIMER: LongTick(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: LongPaint(h); return 0;
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) PostMessageW(h, WM_LONG_END, LOWORD(w), 0);
        return 0;
    case WM_LONG_END: EndLong((int)w); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void StartLong(RECT r) {   // r：屏幕坐标
    if (g_long || RW(r) < 20 || RH(r) < 40) return;
    auto* L = new LongCap();
    L->r = r; L->w = RW(r); L->h = RH(r);
    POINT c{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    L->s = DpiScaleAt(c);
    float s = L->s;
    if (!L->frame.create(L->w, L->h)) { delete L; return; }
    // 计算行指纹时跳过右侧滚动条区域（滚动条滑块会变）
    int sb = (int)(24 * s);
    L->hx0 = L->w > 200 ? (int)(4 * s) : 0;
    L->hx1 = L->w > 200 ? L->w - sb : L->w;
    L->font = MakeFont(s, 13);
    g_long = L;
    LongSetStatus(L);

    int t = std::max(2, (int)(2 * s));
    RECT bs[4] = {
        { r.left - t, r.top - t, r.right + t, r.top },
        { r.left - t, r.bottom, r.right + t, r.bottom + t },
        { r.left - t, r.top, r.left, r.bottom },
        { r.right, r.top, r.right + t, r.bottom } };
    for (int i = 0; i < 4; i++) {
        L->border[i] = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
            kBorderClass, L"", WS_POPUP, bs[i].left, bs[i].top, RW(bs[i]), RH(bs[i]), nullptr, nullptr, g_inst, nullptr);
        SetLayeredWindowAttributes(L->border[i], 0, 255, LWA_ALPHA);
        SetWindowDisplayAffinity(L->border[i], WDA_EXCLUDEFROMCAPTURE);
        ShowWindow(L->border[i], SW_SHOWNOACTIVATE);
    }
    MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
    RECT wa = mi.rcWork;
    int pw = (int)(230 * s), ph = std::max((int)(300 * s), std::min(RH(r), (int)(560 * s)));
    ph = std::min(ph, RH(wa));
    int gap = (int)(8 * s);
    int x = r.right + t + gap;
    if (x + pw > wa.right) { x = r.left - t - gap - pw; if (x < wa.left) x = r.right - pw - gap; }
    int y = std::max((int)wa.top, std::min((int)r.top, (int)wa.bottom - ph));
    L->panel = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kLongClass, L"QuickShot 长截图",
        WS_POPUP | WS_CLIPCHILDREN, x, y, pw, ph, nullptr, nullptr, g_inst, nullptr);
    SetWindowDisplayAffinity(L->panel, WDA_EXCLUDEFROMCAPTURE);
    int m = (int)(10 * s), bh = (int)(32 * s), bw = (pw - 3 * m) / 2;
    int row2 = ph - m - bh, row1 = row2 - (int)(6 * s) - bh;
    L->btnTop = row1;
    struct { const wchar_t* t; int id; int x, y; } bt[] = {
        { L"完成（复制）", 1, m, row1 }, { L"保存", 2, m * 2 + bw, row1 },
        { L"识别翻译", 3, m, row2 }, { L"取消 (Esc)", 4, m * 2 + bw, row2 } };
    for (auto& b : bt) {
        HWND c2 = CreateWindowExW(0, L"BUTTON", b.t, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, b.x, b.y, bw, bh, L->panel, (HMENU)(INT_PTR)b.id, g_inst, nullptr);
        SendMessageW(c2, WM_SETFONT, (WPARAM)L->font, TRUE);
    }
    ShowWindow(L->panel, SW_SHOWNOACTIVATE);
    RegisterHotKey(g_main, 2, MOD_NOREPEAT, VK_ESCAPE);
    SetTimer(L->panel, 1, 40, nullptr);
}

// ---------------------------------------------------------------- 抓屏
static void GrabScreen(Dib& d, int x, int y) {
    HDC sdc = GetDC(nullptr);
    BitBlt(d.dc, 0, 0, d.w, d.h, sdc, x, y, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, sdc);
    GdiFlush();
}

static void StartGif(RECT r);
static bool g_gifMode;   // 当前截图遮罩是在选 GIF 录制区域
static bool g_barAt;     // GIF 模式：「开始录制」按钮放在鼠标松开的位置
static POINT g_barPt;

// ---------------------------------------------------------------- 截图遮罩
struct Anno { int t; std::vector<POINT> p; COLORREF c; int size; std::wstring text; };
struct WinInfo { HWND h; RECT rc; bool kidsDone; std::vector<RECT> kids; };
struct Btn { int id; const wchar_t* label; RECT rc; };

static HWND g_ov;
static int g_vx, g_vy, g_vw, g_vh;   // 遮罩覆盖的屏幕区域（鼠标所在的那块显示器）
static HMONITOR g_mon;
static const UINT_PTR kMonTimer = 7;
static void StartCapture(bool gif = false);
static Dib g_orig, g_dim, g_back;
static float g_s = 1.f;
static HFONT g_font;
static std::vector<WinInfo> g_wins;
static bool g_hasSel, g_hoverValid;
static RECT g_sel, g_hover;
enum { D_NONE, D_NEW, D_MOVE, D_RESIZE, D_DRAW };
static int g_drag, g_rbits;
static POINT g_down;
static RECT g_selDown;
static int g_tool;
static std::vector<Anno> g_annos;
static std::vector<Btn> g_btns;
static RECT g_bar;
static int g_hotBtn;
static const wchar_t* kOvClass = L"QuickShotOverlay";
// 标注颜色 / 粗细
static const COLORREF kColors[6] = { RGB(235, 50, 50), RGB(250, 190, 0), RGB(26, 173, 25), RGB(30, 120, 240), RGB(30, 30, 30), RGB(255, 255, 255) };
static COLORREF g_color = RGB(235, 50, 50);
static int g_size = 1;
struct OptBtn { int kind; int idx; RECT rc; };   // kind 0 = 粗细, 1 = 颜色
static std::vector<OptBtn> g_opts;
static RECT g_optBar;
// 文字输入框
static HWND g_edit;
static HFONT g_editFont;
static POINT g_editPt;
// 原图翻译
static int g_trState;          // 0 关 1 处理中 2 显示译文
static unsigned g_trGen;
static Dib g_trLayer;
static RECT g_trRect;
static std::wstring g_trMsg;

static int PenW(int size) { static const float w[3] = { 2.f, 4.f, 7.f }; return std::max(1, (int)(w[size] * g_s + 0.5f)); }
static int TextPx(int size) { static const float w[3] = { 15.f, 21.f, 30.f }; return (int)(w[size] * g_s + 0.5f); }
static int MosaicR(int size) { static const float w[3] = { 9.f, 15.f, 24.f }; return (int)(w[size] * g_s + 0.5f); }

static RECT MonRectClient(POINT cp) {
    POINT sp{ cp.x + g_vx, cp.y + g_vy };
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(sp, MONITOR_DEFAULTTONEAREST), &mi);
    RECT r = mi.rcMonitor; OffsetRect(&r, -g_vx, -g_vy);
    return r;
}
static BOOL CALLBACK EnumKid(HWND h, LPARAM lp) {
    auto* v = (std::vector<RECT>*)lp;
    if (v->size() > 500) return FALSE;
    if (!IsWindowVisible(h)) return TRUE;
    RECT r; GetWindowRect(h, &r);
    if (RW(r) < 16 || RH(r) < 16) return TRUE;
    OffsetRect(&r, -g_vx, -g_vy);
    v->push_back(r);
    return TRUE;
}
static BOOL CALLBACK EnumTop(HWND h, LPARAM) {
    if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TRANSPARENT) return TRUE;
    int cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked) return TRUE;
    if (ex & WS_EX_LAYERED) {
        BYTE a = 255; DWORD fl = 0; COLORREF k = 0;
        if (GetLayeredWindowAttributes(h, &k, &a, &fl) && (fl & LWA_ALPHA) && a == 0) return TRUE;
    }
    RECT r;
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
    if (RW(r) < 8 || RH(r) < 8) return TRUE;
    OffsetRect(&r, -g_vx, -g_vy);
    g_wins.push_back(WinInfo{ h, r, false, {} });
    return TRUE;
}
static void UpdateHover(POINT p) {
    RECT best{}; bool found = false;
    for (auto& w : g_wins) {
        if (!PtIn(w.rc, p)) continue;
        if (!w.kidsDone) { EnumChildWindows(w.h, EnumKid, (LPARAM)&w.kids); w.kidsDone = true; }
        best = w.rc; found = true;
        long long area = (long long)RW(best) * RH(best);
        for (auto& k : w.kids) {
            RECT kk; IntersectRect(&kk, &k, &w.rc);
            long long a = (long long)RW(kk) * RH(kk);
            if (PtIn(kk, p) && a < area && RW(kk) >= 40 && RH(kk) >= 24) { best = kk; area = a; }
        }
        break;
    }
    RECT mon = MonRectClient(p);
    if (found) IntersectRect(&best, &best, &mon); else best = mon;
    g_hoverValid = !IsRectEmpty(&best);
    if (!EqualRect(&best, &g_hover)) { g_hover = best; InvalidateRect(g_ov, nullptr, FALSE); }
}

static const struct { int id; const wchar_t* label; } kBar[] = {
    { T_RECT, L"矩形" }, { T_ELLIPSE, L"椭圆" }, { T_ARROW, L"箭头" }, { T_PEN, L"画笔" }, { T_TEXT, L"文字" }, { T_MOSAIC, L"马赛克" },
    { -1, nullptr }, { B_UNDO, L"撤销" }, { -1, nullptr },
    { B_LONG, L"长截图" }, { B_EXTRACT, L"提取文字" }, { B_OCR, L"翻译" }, { B_PIN, L"钉图" }, { B_SAVE, L"保存" }, { -1, nullptr },
    { B_CANCEL, L"取消" }, { B_OK, L"完成" } };
static const struct { int id; const wchar_t* label; } kGifBar[] = {
    { B_CANCEL, L"取消" }, { -1, nullptr }, { B_GIF, L"● 开始录制 GIF" } };

static void LayoutOpts() {
    g_opts.clear(); g_optBar = RECT{};
    if (!g_hasSel || !g_tool) return;
    int m = (int)(6 * g_s), cell = (int)(30 * g_s), sep = (int)(12 * g_s);
    int x = m;
    for (int i = 0; i < 3; i++) { g_opts.push_back(OptBtn{ 0, i, { x, m, x + cell, m + cell } }); x += cell; }
    if (g_tool != T_MOSAIC) {
        x += sep;
        for (int i = 0; i < 6; i++) { g_opts.push_back(OptBtn{ 1, i, { x, m, x + cell, m + cell } }); x += cell; }
    }
    int W = x + m, H = cell + 2 * m;
    RECT mon = MonRectClient(POINT{ (g_bar.left + g_bar.right) / 2, (g_bar.top + g_bar.bottom) / 2 });
    int gap = (int)(4 * g_s);
    int bx = g_bar.left, by = g_bar.bottom + gap;
    if (by + H > mon.bottom) by = g_bar.top - gap - H;
    bx = std::max((int)mon.left, std::min(bx, (int)mon.right - W));
    g_optBar = { bx, by, bx + W, by + H };
    for (auto& o : g_opts) OffsetRect(&o.rc, bx, by);
}
static void LayoutBar() {
    HDC dc = g_back.dc;
    HGDIOBJ of = SelectObject(dc, g_font);
    int pad = (int)(9 * g_s), bh = (int)(34 * g_s), sep = (int)(9 * g_s), m = (int)(4 * g_s);
    g_btns.clear();
    int x = m;
    auto add = [&](int id, const wchar_t* label) {
        int w;
        if (id < 0) w = sep;
        else { SIZE sz; GetTextExtentPoint32W(dc, label, (int)wcslen(label), &sz); w = sz.cx + pad * 2; }
        g_btns.push_back(Btn{ id, label, { x, m, x + w, m + bh } });
        x += w;
    };
    if (g_gifMode) for (auto& k : kGifBar) add(k.id, k.label);
    else for (auto& k : kBar) add(k.id, k.label);
    SelectObject(dc, of);
    int W = x + m, H = bh + 2 * m;
    POINT c{ (g_sel.left + g_sel.right) / 2, (g_sel.top + g_sel.bottom) / 2 };
    RECT mon = MonRectClient(c);
    int gap = (int)(6 * g_s), optH = (int)(46 * g_s);
    int bx = g_sel.right - W, by = g_sel.bottom + gap;
    if (by + H + optH > mon.bottom) {
        by = g_sel.top - gap - H;
        if (by - optH < mon.top) by = g_sel.bottom - gap - H;
    }
    if (g_gifMode && g_barAt) {   // 让「开始录制」按钮的中心正好落在鼠标松开处
        for (auto& b : g_btns) if (b.id == B_GIF) {
            bx = g_barPt.x - (b.rc.left + b.rc.right) / 2;
            by = g_barPt.y - (b.rc.top + b.rc.bottom) / 2;
        }
        mon = MonRectClient(g_barPt);
    }
    bx = std::max((int)mon.left, std::min(bx, (int)mon.right - W));
    by = std::max((int)mon.top, std::min(by, (int)mon.bottom - H));
    g_bar = { bx, by, bx + W, by + H };
    for (auto& b : g_btns) OffsetRect(&b.rc, bx, by);
    LayoutOpts();
}
static int BarHit(POINT p) {
    if (!g_hasSel) return 0;
    if (PtIn(g_optBar, p)) return -2;
    if (!PtIn(g_bar, p)) return 0;
    for (auto& b : g_btns) if (b.id > 0 && PtIn(b.rc, p)) return b.id;
    return -1;
}
static int HitEdges(POINT p) {
    int t = (int)(6 * g_s) + 2;
    RECT r = g_sel;
    if (p.x < r.left - t || p.x > r.right + t || p.y < r.top - t || p.y > r.bottom + t) return 0;
    int b = 0;
    if (abs(p.x - r.left) <= t) b |= 1; else if (abs(p.x - r.right) <= t) b |= 2;
    if (abs(p.y - r.top) <= t) b |= 4; else if (abs(p.y - r.bottom) <= t) b |= 8;
    return b;
}

// ---- 马赛克：沿画笔轨迹把经过的方块打成平均色
static float SegDist2(float px, float py, POINT a, POINT b) {
    float dx = (float)(b.x - a.x), dy = (float)(b.y - a.y);
    float L = dx * dx + dy * dy, t = 0;
    if (L > 0) t = std::max(0.f, std::min(1.f, ((px - a.x) * dx + (py - a.y) * dy) / L));
    float x = a.x + t * dx - px, y = a.y + t * dy - py;
    return x * x + y * y;
}
static void MosaicBrush(Dib& dst, int ox, int oy, RECT clip, const Anno& a) {
    int R = MosaicR(a.size), B = std::max(5, (int)(9 * g_s));
    RECT bb{ INT_MAX, INT_MAX, INT_MIN, INT_MIN };
    for (auto& q : a.p) { bb.left = std::min(bb.left, q.x - R); bb.top = std::min(bb.top, q.y - R); bb.right = std::max(bb.right, q.x + R); bb.bottom = std::max(bb.bottom, q.y + R); }
    RECT r;
    if (!IntersectRect(&r, &bb, &clip)) return;
    float R2 = (float)(R + B / 2) * (R + B / 2);
    for (int by = (r.top / B) * B; by < r.bottom; by += B)
        for (int bx = (r.left / B) * B; bx < r.right; bx += B) {
            float cx = bx + B / 2.f, cy = by + B / 2.f;
            bool hit = false;
            if (a.p.size() == 1) hit = SegDist2(cx, cy, a.p[0], a.p[0]) <= R2;
            for (size_t i = 1; i < a.p.size() && !hit; i++) hit = SegDist2(cx, cy, a.p[i - 1], a.p[i]) <= R2;
            if (!hit) continue;
            int x0 = std::max(bx, 0), y0 = std::max(by, 0), x1 = std::min(bx + B, g_vw), y1 = std::min(by + B, g_vh);
            uint32_t sr = 0, sg = 0, sbb = 0, n = 0;
            for (int y = y0; y < y1; y += 2)
                for (int x = x0; x < x1; x += 2) {
                    uint32_t v = g_orig.px[(size_t)y * g_vw + x];
                    sr += (v >> 16) & 255; sg += (v >> 8) & 255; sbb += v & 255; n++;
                }
            if (!n) continue;
            uint32_t col = 0xFF000000u | ((sr / n) << 16) | ((sg / n) << 8) | (sbb / n);
            int fx0 = std::max(bx, (int)r.left), fy0 = std::max(by, (int)r.top);
            int fx1 = std::min(bx + B, (int)r.right), fy1 = std::min(by + B, (int)r.bottom);
            for (int y = fy0; y < fy1; y++) {
                int dy = y - oy; if (dy < 0 || dy >= dst.h) continue;
                uint32_t* row = dst.px + (size_t)dy * dst.w;
                for (int x = fx0; x < fx1; x++) { int dx = x - ox; if (dx >= 0 && dx < dst.w) row[dx] = col; }
            }
        }
}
static Gdiplus::Color GpColor(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
static void DrawAnnos(Dib& dst, int ox, int oy, RECT clip) {
    if (g_annos.empty()) return;
    GdiFlush();
    Gdiplus::Graphics g(dst.dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    g.TranslateTransform((Gdiplus::REAL)-ox, (Gdiplus::REAL)-oy);
    g.SetClip(Gdiplus::Rect(clip.left, clip.top, RW(clip), RH(clip)));
    for (auto& a : g_annos) {
        Gdiplus::Color col = GpColor(a.c);
        Gdiplus::Pen pen(col, (Gdiplus::REAL)PenW(a.size));
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
        if (a.t == T_RECT || a.t == T_ELLIPSE) {
            RECT r = NormRect(a.p[0], a.p[1]);
            if (a.t == T_RECT) g.DrawRectangle(&pen, (Gdiplus::REAL)r.left, (Gdiplus::REAL)r.top, (Gdiplus::REAL)RW(r), (Gdiplus::REAL)RH(r));
            else g.DrawEllipse(&pen, (Gdiplus::REAL)r.left, (Gdiplus::REAL)r.top, (Gdiplus::REAL)RW(r), (Gdiplus::REAL)RH(r));
        } else if (a.t == T_ARROW) {
            Gdiplus::Pen ap(col, (Gdiplus::REAL)PenW(a.size));
            Gdiplus::AdjustableArrowCap cap(3.5f, 3.5f, TRUE);
            ap.SetCustomEndCap(&cap); ap.SetStartCap(Gdiplus::LineCapRound);
            g.DrawLine(&ap, (Gdiplus::REAL)a.p[0].x, (Gdiplus::REAL)a.p[0].y, (Gdiplus::REAL)a.p[1].x, (Gdiplus::REAL)a.p[1].y);
        } else if (a.t == T_PEN) {
            std::vector<Gdiplus::Point> v;
            for (auto& q : a.p) v.emplace_back(q.x, q.y);
            if (v.size() >= 2) g.DrawLines(&pen, v.data(), (INT)v.size());
        } else if (a.t == T_TEXT) {
            Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
            Gdiplus::Font font(&ff, (Gdiplus::REAL)TextPx(a.size), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush br(col);
            Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
            fmt.SetFormatFlags(fmt.GetFormatFlags() | Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
            // 逐行画，行高和编辑框一致
            int lh = (int)(TextPx(a.size) * 1.33f + 0.5f);
            size_t s = 0; int line = 0;
            while (s <= a.text.size()) {
                size_t e = a.text.find(L'\n', s);
                std::wstring ln = a.text.substr(s, e == std::wstring::npos ? std::wstring::npos : e - s);
                if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                g.DrawString(ln.c_str(), -1, &font, Gdiplus::PointF((Gdiplus::REAL)a.p[0].x, (Gdiplus::REAL)(a.p[0].y + line * lh + TextPx(a.size) * 0.12f)), &fmt, &br);
                if (e == std::wstring::npos) break;
                s = e + 1; line++;
            }
        } else if (a.t == T_MOSAIC) {
            g.Flush(Gdiplus::FlushIntentionSync); GdiFlush();
            MosaicBrush(dst, ox, oy, clip, a);
        }
    }
    g.Flush(Gdiplus::FlushIntentionSync);
}
static void FillR(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
static void RoundFill(HDC dc, RECT r, int rad, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, rad, rad);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b);
}
static void PaintBar(HDC dc) {
    RoundFill(dc, g_bar, (int)(10 * g_s), RGB(255, 255, 255));
    HGDIOBJ of = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    for (auto& b : g_btns) {
        if (b.id < 0) {
            int mx = (b.rc.left + b.rc.right) / 2, in = (int)(9 * g_s);
            FillR(dc, RECT{ mx, b.rc.top + in, mx + 1, b.rc.bottom - in }, RGB(220, 220, 220));
            continue;
        }
        bool active = b.id == g_tool || (b.id == B_OCR && g_trState != 0);
        if (active || b.id == g_hotBtn) {
            RECT r = b.rc; InflateRect(&r, -(int)(2 * g_s), -(int)(2 * g_s));
            RoundFill(dc, r, (int)(6 * g_s), active ? RGB(222, 244, 226) : RGB(236, 236, 236));
        }
        COLORREF c = RGB(40, 40, 40);
        if (active || b.id == B_OK) c = ACCENT;
        if (b.id == B_GIF) c = RGB(220, 40, 40);
        if (b.id == B_UNDO && g_annos.empty()) c = RGB(175, 175, 175);
        SetTextColor(dc, c);
        RECT r = b.rc;
        const wchar_t* label = (b.id == B_OCR && g_trState == 1) ? L"翻译中" : (b.id == B_OCR && g_trState == 2) ? L"原文" : b.label;
        DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, of);
    if (!g_opts.empty()) {
        RoundFill(dc, g_optBar, (int)(8 * g_s), RGB(255, 255, 255));
        for (auto& o : g_opts) {
            int cx = (o.rc.left + o.rc.right) / 2, cy = (o.rc.top + o.rc.bottom) / 2;
            if (o.kind == 0) {
                int rr = (int)((3 + o.idx * 2.5f) * g_s);
                COLORREF c = o.idx == g_size ? ACCENT : RGB(150, 150, 150);
                HBRUSH b = CreateSolidBrush(c); HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN));
                Ellipse(dc, cx - rr, cy - rr, cx + rr + 1, cy + rr + 1);
                SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b);
            } else {
                int h = (int)(9 * g_s);
                RECT r{ cx - h, cy - h, cx + h, cy + h };
                if (kColors[o.idx] == g_color) { RECT f = r; InflateRect(&f, (int)(3 * g_s), (int)(3 * g_s)); FillR(dc, f, RGB(120, 120, 120)); RECT w2 = r; InflateRect(&w2, (int)(1.5f * g_s), (int)(1.5f * g_s)); FillR(dc, w2, RGB(255, 255, 255)); }
                else { RECT f = r; InflateRect(&f, 1, 1); FillR(dc, f, RGB(210, 210, 210)); }
                FillR(dc, r, kColors[o.idx]);
            }
        }
    }
}
static void Pill(HDC b, RECT anchor, const wchar_t* text, bool inside) {
    HGDIOBJ of = SelectObject(b, g_font);
    SIZE sz; GetTextExtentPoint32W(b, text, (int)wcslen(text), &sz);
    int pw = sz.cx + (int)(16 * g_s), ph = sz.cy + (int)(8 * g_s);
    int lx = anchor.left + (inside ? (int)(8 * g_s) : 0), ly = inside ? anchor.top + (int)(8 * g_s) : anchor.top;
    RECT lr{ lx, ly, lx + pw, ly + ph };
    RoundFill(b, lr, (int)(6 * g_s), RGB(40, 40, 40));
    SetBkMode(b, TRANSPARENT); SetTextColor(b, RGB(255, 255, 255));
    DrawTextW(b, text, -1, &lr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(b, of);
}
static void PaintOverlay(HDC hdc, RECT rc) {
    HDC b = g_back.dc;
    BitBlt(b, rc.left, rc.top, RW(rc), RH(rc), g_dim.dc, rc.left, rc.top, SRCCOPY);
    RECT show{}; bool has = false;
    if (g_hasSel || g_drag == D_NEW) { show = g_sel; has = RW(show) > 0 && RH(show) > 0; }
    else if (g_hoverValid) { show = g_hover; has = true; }
    if (has) {
        RECT x;
        if (IntersectRect(&x, &show, &rc)) {
            if (g_hasSel && g_trState == 2 && g_trLayer.dc)
                BitBlt(b, x.left, x.top, RW(x), RH(x), g_trLayer.dc, x.left - g_sel.left, x.top - g_sel.top, SRCCOPY);
            else
                BitBlt(b, x.left, x.top, RW(x), RH(x), g_orig.dc, x.left, x.top, SRCCOPY);
        }
        if (g_hasSel && !g_annos.empty()) {
            RECT clip;
            if (IntersectRect(&clip, &g_sel, &rc)) DrawAnnos(g_back, 0, 0, clip);
        }
        int t = std::max(1, (int)(2 * g_s));
        FillR(b, RECT{ show.left - t, show.top - t, show.right + t, show.top }, ACCENT);
        FillR(b, RECT{ show.left - t, show.bottom, show.right + t, show.bottom + t }, ACCENT);
        FillR(b, RECT{ show.left - t, show.top, show.left, show.bottom }, ACCENT);
        FillR(b, RECT{ show.right, show.top, show.right + t, show.bottom }, ACCENT);
        if (g_hasSel) {
            int hs = std::max(3, (int)(3 * g_s));
            int xs[3] = { (int)show.left, (int)(show.left + show.right) / 2, (int)show.right };
            int ys[3] = { (int)show.top, (int)(show.top + show.bottom) / 2, (int)show.bottom };
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
                if (i == 1 && j == 1) continue;
                FillR(b, RECT{ xs[i] - hs, ys[j] - hs, xs[i] + hs, ys[j] + hs }, ACCENT);
            }
        }
        // 尺寸标签
        wchar_t buf[64]; swprintf_s(buf, L"%d × %d", RW(show), RH(show));
        HGDIOBJ of = SelectObject(b, g_font);
        SIZE sz; GetTextExtentPoint32W(b, buf, (int)wcslen(buf), &sz);
        SelectObject(b, of);
        int ph = sz.cy + (int)(8 * g_s);
        RECT mon = MonRectClient(POINT{ show.left, show.top });
        int ly = show.top - ph - (int)(6 * g_s);
        if (ly < mon.top) ly = show.top + (int)(6 * g_s);
        Pill(b, RECT{ std::max((int)mon.left, (int)show.left), ly, 0, 0 }, buf, false);
        if (g_hasSel && g_trState == 1) Pill(b, g_sel, L"正在识别并翻译…", true);
        else if (g_hasSel && !g_trMsg.empty()) Pill(b, g_sel, g_trMsg.c_str(), true);
        if (g_hasSel && g_drag != D_NEW) PaintBar(b);
    }
    BitBlt(hdc, rc.left, rc.top, RW(rc), RH(rc), b, rc.left, rc.top, SRCCOPY);
}

// ---- 文字标注输入框
static void FitEdit() {
    if (!g_edit) return;
    std::wstring t = GetText(g_edit);
    if (t.empty()) t = L"  ";
    HDC dc = GetDC(g_edit);
    HGDIOBJ of = SelectObject(dc, g_editFont);
    RECT r{ 0, 0, 0, 0 };
    std::wstring m = t + L"  ";
    DrawTextW(dc, m.c_str(), -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_EXPANDTABS);
    SelectObject(dc, of);
    ReleaseDC(g_edit, dc);
    int w = std::max((int)(40 * g_s), RW(r) + (int)(6 * g_s));
    int h = RH(r) + (int)(4 * g_s);
    w = std::min(w, (int)(g_sel.right - g_editPt.x));
    SetWindowPos(g_edit, nullptr, 0, 0, std::max(10, w), h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static void CommitText() {
    if (!g_edit) return;
    std::wstring t = GetText(g_edit);
    HWND e = g_edit; g_edit = nullptr;
    DestroyWindow(e);
    if (g_editFont) { DeleteObject(g_editFont); g_editFont = nullptr; }
    bool blank = true;
    for (wchar_t c : t) if (c != L' ' && c != L'\r' && c != L'\n') { blank = false; break; }
    if (!blank) {
        std::wstring clean; for (wchar_t c : t) if (c != L'\r') clean += c;
        g_annos.push_back(Anno{ T_TEXT, { g_editPt }, g_color, g_size, clean });
    }
    if (g_ov) { SetFocus(g_ov); InvalidateRect(g_ov, nullptr, FALSE); }
}
static void StartTextEdit(POINT p) {
    CommitText();
    g_editPt = p;
    g_editFont = CreateFontW(-TextPx(g_size), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOHSCROLL | ES_AUTOVSCROLL | ES_WANTRETURN,
        p.x, p.y, (int)(40 * g_s), TextPx(g_size) + (int)(10 * g_s), g_ov, (HMENU)300, g_inst, nullptr);
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    SendMessageW(g_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    FitEdit();
    SetFocus(g_edit);
}

// ---- 原图翻译
struct Para { RECT rc; std::wstring text; float lineH; };
struct InplaceResult { unsigned gen; bool ok; std::wstring err; std::vector<Para> paras; std::vector<std::wstring> tr; };

static std::vector<Para> GroupParas(std::vector<OLine> lines) {
    std::sort(lines.begin(), lines.end(), [](const OLine& a, const OLine& b) { return a.y < b.y; });
    std::vector<Para> ps;
    std::vector<int> lastX, lastR;
    for (auto& l : lines) {
        std::wstring t = CleanSpaces(l.t);
        if (t.empty() || l.h <= 0) continue;
        RECT r{ (LONG)l.x, (LONG)l.y, (LONG)(l.x + l.w + 0.5f), (LONG)(l.y + l.h + 0.5f) };
        bool joined = false;
        for (int k = (int)ps.size() - 1; k >= 0 && k >= (int)ps.size() - 3; k--) {
            Para& p = ps[k];
            float gap = l.y - p.rc.bottom;
            float ratio = l.h / p.lineH;
            bool overlapX = r.left < p.rc.right && r.right > p.rc.left;
            // 上一行以句号等结尾、或上一行明显没写满（标题、段落末行）：另起一段
            wchar_t last = p.text.back(), first = t[0];
            bool ended = wcschr(L".!?:;。！？：；", last) != nullptr;
            bool shortLine = lastR[k] < std::max((int)p.rc.right, (int)r.right) - p.lineH * 2.5f;
            if (!ended && !shortLine && gap > -p.lineH * 0.3f && gap < p.lineH * 0.9f && ratio > 0.7f && ratio < 1.45f && overlapX && abs((int)r.left - lastX[k]) < p.lineH * 2.5f) {
                if (last == L'-' && first >= L'a' && first <= L'z') p.text.pop_back();
                else if (!IsCjk(last) && !IsCjk(first)) p.text += L' ';
                p.text += t;
                UnionRect(&p.rc, &p.rc, &r);
                p.lineH = (p.lineH + l.h) / 2;
                lastX[k] = r.left; lastR[k] = r.right;
                joined = true;
                break;
            }
        }
        if (!joined) { ps.push_back(Para{ r, t, l.h }); lastX.push_back(r.left); lastR.push_back(r.right); }
    }
    return ps;
}
static uint32_t ColorDist(uint32_t a, uint32_t b) {
    int dr = (int)((a >> 16) & 255) - (int)((b >> 16) & 255), dg = (int)((a >> 8) & 255) - (int)((b >> 8) & 255), db = (int)(a & 255) - (int)(b & 255);
    return (uint32_t)(dr * dr + dg * dg + db * db);
}
static uint32_t BorderColor(const Dib& d, RECT r) {   // 矩形边框上出现最多的颜色（量化后统计）
    std::unordered_map<uint32_t, int> cnt;
    auto add = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= d.w || y >= d.h) return;
        cnt[d.px[(size_t)y * d.w + x] & 0xF8F8F8]++;
    };
    for (int x = r.left; x < r.right; x++) { add(x, r.top); add(x, r.bottom - 1); }
    for (int y = r.top; y < r.bottom; y++) { add(r.left, y); add(r.right - 1, y); }
    uint32_t best = 0xFFFFFF; int bn = -1;
    for (auto& kv : cnt) if (kv.second > bn) { bn = kv.second; best = kv.first; }
    // 用这个量化色对应的真实像素均值
    uint64_t sr = 0, sg = 0, sb = 0, n = 0;
    auto acc = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= d.w || y >= d.h) return;
        uint32_t v = d.px[(size_t)y * d.w + x];
        if ((v & 0xF8F8F8) != best) return;
        sr += (v >> 16) & 255; sg += (v >> 8) & 255; sb += v & 255; n++;
    };
    for (int x = r.left; x < r.right; x++) { acc(x, r.top); acc(x, r.bottom - 1); }
    for (int y = r.top; y < r.bottom; y++) { acc(r.left, y); acc(r.right - 1, y); }
    if (!n) return best;
    return (uint32_t)(((sr / n) << 16) | ((sg / n) << 8) | (sb / n));
}
static uint32_t TextColor(const Dib& d, RECT r, uint32_t bg) {
    uint32_t farD = 0; uint32_t farC = bg;
    for (int y = std::max(0, (int)r.top); y < std::min(d.h, (int)r.bottom); y++)
        for (int x = std::max(0, (int)r.left); x < std::min(d.w, (int)r.right); x++) {
            uint32_t v = d.px[(size_t)y * d.w + x] & 0xFFFFFF, dd = ColorDist(v, bg);
            if (dd > farD) { farD = dd; farC = v; }
        }
    if (farD < 2000) {   // 对比度太低：按背景亮度选黑或白
        int lum = (int)(((bg >> 16) & 255) * 3 + ((bg >> 8) & 255) * 6 + (bg & 255)) / 10;
        return lum > 128 ? 0x202020 : 0xF0F0F0;
    }
    uint64_t sr = 0, sg = 0, sb = 0, n = 0;
    for (int y = std::max(0, (int)r.top); y < std::min(d.h, (int)r.bottom); y++)
        for (int x = std::max(0, (int)r.left); x < std::min(d.w, (int)r.right); x++) {
            uint32_t v = d.px[(size_t)y * d.w + x] & 0xFFFFFF;
            if (ColorDist(v, farC) * 4 < farD) { sr += (v >> 16) & 255; sg += (v >> 8) & 255; sb += v & 255; n++; }
        }
    return n ? (uint32_t)(((sr / n) << 16) | ((sg / n) << 8) | (sb / n)) : farC;
}
static void BuildTrLayer(const InplaceResult& r) {
    g_trLayer.create(RW(g_sel), RH(g_sel));
    BitBlt(g_trLayer.dc, 0, 0, g_trLayer.w, g_trLayer.h, g_orig.dc, g_sel.left, g_sel.top, SRCCOPY);
    GdiFlush();
    struct Job { RECT box; uint32_t bg, fg; float fs; std::wstring t; };
    std::vector<Job> jobs;
    for (size_t i = 0; i < r.paras.size() && i < r.tr.size(); i++) {
        const Para& p = r.paras[i];
        if (r.tr[i].empty() || r.tr[i] == p.text) continue;
        int pad = std::max(2, (int)(p.lineH * 0.2f));
        RECT box = p.rc; InflateRect(&box, pad, pad);
        RECT all{ 0, 0, g_trLayer.w, g_trLayer.h };
        IntersectRect(&box, &box, &all);
        uint32_t bg = BorderColor(g_trLayer, box);
        uint32_t fg = TextColor(g_trLayer, p.rc, bg);
        jobs.push_back(Job{ box, bg, fg, p.lineH * 0.78f, r.tr[i] });
    }
    Gdiplus::Graphics g(g_trLayer.dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
    Gdiplus::StringFormat fmt;
    fmt.SetTrimming(Gdiplus::StringTrimmingNone);
    for (auto& j : jobs) {
        Gdiplus::RectF lay((Gdiplus::REAL)j.box.left, (Gdiplus::REAL)j.box.top, (Gdiplus::REAL)RW(j.box), 100000.f);
        float fs = std::max(9.f, j.fs);
        Gdiplus::RectF need;
        for (int it = 0; it < 12; it++) {
            Gdiplus::Font f(&ff, fs, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            g.MeasureString(j.t.c_str(), -1, &f, lay, &fmt, &need);
            if (need.Height <= RH(j.box) + 1 || fs <= 9.f) break;
            fs = std::max(9.f, fs * 0.9f);
        }
        RECT fill = j.box;
        if (need.Height > RH(fill)) fill.bottom = std::min((LONG)g_trLayer.h, (LONG)(fill.top + need.Height + 0.5f));
        Gdiplus::SolidBrush bgb(Gdiplus::Color(255, (j.bg >> 16) & 255, (j.bg >> 8) & 255, j.bg & 255));
        g.FillRectangle(&bgb, (INT)fill.left, (INT)fill.top, RW(fill), RH(fill));
        Gdiplus::Font f(&ff, fs, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush fgb(Gdiplus::Color(255, (j.fg >> 16) & 255, (j.fg >> 8) & 255, j.fg & 255));
        float yoff = std::max(0.f, (RH(fill) - need.Height) / 2);
        Gdiplus::RectF dr((Gdiplus::REAL)fill.left, fill.top + yoff, (Gdiplus::REAL)RW(fill), (Gdiplus::REAL)RH(fill));
        g.DrawString(j.t.c_str(), -1, &f, dr, &fmt, &fgb);
    }
    g.Flush(Gdiplus::FlushIntentionSync);
}
static void CancelTranslate() {
    if (g_trState == 0 && !g_trLayer.dc) return;
    g_trState = 0; g_trGen++; g_trLayer.destroy(); g_trMsg.clear();
}
static void ToggleTranslate() {
    g_trMsg.clear();
    if (g_trState == 2) { g_trState = 0; InvalidateRect(g_ov, nullptr, FALSE); return; }
    if (g_trState == 1) return;
    if (g_trLayer.dc && EqualRect(&g_trRect, &g_sel)) { g_trState = 2; InvalidateRect(g_ov, nullptr, FALSE); return; }
    g_trLayer.destroy();
    g_trState = 1; g_trRect = g_sel;
    unsigned gen = ++g_trGen;
    auto* im = new Image();
    im->w = RW(g_sel); im->h = RH(g_sel); im->px.resize((size_t)im->w * im->h);
    for (int y = 0; y < im->h; y++) memcpy(&im->px[(size_t)y * im->w], g_orig.px + (size_t)(g_sel.top + y) * g_vw + g_sel.left, (size_t)im->w * 4);
    HWND ov = g_ov;
    InvalidateRect(g_ov, nullptr, FALSE);
    std::thread([ov, gen, im]() {
        RoInitialize(RO_INIT_MULTITHREADED);
        auto* r = new InplaceResult{ gen, false };
        std::vector<OLine> lines; std::wstring err;
        if (!OcrImageLines(*im, lines, err)) r->err = err;
        else {
            r->paras = GroupParas(lines);
            int cjk = 0, latin = 0;
            for (auto& p : r->paras) { int c, l; CountScript(p.text, c, l); cjk += c; latin += l; }
            bool toEn = cjk > latin;
            std::vector<std::wstring> items;   // 只翻需要翻的段落，其余留空
            std::vector<int> idx;
            for (size_t i = 0; i < r->paras.size(); i++) {
                int c, l; CountScript(r->paras[i].text, c, l);
                if (toEn ? (c > 0 && c >= l / 3) : (l >= 2 && l > c)) { items.push_back(r->paras[i].text); idx.push_back((int)i); }
            }
            r->tr.assign(r->paras.size(), L"");
            if (items.empty()) r->err = L"没有识别到需要翻译的文字";
            else {
                std::vector<std::wstring> out;
                if (TranslateItems(items, toEn, out)) {
                    for (size_t k = 0; k < idx.size() && k < out.size(); k++) r->tr[idx[k]] = out[k];
                    r->ok = true;
                } else r->err = L"翻译失败（网络不通，三个翻译服务都连不上）";
            }
        }
        delete im;
        if (!PostMessageW(ov, WM_INPLACE_DONE, 0, (LPARAM)r)) delete r;
        RoUninitialize();
    }).detach();
}

static Image RenderSel(bool withAnnos = true, bool withTr = true) {
    Image im;
    Dib d;
    if (!d.create(RW(g_sel), RH(g_sel))) return im;
    if (withTr && g_trState == 2 && g_trLayer.dc) BitBlt(d.dc, 0, 0, d.w, d.h, g_trLayer.dc, 0, 0, SRCCOPY);
    else BitBlt(d.dc, 0, 0, d.w, d.h, g_orig.dc, g_sel.left, g_sel.top, SRCCOPY);
    if (withAnnos) DrawAnnos(d, g_sel.left, g_sel.top, g_sel);
    GdiFlush();
    im.w = d.w; im.h = d.h;
    im.px.assign(d.px, d.px + (size_t)d.w * d.h);
    FixAlpha(im.px);
    d.destroy();
    return im;
}
static void CloseOverlay() {
    if (!g_ov) return;
    if (g_edit) { DestroyWindow(g_edit); g_edit = nullptr; }
    if (g_editFont) { DeleteObject(g_editFont); g_editFont = nullptr; }
    HWND h = g_ov; g_ov = nullptr;
    DestroyWindow(h);
    g_orig.destroy(); g_dim.destroy(); g_back.destroy();
    CancelTranslate();
    std::vector<WinInfo>().swap(g_wins);
    std::vector<Anno>().swap(g_annos);
    g_btns.clear(); g_opts.clear(); g_optBar = RECT{};
    if (g_font) { DeleteObject(g_font); g_font = nullptr; }
    g_hasSel = false; g_drag = D_NONE; g_tool = 0; g_hotBtn = 0; g_hoverValid = false;
    g_hover = RECT{}; g_gifMode = false; g_barAt = false;
    TrimMemory();
}
static void ResetSel() {
    CommitText();
    CancelTranslate();
    g_hasSel = false; g_annos.clear(); g_tool = 0; g_sel = RECT{}; g_opts.clear(); g_optBar = RECT{};
    POINT p; GetCursorPos(&p); p.x -= g_vx; p.y -= g_vy;
    g_hover = RECT{}; UpdateHover(p);
    InvalidateRect(g_ov, nullptr, FALSE);
}
static void DoAction(int id) {
    CommitText();
    if (g_gifMode) {   // GIF 选区模式只有「开始录制」和「取消」
        if (id == B_OK) id = B_GIF;
        if (id == B_GIF) { RECT scr = g_sel; OffsetRect(&scr, g_vx, g_vy); CloseOverlay(); StartGif(scr); return; }
        if (id != B_CANCEL) return;
    }
    if (id >= T_RECT && id <= T_MOSAIC) { g_tool = (g_tool == id) ? 0 : id; LayoutOpts(); InvalidateRect(g_ov, nullptr, FALSE); return; }
    if (id == B_UNDO) { if (!g_annos.empty()) g_annos.pop_back(); InvalidateRect(g_ov, nullptr, FALSE); return; }
    if (id == B_OCR) { ToggleTranslate(); return; }
    if (id == B_CANCEL) { CloseOverlay(); return; }
    RECT scr = g_sel; OffsetRect(&scr, g_vx, g_vy);
    if (id == B_LONG) { CloseOverlay(); StartLong(scr); return; }
    if (id == B_EXTRACT) { Image im = RenderSel(false, false); CloseOverlay(); StartTranslate(std::move(im), false); return; }
    Image im = RenderSel();
    CloseOverlay();
    if (id == B_OK) CopyImage(im);
    else if (id == B_SAVE) SaveImage(im);
    else if (id == B_PIN) CreatePin(std::move(im), scr.left, scr.top);
}
static void OnOpt(POINT p) {
    for (auto& o : g_opts) {
        if (!PtIn(o.rc, p)) continue;
        if (o.kind == 0) g_size = o.idx; else g_color = kColors[o.idx];
        if (g_edit) {   // 正在输入文字：立即更新字号和颜色
            HFONT nf = CreateFontW(-TextPx(g_size), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
            SendMessageW(g_edit, WM_SETFONT, (WPARAM)nf, TRUE);
            if (g_editFont) DeleteObject(g_editFont);
            g_editFont = nf; FitEdit(); InvalidateRect(g_edit, nullptr, TRUE); SetFocus(g_edit);
        }
        InvalidateRect(g_ov, nullptr, FALSE);
        return;
    }
}
static LPCWSTR CursorFor(POINT p) {
    if (!g_hasSel || g_drag == D_NEW || g_drag == D_DRAW) return IDC_CROSS;
    if (g_drag == D_MOVE) return IDC_SIZEALL;
    int e = g_drag == D_RESIZE ? g_rbits : 0;
    if (!e) {
        if (BarHit(p) != 0) return IDC_HAND;
        if (g_tool == T_TEXT && PtIn(g_sel, p)) return IDC_IBEAM;
        if (g_tool && PtIn(g_sel, p)) return IDC_CROSS;
        e = HitEdges(p);
    }
    if (e == 5 || e == 10) return IDC_SIZENWSE;
    if (e == 6 || e == 9) return IDC_SIZENESW;
    if (e == 1 || e == 2) return IDC_SIZEWE;
    if (e == 4 || e == 8) return IDC_SIZENS;
    if (PtIn(g_sel, p)) return IDC_SIZEALL;
    return IDC_ARROW;
}
static POINT ClampPt(POINT p, const RECT& r) {
    p.x = std::max((LONG)r.left, std::min(p.x, (LONG)r.right));
    p.y = std::max((LONG)r.top, std::min(p.y, (LONG)r.bottom));
    return p;
}
static void OnDown(POINT p) {
    if (g_hasSel) {
        int b = BarHit(p);
        if (b == -2) { OnOpt(p); return; }
        CommitText();
        if (b > 0) { DoAction(b); return; }
        if (b < 0) return;
        if (g_tool == T_TEXT && PtIn(g_sel, p)) { StartTextEdit(p); return; }
        SetCapture(g_ov);
        if (g_tool && PtIn(g_sel, p)) { g_annos.push_back(Anno{ g_tool, { p, p }, g_color, g_size, L"" }); g_drag = D_DRAW; return; }
        int e = HitEdges(p);
        if (e) { g_drag = D_RESIZE; g_rbits = e; g_down = p; g_selDown = g_sel; return; }
        if (PtIn(g_sel, p)) { g_drag = D_MOVE; g_down = p; g_selDown = g_sel; return; }
        ReleaseCapture();
        return;
    }
    SetCapture(g_ov);
    g_drag = D_NEW; g_down = p; g_sel = RECT{ p.x, p.y, p.x, p.y };
}
static void OnMove(POINT p) {
    RECT all{ 0, 0, g_vw, g_vh };
    if (g_drag == D_NEW) {
        g_sel = NormRect(g_down, ClampPt(p, all));
        InvalidateRect(g_ov, nullptr, FALSE);
    } else if (g_drag == D_MOVE || g_drag == D_RESIZE) {
        if (g_drag == D_MOVE) {
            int dx = p.x - g_down.x, dy = p.y - g_down.y;
            dx = std::max((int)-g_selDown.left, std::min(dx, g_vw - (int)g_selDown.right));
            dy = std::max((int)-g_selDown.top, std::min(dy, g_vh - (int)g_selDown.bottom));
            g_sel = g_selDown; OffsetRect(&g_sel, dx, dy);
        } else {
            POINT q = ClampPt(p, all);
            int dx = q.x - g_down.x, dy = q.y - g_down.y;
            RECT r = g_selDown;
            if (g_rbits & 1) r.left += dx; if (g_rbits & 2) r.right += dx;
            if (g_rbits & 4) r.top += dy; if (g_rbits & 8) r.bottom += dy;
            g_sel = NormRect(POINT{ r.left, r.top }, POINT{ r.right, r.bottom });
            if (RW(g_sel) < 1) g_sel.right = g_sel.left + 1;
            if (RH(g_sel) < 1) g_sel.bottom = g_sel.top + 1;
        }
        if (!EqualRect(&g_sel, &g_trRect)) CancelTranslate();   // 选区变了，译文作废
        if (g_gifMode) { g_barAt = true; g_barPt = p; }
        LayoutBar(); InvalidateRect(g_ov, nullptr, FALSE);
    } else if (g_drag == D_DRAW) {
        Anno& a = g_annos.back();
        RECT in{ g_sel.left, g_sel.top, g_sel.right - 1, g_sel.bottom - 1 };
        POINT q = ClampPt(p, in);
        if (a.t == T_PEN || a.t == T_MOSAIC) {
            int minStep = a.t == T_MOSAIC ? std::max(2, (int)(4 * g_s)) : 1;
            if (abs(a.p.back().x - q.x) >= minStep || abs(a.p.back().y - q.y) >= minStep) a.p.push_back(q);
        } else a.p[1] = q;
        InvalidateRect(g_ov, nullptr, FALSE);
    } else if (!g_hasSel) {
        UpdateHover(p);
    } else {
        int hb = BarHit(p); if (hb < 0) hb = 0;
        if (hb != g_hotBtn) { g_hotBtn = hb; InvalidateRect(g_ov, &g_bar, FALSE); }
    }
}
static void OnUp(POINT p) {
    int d = g_drag; g_drag = D_NONE;
    ReleaseCapture();
    if (g_gifMode && (d == D_NEW || d == D_MOVE || d == D_RESIZE)) { g_barAt = true; g_barPt = p; }
    if (d == D_NEW) {
        if (RW(g_sel) < 5 && RH(g_sel) < 5) {
            if (g_hoverValid) g_sel = g_hover; else { g_sel = RECT{}; InvalidateRect(g_ov, nullptr, FALSE); return; }
        } else if (RW(g_sel) < 2 || RH(g_sel) < 2) { g_sel = RECT{}; InvalidateRect(g_ov, nullptr, FALSE); return; }
        g_hasSel = true; LayoutBar();
    } else if (d == D_DRAW) {
        Anno& a = g_annos.back();
        if (a.t == T_PEN) { if (a.p.size() < 2) a.p.push_back(POINT{ a.p[0].x + 1, a.p[0].y }); }
        else if (a.t == T_MOSAIC) {}
        else if (abs(a.p[1].x - a.p[0].x) < 3 && abs(a.p[1].y - a.p[0].y) < 3) g_annos.pop_back();
    } else if (d == D_MOVE || d == D_RESIZE) {
        LayoutBar();
    }
    InvalidateRect(g_ov, nullptr, FALSE);
}
static void NudgeSel(int dx, int dy, bool grow) {
    if (!g_hasSel) return;
    RECT r = g_sel;
    if (grow) { r.right += dx; r.bottom += dy; if (RW(r) < 2 || RH(r) < 2) return; }
    else OffsetRect(&r, dx, dy);
    if (r.left < 0 || r.top < 0 || r.right > g_vw || r.bottom > g_vh) return;
    g_sel = r; CancelTranslate(); LayoutBar(); InvalidateRect(g_ov, nullptr, FALSE);
}
static LRESULT CALLBACK OvProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (g_back.dc) PaintOverlay(dc, ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if ((HWND)w == h && LOWORD(l) == HTCLIENT) {
            POINT c; GetCursorPos(&c); ScreenToClient(h, &c);
            SetCursor(LoadCursorW(nullptr, CursorFor(c)));
            return TRUE;
        }
        break;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetTextColor(dc, g_color);
        COLORREF bg = (GetRValue(g_color) + GetGValue(g_color) + GetBValue(g_color) > 600) ? RGB(90, 90, 90) : RGB(255, 255, 255);
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    case WM_COMMAND:
        if (LOWORD(w) == 300 && HIWORD(w) == EN_CHANGE) FitEdit();
        return 0;
    case WM_LBUTTONDOWN: OnDown(p); return 0;
    case WM_MOUSEMOVE: OnMove(p); return 0;
    case WM_LBUTTONUP: if (g_drag) OnUp(p); return 0;
    case WM_LBUTTONDBLCLK:
        if (g_hasSel && PtIn(g_sel, p) && BarHit(p) == 0 && !g_tool) DoAction(B_OK);
        else OnDown(p);
        return 0;
    case WM_RBUTTONUP:
        if (g_drag) return 0;
        if (g_edit) { CommitText(); return 0; }
        if (g_hasSel) ResetSel(); else CloseOverlay();
        return 0;
    case WM_KEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (w == VK_ESCAPE) CloseOverlay();
        else if (w == VK_RETURN && g_hasSel) DoAction(B_OK);
        else if (w == VK_LEFT) NudgeSel(-1, 0, shift);
        else if (w == VK_RIGHT) NudgeSel(1, 0, shift);
        else if (w == VK_UP) NudgeSel(0, -1, shift);
        else if (w == VK_DOWN) NudgeSel(0, 1, shift);
        else if (ctrl) {
            if (w == 'C' && g_hasSel) DoAction(B_OK);
            else if (w == 'S' && g_hasSel) DoAction(B_SAVE);
            else if (w == 'Z') DoAction(B_UNDO);
        }
        return 0;
    }
    case WM_INPLACE_DONE: {
        auto* r = (InplaceResult*)l;
        if (g_ov && r->gen == g_trGen && g_trState == 1) {
            if (r->ok) { BuildTrLayer(*r); g_trState = 2; g_trMsg.clear(); }
            else { g_trState = 0; g_trMsg = r->err; }
            InvalidateRect(g_ov, nullptr, FALSE);
        }
        delete r;
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0);
        return 0;
    case WM_CLOSE:
        if (h == g_ov) {   // 焦点只是转到自己的文字输入框时不关闭
            HWND fg = GetForegroundWindow();
            if (fg == h || (g_edit && GetFocus() == g_edit)) return 0;
            CloseOverlay();
        }
        return 0;
    case WM_DPICHANGED: return 0;
    case WM_TIMER:
        if (w == kMonTimer && h == g_ov && !g_hasSel && !g_drag && !g_edit) {
            POINT c; GetCursorPos(&c);
            if (MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST) != g_mon) {   // 鼠标到了另一块屏：在那块屏重新开始
                bool gif = g_gifMode;
                CloseOverlay();
                StartCapture(gif);
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void EndGifUi();
static void StopGif(bool cancel);
static int GifState();
static void StartCapture(bool gif) {
    if (g_ov) return;
    if (g_long) { EndLong(1); return; }
    int gs = GifState();
    if (gs == 0) { StopGif(false); return; }
    if (gs == 1) return;
    if (gs > 1) EndGifUi();
    g_gifMode = gif;
    {   // 只抓鼠标所在的那块屏（多屏时抓全部太慢）；鼠标移到别的屏时由定时器切换过去
        POINT c; GetCursorPos(&c);
        g_mon = MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof mi };
        GetMonitorInfoW(g_mon, &mi);
        g_vx = mi.rcMonitor.left; g_vy = mi.rcMonitor.top;
        g_vw = RW(mi.rcMonitor); g_vh = RH(mi.rcMonitor);
    }
    if (!g_orig.create(g_vw, g_vh)) return;
    GrabScreen(g_orig, g_vx, g_vy);
    if (!g_dim.create(g_vw, g_vh) || !g_back.create(g_vw, g_vh)) { g_orig.destroy(); g_dim.destroy(); g_back.destroy(); return; }
    {   // 暗化底图：亮度约 55%
        const uint32_t* s = g_orig.px; uint32_t* d = g_dim.px;
        size_t n = (size_t)g_vw * g_vh;
        for (size_t i = 0; i < n; i++) { uint32_t v = s[i]; d[i] = ((v >> 1) & 0x7F7F7F) + ((v >> 4) & 0x0F0F0F); }
    }
    g_wins.clear();
    EnumWindows(EnumTop, 0);
    POINT cp; GetCursorPos(&cp);
    g_s = DpiScaleAt(cp);
    g_font = MakeFont(g_s, 14);
    g_hasSel = false; g_drag = D_NONE; g_tool = 0; g_annos.clear(); g_hover = RECT{}; g_hoverValid = false; g_hotBtn = 0;
    g_trState = 0; g_trMsg.clear();
    g_ov = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kOvClass, L"QuickShot", WS_POPUP | WS_CLIPCHILDREN,
        g_vx, g_vy, g_vw, g_vh, nullptr, nullptr, g_inst, nullptr);
    if (!g_ov) { CloseOverlay(); return; }
    if (GetSystemMetrics(SM_CMONITORS) > 1) SetTimer(g_ov, kMonTimer, 40, nullptr);
    UpdateHover(POINT{ cp.x - g_vx, cp.y - g_vy });
    ShowWindow(g_ov, SW_SHOW);
    SetForegroundWindow(g_ov);
    SetFocus(g_ov);
    UpdateWindow(g_ov);
}

// ---------------------------------------------------------------- GIF 录制（Alt+G）
// 自带 GIF 编码器：每帧只编码变化区域（未变化像素透明），颜色 ≤255 时无损，否则中位切分量化
struct GifEnc {
    std::vector<uint8_t> out;
    int W = 0, H = 0;
    std::vector<uint32_t> prev;          // 上一帧原始像素
    std::vector<uint8_t> pend;           // 待写出的帧（不含 GCE），等下一帧来时才知道延时
    bool pendTrans = false; int pendCs = 0, pendTi = 0; bool hasPend = false;
    int frames = 0;
    void put16(int v) { out.push_back((uint8_t)(v & 255)); out.push_back((uint8_t)(v >> 8)); }
    void begin(int w, int h) {
        W = w; H = h; out.clear();
        const char* hd = "GIF89a"; out.insert(out.end(), hd, hd + 6);
        put16(w); put16(h); out.push_back(0); out.push_back(0); out.push_back(0);
        const uint8_t loop[] = { 0x21, 0xFF, 0x0B, 'N','E','T','S','C','A','P','E','2','.','0', 0x03, 0x01, 0x00, 0x00, 0x00 };
        out.insert(out.end(), loop, loop + sizeof loop);
    }
    void flushPend(int cs) {   // cs：下一帧开始的时间（百分之一秒）
        if (!hasPend) return;
        int d = std::min(65535, std::max(2, cs - pendCs));
        out.push_back(0x21); out.push_back(0xF9); out.push_back(4);
        out.push_back((uint8_t)((1 << 2) | (pendTrans ? 1 : 0)));
        put16(d); out.push_back((uint8_t)pendTi); out.push_back(0);
        out.insert(out.end(), pend.begin(), pend.end());
        hasPend = false; frames++;
    }
    static void lzw(std::vector<uint8_t>& o, const std::vector<uint8_t>& idx, int minBits) {
        o.push_back((uint8_t)minBits);
        const int clear = 1 << minBits, eoi = clear + 1;
        const int HS = 16411;
        static thread_local std::vector<int32_t> hkey; static thread_local std::vector<int16_t> hval;
        hkey.assign(HS, -1); hval.assign(HS, 0);
        int next = eoi + 1, bits = minBits + 1;
        uint32_t acc = 0; int nacc = 0;
        uint8_t blk[256]; int bn = 0;
        auto byte = [&](uint8_t b) { blk[++bn] = b; if (bn == 255) { blk[0] = 255; o.insert(o.end(), blk, blk + 256); bn = 0; } };
        auto emit = [&](int code) { acc |= (uint32_t)code << nacc; nacc += bits; while (nacc >= 8) { byte((uint8_t)acc); acc >>= 8; nacc -= 8; } };
        emit(clear);
        if (idx.empty()) { emit(eoi); }
        else {
            int cur = idx[0];
            for (size_t i = 1; i < idx.size(); i++) {
                int c = idx[i];
                int32_t key = (cur << 8) | c;
                int hpos = (int)(((uint32_t)key * 2654435761u >> 8) % HS);
                int found = -1;
                while (hkey[hpos] != -1) { if (hkey[hpos] == key) { found = hval[hpos]; break; } if (++hpos == HS) hpos = 0; }
                if (found >= 0) { cur = found; continue; }
                emit(cur);
                if (next < 4096) {
                    hkey[hpos] = key; hval[hpos] = (int16_t)next;
                    if (next == (1 << bits) && bits < 12) bits++;   // 注意：先用旧位宽输出，再增加
                    next++;
                } else {
                    emit(clear);
                    hkey.assign(HS, -1); next = eoi + 1; bits = minBits + 1;
                }
                cur = c;
            }
            emit(cur);
            emit(eoi);
        }
        if (nacc > 0) byte((uint8_t)acc);
        if (bn) { blk[0] = (uint8_t)bn; o.insert(o.end(), blk, blk + bn + 1); }
        o.push_back(0);
    }
    // 返回 false 表示和上一帧完全相同
    bool frame(const uint32_t* px, int cs) {
        const size_t n = (size_t)W * H;
        bool first = prev.empty();
        int x0 = 0, y0 = 0, x1 = W, y1 = H;
        if (!first) {
            x0 = W; y0 = H; x1 = -1; y1 = -1;
            for (int y = 0; y < H; y++) {
                const uint32_t* a = px + (size_t)y * W; const uint32_t* b = prev.data() + (size_t)y * W;
                if (memcmp(a, b, (size_t)W * 4) == 0) continue;
                int l = 0; while (((a[l] ^ b[l]) & 0xFFFFFF) == 0 && l < W - 1) l++;
                int r = W - 1; while (((a[r] ^ b[r]) & 0xFFFFFF) == 0 && r > l) r--;
                if (((a[l] ^ b[l]) & 0xFFFFFF) == 0) continue;   // 只有 alpha 不同
                x0 = std::min(x0, l); x1 = std::max(x1, r); y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
            if (x1 < 0) return false;
            x1++; y1++;
        }
        const int fw = x1 - x0, fh = y1 - y0;
        // 收集颜色（变化像素）
        auto changed = [&](int x, int y) {
            size_t i = (size_t)y * W + x;
            return first || ((px[i] ^ prev[i]) & 0xFFFFFF) != 0;
        };
        std::vector<uint32_t> pal;
        std::vector<uint8_t> idx((size_t)fw * fh);
        bool useTrans = !first;
        int maxColors = useTrans ? 255 : 256;
        // 1) 尝试无损：颜色数不超过上限
        std::unordered_map<uint32_t, uint8_t> exact; exact.reserve(512);
        bool lossless = true;
        for (int y = y0; y < y1 && lossless; y++) for (int x = x0; x < x1; x++) {
            if (!changed(x, y)) continue;
            uint32_t v = px[(size_t)y * W + x] & 0xFFFFFF;
            if (exact.find(v) == exact.end()) {
                if ((int)exact.size() >= maxColors) { lossless = false; break; }
                uint8_t k = (uint8_t)exact.size(); exact.emplace(v, k); pal.push_back(v);
            }
        }
        if (lossless) {
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                size_t o = (size_t)(y - y0) * fw + (x - x0);
                idx[o] = changed(x, y) ? exact[px[(size_t)y * W + x] & 0xFFFFFF] : 255;
            }
        } else {
            // 2) 中位切分：在 5-5-5 位直方图上切成 maxColors 个盒子
            pal.clear();
            struct Bin { uint32_t cnt; uint32_t r, g, b; uint16_t key; };
            static thread_local std::vector<int32_t> slot; slot.assign(32768, -1);
            std::vector<Bin> bins; bins.reserve(4096);
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                if (!changed(x, y)) continue;
                uint32_t v = px[(size_t)y * W + x];
                uint32_t r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255;
                uint16_t k = (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
                int s = slot[k];
                if (s < 0) { slot[k] = (int)bins.size(); bins.push_back(Bin{ 1, r, g, b, k }); }
                else { Bin& B = bins[s]; B.cnt++; B.r += r; B.g += g; B.b += b; }
            }
            struct Box { int a, z; uint64_t cnt; int axis; int range; };
            auto measure = [&](Box& bx) {
                int mn[3] = { 31, 31, 31 }, mx[3] = { 0, 0, 0 }; uint64_t c = 0;
                for (int i = bx.a; i < bx.z; i++) {
                    int comp[3] = { bins[i].key >> 10, (bins[i].key >> 5) & 31, bins[i].key & 31 };
                    for (int k = 0; k < 3; k++) { mn[k] = std::min(mn[k], comp[k]); mx[k] = std::max(mx[k], comp[k]); }
                    c += bins[i].cnt;
                }
                bx.cnt = c; bx.axis = 0; bx.range = mx[0] - mn[0];
                for (int k = 1; k < 3; k++) if (mx[k] - mn[k] > bx.range) { bx.range = mx[k] - mn[k]; bx.axis = k; }
            };
            std::vector<Box> boxes; boxes.push_back(Box{ 0, (int)bins.size(), 0, 0, 0 }); measure(boxes[0]);
            while ((int)boxes.size() < maxColors) {
                int best = -1; double bs = 0;
                for (int i = 0; i < (int)boxes.size(); i++) {
                    if (boxes[i].z - boxes[i].a < 2 || boxes[i].range == 0) continue;
                    double sc = (double)boxes[i].cnt * boxes[i].range;
                    if (sc > bs) { bs = sc; best = i; }
                }
                if (best < 0) break;
                Box bx = boxes[best];
                int ax = bx.axis;
                auto comp = [ax](const Bin& b) { return ax == 0 ? b.key >> 10 : ax == 1 ? (b.key >> 5) & 31 : b.key & 31; };
                std::sort(bins.begin() + bx.a, bins.begin() + bx.z, [&](const Bin& p, const Bin& q) { return comp(p) < comp(q); });
                uint64_t half = bx.cnt / 2, acc = 0; int m = bx.a;
                for (; m < bx.z - 1; m++) { acc += bins[m].cnt; if (acc >= half) { m++; break; } }
                if (m <= bx.a) m = bx.a + 1;
                if (m >= bx.z) m = bx.z - 1;
                Box A{ bx.a, m, 0, 0, 0 }, B{ m, bx.z, 0, 0, 0 };
                measure(A); measure(B);
                boxes[best] = A; boxes.push_back(B);
            }
            for (int i = 0; i < (int)boxes.size(); i++) {
                uint64_t r = 0, g = 0, b = 0, c = 0;
                for (int k = boxes[i].a; k < boxes[i].z; k++) { r += bins[k].r; g += bins[k].g; b += bins[k].b; c += bins[k].cnt; slot[bins[k].key] = i; }
                if (!c) c = 1;
                pal.push_back((uint32_t)(((r / c) << 16) | ((g / c) << 8) | (b / c)));
            }
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                size_t o = (size_t)(y - y0) * fw + (x - x0);
                if (!changed(x, y)) { idx[o] = 255; continue; }
                uint32_t v = px[(size_t)y * W + x];
                uint16_t k = (uint16_t)((((v >> 16) & 255) >> 3) << 10 | (((v >> 8) & 255) >> 3) << 5 | ((v & 255) >> 3));
                idx[o] = (uint8_t)slot[k];
            }
        }
        int ti = 0;
        if (useTrans) {   // 透明色放在调色板最后一格
            ti = (int)pal.size(); pal.push_back(0);
            if (ti != 255) for (auto& v : idx) if (v == 255) v = (uint8_t)ti;
        }
        int bits = 1; while ((1 << bits) < (int)pal.size()) bits++;
        pal.resize((size_t)1 << bits, 0);
        flushPend(cs);
        pend.clear();
        pend.push_back(0x2C);
        auto p16 = [&](int v) { pend.push_back((uint8_t)(v & 255)); pend.push_back((uint8_t)(v >> 8)); };
        p16(x0); p16(y0); p16(fw); p16(fh);
        pend.push_back((uint8_t)(0x80 | (bits - 1)));
        for (uint32_t c : pal) { pend.push_back((uint8_t)(c >> 16)); pend.push_back((uint8_t)(c >> 8)); pend.push_back((uint8_t)c); }
        lzw(pend, idx, std::max(2, bits));
        pendTrans = useTrans; pendTi = ti; pendCs = cs; hasPend = true;
        prev.assign(px, px + n);
        return true;
    }
    void finish(int cs) { flushPend(cs); out.push_back(0x3B); }
};

struct GifFrame { std::vector<uint32_t> px; ULONGLONG t; };
struct GifRec {
    RECT r{}; int w = 0, h = 0; float s = 1.f;
    HWND bar = nullptr, border[4]{}; HFONT font = nullptr, bold = nullptr;
    int state = 0;                         // 0 录制中 1 收尾编码 2 完成 3 失败
    std::thread cap, enc;
    std::mutex mx; std::condition_variable cv;
    std::vector<GifFrame> q;
    bool stop = false, cancel = false;
    ULONGLONG t0 = 0, tEnd = 0;
    size_t bytes = 0; int frames = 0, dropped = 0;
    std::wstring path, err, sendPath;   // sendPath：复制到剪贴板的文件（太大时是压缩版）
    size_t sendBytes = 0; int shrunk = 0;   // 0 原图 1/2 压缩版 -1 太大
    ULONGLONG doneAt = 0;
};
static GifRec* g_gif;
static const wchar_t* kGifClass = L"QuickShotGif";
static const wchar_t* kGifBorderClass = L"QuickShotGifBorder";
static const size_t kGifMaxBytes = 80u << 20;
enum { GIF_BTN_STOP = 1, GIF_BTN_CANCEL, GIF_BTN_SAVEAS, GIF_BTN_FOLDER, GIF_BTN_CLOSE };

static std::wstring GifDir() {
    std::wstring d = g_cfg.gifDir.empty() ? ExeDir() + L"\\GIF" : g_cfg.gifDir;   // 默认放在程序旁边（D 盘），不进 OneDrive 同步
    while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    if (!CreateDirectoryW(d.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        d = ExeDir() + L"\\GIF"; CreateDirectoryW(d.c_str(), nullptr);   // 设置的文件夹不可用时退回默认
    }
    return d;
}
static bool CopyFileToClipboard(HWND owner, const std::wstring& path) {
    size_t bytes = sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!g) return false;
    auto* df = (DROPFILES*)GlobalLock(g);
    df->pFiles = sizeof(DROPFILES); df->fWide = TRUE;
    memcpy((BYTE*)df + sizeof(DROPFILES), path.c_str(), path.size() * sizeof(wchar_t));
    GlobalUnlock(g);
    HGLOBAL e = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (e) { *(DWORD*)GlobalLock(e) = DROPEFFECT_COPY; GlobalUnlock(e); }
    for (int i = 0; i < 10 && !OpenClipboard(owner); i++) Sleep(20);
    EmptyClipboard();
    bool ok = SetClipboardData(CF_HDROP, g) != nullptr;
    if (!ok) GlobalFree(g);
    if (e && !SetClipboardData(RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT), e)) GlobalFree(e);
    CloseClipboard();
    return ok;
}

static void GifCaptureLoop(GifRec* G) {
    timeBeginPeriod(1);
    Dib d; d.create(G->w, G->h);
    HANDLE tm = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    if (!tm) tm = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    Sleep(150);   // 等截图遮罩完全消失
    G->t0 = GetTickCount64();
    LARGE_INTEGER qf, qs; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qs);
    HCURSOR lastCur = nullptr; POINT hot{};
    const int kGifFps = g_cfg.gifFps, kGifMaxSec = g_cfg.gifMaxSec; const bool withCursor = g_cfg.gifCursor;
    for (long long k = 0;; k++) {
        {
            std::lock_guard<std::mutex> lk(G->mx);
            if (G->stop) break;
        }
        // 等到第 k 帧的时间点
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        long long target = qs.QuadPart + k * qf.QuadPart / kGifFps;
        if (target > now.QuadPart && tm) {
            LARGE_INTEGER due; due.QuadPart = -(long long)((target - now.QuadPart) * 10000000 / qf.QuadPart);
            SetWaitableTimer(tm, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(tm, 200);
        }
        QueryPerformanceCounter(&now);
        if (now.QuadPart - target > qf.QuadPart / kGifFps) {   // 落后一帧以上：跳到当前
            k = (now.QuadPart - qs.QuadPart) * kGifFps / qf.QuadPart;
        }
        ULONGLONG t = G->t0 + (ULONGLONG)((now.QuadPart - qs.QuadPart) * 1000 / qf.QuadPart);
        HDC sdc = GetDC(nullptr);
        BitBlt(d.dc, 0, 0, d.w, d.h, sdc, G->r.left, G->r.top, SRCCOPY | CAPTUREBLT);
        ReleaseDC(nullptr, sdc);
        CURSORINFO ci{ sizeof ci };
        if (withCursor && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor) {
            if (ci.hCursor != lastCur) {
                ICONINFO ii{};
                if (GetIconInfo(ci.hCursor, &ii)) {
                    hot = POINT{ (LONG)ii.xHotspot, (LONG)ii.yHotspot };
                    if (ii.hbmMask) DeleteObject(ii.hbmMask);
                    if (ii.hbmColor) DeleteObject(ii.hbmColor);
                }
                lastCur = ci.hCursor;
            }
            int cx = ci.ptScreenPos.x - hot.x - G->r.left, cy = ci.ptScreenPos.y - hot.y - G->r.top;
            if (cx < d.w && cy < d.h && cx > -64 && cy > -64) DrawIconEx(d.dc, cx, cy, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
        }
        GdiFlush();
        {
            std::lock_guard<std::mutex> lk(G->mx);
            size_t fb = (size_t)d.w * d.h * 4, maxQ = std::max<size_t>(2, std::min<size_t>(24, (160u << 20) / std::max<size_t>(fb, 1)));
            if (G->q.size() < maxQ) {   // 编码跟不上时丢帧（延时按真实时间算，不会变快）
                G->q.push_back(GifFrame{ std::vector<uint32_t>(d.px, d.px + (size_t)d.w * d.h), t });
            } else G->dropped++;
        }
        G->cv.notify_one();
        if (t - G->t0 >= (ULONGLONG)kGifMaxSec * 1000) { PostMessageW(G->bar, WM_COMMAND, GIF_BTN_STOP, 0); break; }
    }
    {
        std::lock_guard<std::mutex> lk(G->mx);
        G->tEnd = GetTickCount64();
    }
    G->cv.notify_one();
    if (tm) CloseHandle(tm);
    d.destroy();
    timeEndPeriod(1);
}
// 区域平均缩小（用于生成发微信用的小 GIF）
static void DownScale(const uint32_t* s, int w, int h, uint32_t* d, int dw, int dh) {
    for (int y = 0; y < dh; y++) {
        int y0 = y * h / dh, y1 = std::max(y0 + 1, (y + 1) * h / dh);
        for (int x = 0; x < dw; x++) {
            int x0 = x * w / dw, x1 = std::max(x0 + 1, (x + 1) * w / dw);
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint32_t* row = s + (size_t)yy * w;
                for (int xx = x0; xx < x1; xx++) { uint32_t v = row[xx]; r += (v >> 16) & 255; g += (v >> 8) & 255; b += v & 255; n++; }
            }
            d[(size_t)y * dw + x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
}
static const size_t kWxGifMax = 8u << 20;   // 微信实测：8.4MB 仍按动图发送，17MB 变成文件；留余量取 8MB

static bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& v) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; bool ok = WriteFile(f, v.data(), (DWORD)v.size(), &wr, nullptr) && wr == v.size();
    CloseHandle(f);
    return ok;
}
static void GifEncodeLoop(GifRec* G) {
    GifEnc E; E.begin(G->w, G->h);
    // 同时编码两个小版本：原版超过 8MB 时复制小版本，微信才会当动图发送
    struct Small { float sc; int step; int w, h; GifEnc e; bool dead = false; std::vector<uint32_t> buf; };
    Small sm[3]; sm[0].sc = 0.6f; sm[0].step = 1; sm[1].sc = 0.45f; sm[1].step = 1; sm[2].sc = 0.35f; sm[2].step = 2;
    for (auto& s : sm) {
        s.w = std::max(8, (int)(G->w * s.sc)); s.h = std::max(8, (int)(G->h * s.sc));
        s.e.begin(s.w, s.h); s.buf.resize((size_t)s.w * s.h);
    }
    bool limit = false; long long idx = 0;
    for (;;) {
        GifFrame f;
        {
            std::unique_lock<std::mutex> lk(G->mx);
            G->cv.wait(lk, [&] { return !G->q.empty() || G->tEnd || G->cancel; });
            if (G->cancel) return;
            if (G->q.empty()) break;   // 录制结束且队列清空
            f = std::move(G->q.front()); G->q.erase(G->q.begin());
        }
        if (limit) continue;
        int cs = (int)((f.t - G->t0 + 5) / 10);
        bool changed = E.frame(f.px.data(), cs);
        for (auto& s : sm) {
            if (s.dead || idx % s.step) continue;
            DownScale(f.px.data(), G->w, G->h, s.buf.data(), s.w, s.h);
            s.e.frame(s.buf.data(), cs);
            if (s.e.out.size() > kWxGifMax) { s.dead = true; s.e.out.clear(); s.e.out.shrink_to_fit(); s.e.prev.clear(); s.e.prev.shrink_to_fit(); }
        }
        idx++;
        if (changed) {
            std::lock_guard<std::mutex> lk(G->mx);
            G->bytes = E.out.size() + E.pend.size(); G->frames = E.frames + 1;
            if (G->bytes > kGifMaxBytes) { limit = true; PostMessageW(G->bar, WM_COMMAND, GIF_BTN_STOP, 0); }
        }
    }
    ULONGLONG te; { std::lock_guard<std::mutex> lk(G->mx); te = G->tEnd; }
    int csEnd = (int)((te - G->t0 + 5) / 10);
    E.finish(csEnd);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t name[64]; swprintf_s(name, L"\\QuickShot_%04d%02d%02d_%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring base = GifDir() + name;
    std::wstring path = base + L".gif", send = path;
    bool ok = WriteBytes(path, E.out);
    size_t sendBytes = E.out.size(); int shrunk = 0;
    if (ok && E.out.size() > kWxGifMax) {
        shrunk = -1;   // 两个小版本也超了：只能按文件发送
        for (int i = 0; i < 3; i++) {
            if (sm[i].dead) continue;
            sm[i].e.finish(csEnd);
            if (sm[i].e.out.size() > kWxGifMax) continue;
            std::wstring sp = base + L"_微信.gif";
            if (WriteBytes(sp, sm[i].e.out)) { send = sp; sendBytes = sm[i].e.out.size(); shrunk = i + 1; }
            break;
        }
    }
    {
        std::lock_guard<std::mutex> lk(G->mx);
        G->bytes = E.out.size(); G->frames = E.frames;
        if (ok) { G->path = path; G->sendPath = send; G->sendBytes = sendBytes; G->shrunk = shrunk; }
        else G->err = L"GIF 文件写入失败：" + path;
    }
    PostMessageW(G->bar, WM_GIF_DONE, ok, 0);
}

static void GifLayoutButtons(GifRec* G) {
    for (HWND c = GetWindow(G->bar, GW_CHILD); c; ) { HWND n = GetWindow(c, GW_HWNDNEXT); DestroyWindow(c); c = n; }
    RECT cr; GetClientRect(G->bar, &cr);
    float s = G->s; int m = (int)(6 * s), bh = cr.bottom - 2 * m;
    struct B { const wchar_t* t; int id; int w; };
    std::vector<B> bs;
    if (G->state == 0) bs = { { L"停止", GIF_BTN_STOP, 64 }, { L"取消", GIF_BTN_CANCEL, 56 } };
    else if (G->state == 2) bs = { { L"另存为…", GIF_BTN_SAVEAS, 76 }, { L"打开位置", GIF_BTN_FOLDER, 76 }, { L"×", GIF_BTN_CLOSE, 34 } };
    else if (G->state == 3) bs = { { L"×", GIF_BTN_CLOSE, 34 } };
    int x = cr.right - m;
    for (int i = (int)bs.size() - 1; i >= 0; i--) {
        int w = (int)(bs[i].w * s); x -= w;
        HWND c = CreateWindowExW(0, L"BUTTON", bs[i].t, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, x, m, w, bh, G->bar, (HMENU)(INT_PTR)bs[i].id, g_inst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)G->font, TRUE);
        x -= m;
    }
}
static void EndGifUi() {
    GifRec* G = g_gif;
    if (!G) return;
    g_gif = nullptr;
    UnregisterHotKey(g_main, 4);
    {
        std::lock_guard<std::mutex> lk(G->mx);
        G->stop = true; G->cancel = true;
    }
    G->cv.notify_all();
    if (G->cap.joinable()) G->cap.join();
    if (G->enc.joinable()) G->enc.join();
    for (HWND b : G->border) if (b) DestroyWindow(b);
    if (G->bar) DestroyWindow(G->bar);
    if (G->font) DeleteObject(G->font);
    if (G->bold) DeleteObject(G->bold);
    delete G;
    TrimMemory();
}
static void StopGif(bool cancel) {
    GifRec* G = g_gif;
    if (!G || G->state != 0) return;
    if (cancel) { EndGifUi(); return; }
    UnregisterHotKey(g_main, 4);
    { std::lock_guard<std::mutex> lk(G->mx); G->stop = true; }
    G->state = 1;
    for (auto& b : G->border) if (b) { DestroyWindow(b); b = nullptr; }
    GifLayoutButtons(G);
    InvalidateRect(G->bar, nullptr, FALSE);
}
static void GifSaveAs(GifRec* G) {
    wchar_t file[MAX_PATH];
    const wchar_t* nm = wcsrchr(G->path.c_str(), L'\\');
    wcscpy_s(file, nm ? nm + 1 : L"QuickShot.gif");
    OPENFILENAMEW ofn{ sizeof ofn };
    ofn.hwndOwner = G->bar; ofn.lpstrFilter = L"GIF 动图 (*.gif)\0*.gif\0"; ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"gif"; ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!g_lastDir.empty()) ofn.lpstrInitialDir = g_lastDir.c_str();
    G->doneAt = 0;   // 打开对话框期间不自动关闭
    if (GetSaveFileNameW(&ofn)) {
        std::wstring p = file; size_t k = p.find_last_of(L"\\/");
        if (k != std::wstring::npos) g_lastDir = p.substr(0, k);
        if (_wcsicmp(p.c_str(), G->path.c_str()) != 0) CopyFileW(G->path.c_str(), p.c_str(), FALSE);
    }
    G->doneAt = GetTickCount64();
}
static void GifPaint(HWND h) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    GifRec* G = g_gif;
    RECT cr; GetClientRect(h, &cr);
    Dib mem;
    if (G && mem.create(cr.right, cr.bottom)) {
        float s = G->s;
        FillR(mem.dc, cr, RGB(255, 255, 255));
        HBRUSH fr = CreateSolidBrush(RGB(205, 205, 205)); FrameRect(mem.dc, &cr, fr); DeleteObject(fr);
        SetBkMode(mem.dc, TRANSPARENT);
        int x = (int)(12 * s), cy = cr.bottom / 2;
        size_t bytes; int frames; ULONGLONG t0, te; std::wstring err;
        { std::lock_guard<std::mutex> lk(G->mx); bytes = G->bytes; frames = G->frames; t0 = G->t0; te = G->tEnd; err = G->err; }
        ULONGLONG now = GetTickCount64();
        double sec = t0 ? ((te ? te : now) - t0) / 1000.0 : 0;
        wchar_t buf[160];
        if (G->state == 0) {
            if ((now / 500) % 2 == 0) {
                int rr = (int)(5 * s);
                HBRUSH rb = CreateSolidBrush(RGB(230, 40, 40)); HGDIOBJ ob = SelectObject(mem.dc, rb), op = SelectObject(mem.dc, GetStockObject(NULL_PEN));
                Ellipse(mem.dc, x, cy - rr, x + 2 * rr + 1, cy + rr + 1);
                SelectObject(mem.dc, ob); SelectObject(mem.dc, op); DeleteObject(rb);
            }
            x += (int)(16 * s);
            swprintf_s(buf, L"%02d:%02d  ·  %.1f MB", (int)sec / 60, (int)sec % 60, bytes / 1048576.0);
        } else if (G->state == 1) swprintf_s(buf, L"正在生成 GIF…  %.1f 秒", sec);
        else if (G->state == 2) {
            if (G->shrunk > 0) swprintf_s(buf, L"已复制（%.1f MB 太大，已压缩成 %.1f MB 以便微信按动图发送）", bytes / 1048576.0, G->sendBytes / 1048576.0);
            else if (G->shrunk < 0) swprintf_s(buf, L"已复制，但 %.1f MB 太大，微信会按文件发送", bytes / 1048576.0);
            else swprintf_s(buf, L"已复制到剪贴板  ·  %.1f 秒 · %.1f MB", sec, bytes / 1048576.0);
        }
        else swprintf_s(buf, L"%s", err.c_str());
        HGDIOBJ of = SelectObject(mem.dc, G->state == 0 ? G->bold : G->font);
        SetTextColor(mem.dc, G->state == 3 ? RGB(200, 40, 40) : RGB(40, 40, 40));
        RECT tr{ x, 0, cr.right, cr.bottom };
        DrawTextW(mem.dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mem.dc, of);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem.dc, 0, 0, SRCCOPY);
        mem.destroy();
    }
    EndPaint(h, &ps);
}
static LRESULT CALLBACK GifProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    GifRec* G = g_gif;
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: GifPaint(h); return 0;
    case WM_TIMER:
        if (G) {
            InvalidateRect(h, nullptr, FALSE);
            if ((G->state == 2 || G->state == 3) && G->doneAt) {   // 鼠标不在上面时 8 秒后自动消失
                POINT p; GetCursorPos(&p); RECT wr; GetWindowRect(h, &wr);
                if (PtIn(wr, p)) G->doneAt = GetTickCount64();
                else if (GetTickCount64() - G->doneAt > 8000) EndGifUi();
            }
        }
        return 0;
    case WM_GIF_DONE:
        if (G && G->state == 1) {
            if (w) {
                CopyFileToClipboard(h, G->sendPath);
                G->state = 2;
            } else G->state = 3;
            G->doneAt = GetTickCount64();
            if (G->state == 2 && G->shrunk != 0) {   // 提示文字较长：控制条加宽（右边对齐）
                RECT wr; GetWindowRect(h, &wr);
                int nw = (int)(600 * G->s);
                MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
                int nx = std::max((int)mi.rcWork.left, (int)wr.right - nw);
                SetWindowPos(h, nullptr, nx, wr.top, nw, RH(wr), SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (G->cap.joinable()) G->cap.join();
            if (G->enc.joinable()) G->enc.join();
            GifLayoutButtons(G);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_COMMAND:
        if (!G) return 0;
        switch (LOWORD(w)) {
        case GIF_BTN_STOP: StopGif(false); break;
        case GIF_BTN_CANCEL: StopGif(true); break;
        case GIF_BTN_SAVEAS: if (G->state == 2) GifSaveAs(G); break;
        case GIF_BTN_FOLDER:
            if (G->state == 2) {
                std::wstring a = L"/select,\"" + G->path + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
                EndGifUi();
            }
            break;
        case GIF_BTN_CLOSE: EndGifUi(); break;
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static int GifState() { return g_gif ? g_gif->state : -1; }
static void StartGif(RECT r) {   // r：屏幕坐标
    if (g_gif) return;
    if (RW(r) < 8 || RH(r) < 8) return;
    r.right = r.left + (RW(r) & ~1); r.bottom = r.top + (RH(r) & ~1);
    auto* G = new GifRec();
    G->r = r; G->w = RW(r); G->h = RH(r);
    POINT c{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    G->s = DpiScaleAt(c);
    float s = G->s;
    G->font = MakeFont(s, 13);
    G->bold = MakeFont(s, 13, FW_SEMIBOLD);
    g_gif = G;
    int t = std::max(2, (int)(2 * s));
    RECT bs[4] = {
        { r.left - t, r.top - t, r.right + t, r.top },
        { r.left - t, r.bottom, r.right + t, r.bottom + t },
        { r.left - t, r.top, r.left, r.bottom },
        { r.right, r.top, r.right + t, r.bottom } };
    for (int i = 0; i < 4; i++) {
        G->border[i] = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
            kGifBorderClass, L"", WS_POPUP, bs[i].left, bs[i].top, RW(bs[i]), RH(bs[i]), nullptr, nullptr, g_inst, nullptr);
        SetLayeredWindowAttributes(G->border[i], 0, 255, LWA_ALPHA);
        SetWindowDisplayAffinity(G->border[i], WDA_EXCLUDEFROMCAPTURE);
        ShowWindow(G->border[i], SW_SHOWNOACTIVATE);
    }
    MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
    RECT wa = mi.rcWork;
    int bw = (int)(330 * s), bh = (int)(40 * s), gap = (int)(6 * s);
    int x = std::max((int)wa.left, std::min((int)r.right + t - bw, (int)wa.right - bw));
    int y = r.bottom + t + gap;
    if (y + bh > wa.bottom) { y = r.top - t - gap - bh; if (y < wa.top) y = r.bottom - bh - gap; }
    G->bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kGifClass, L"QuickShot GIF",
        WS_POPUP | WS_CLIPCHILDREN, x, y, bw, bh, nullptr, nullptr, g_inst, nullptr);
    SetWindowDisplayAffinity(G->bar, WDA_EXCLUDEFROMCAPTURE);
    GifLayoutButtons(G);
    ShowWindow(G->bar, SW_SHOWNOACTIVATE);
    SetTimer(G->bar, 1, 250, nullptr);
    RegisterHotKey(g_main, 4, MOD_NOREPEAT, VK_ESCAPE);
    G->cap = std::thread(GifCaptureLoop, G);
    G->enc = std::thread(GifEncodeLoop, G);
}

// ---------------------------------------------------------------- 托盘 / 主窗口
static HICON MakeTrayIcon(int sz) {
    Gdiplus::Bitmap bmp(sz, sz, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    float r = sz * 0.22f, R = 2 * r, x0 = 0.5f, y0 = 0.5f, x1 = sz - 0.5f, y1 = sz - 0.5f;
    Gdiplus::GraphicsPath path;
    path.AddArc(x0, y0, R, R, 180, 90);
    path.AddArc(x1 - R, y0, R, R, 270, 90);
    path.AddArc(x1 - R, y1 - R, R, R, 0, 90);
    path.AddArc(x0, y1 - R, R, R, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush br(Gdiplus::Color(255, 26, 173, 25));
    g.FillPath(&br, &path);
    Gdiplus::Pen pen(Gdiplus::Color(255, 255, 255, 255), std::max(1.5f, sz / 9.f));
    float a = sz * 0.25f, b = sz * 0.75f, L = sz * 0.22f;
    Gdiplus::PointF tl[3] = { Gdiplus::PointF(a, a + L), Gdiplus::PointF(a, a), Gdiplus::PointF(a + L, a) };
    Gdiplus::PointF brr[3] = { Gdiplus::PointF(b, b - L), Gdiplus::PointF(b, b), Gdiplus::PointF(b - L, b) };
    g.DrawLines(&pen, tl, 3);
    g.DrawLines(&pen, brr, 3);
    HICON h = nullptr;
    bmp.GetHICON(&h);
    return h;
}
static HICON g_icon;
static std::wstring g_shotKey, g_gifKey;   // 当前生效的快捷键名（空 = 没注册上）
static RECT g_testLong, g_testGif; static int g_testGifMs; static bool g_openSettings;
static void TrayTip(NOTIFYICONDATAW& nid) {
    std::wstring t = L"QuickShot 截图";
    if (!g_shotKey.empty()) t += L" (" + g_shotKey + L")";
    if (!g_gifKey.empty()) t += L"\nGIF: " + g_gifKey;
    wcsncpy_s(nid.szTip, t.c_str(), _TRUNCATE);
}
static void AddTray() {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main; nid.uID = 1; nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY; nid.hIcon = g_icon;
    TrayTip(nid);
    Shell_NotifyIconW(NIM_ADD, &nid);
}
static void UpdateTrayTip() {
    NOTIFYICONDATAW nid{ sizeof nid };
    nid.hWnd = g_main; nid.uID = 1; nid.uFlags = NIF_TIP;
    TrayTip(nid);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}
// 按设置注册快捷键；返回失败说明（空 = 都成功）
static std::wstring ApplyHotkeys() {
    UnregisterHotKey(g_main, 1); UnregisterHotKey(g_main, 3);
    std::wstring err;
    g_shotKey = g_gifKey = L"";
    if (g_cfg.shotVk && RegisterHotKey(g_main, 1, g_cfg.shotMod | MOD_NOREPEAT, g_cfg.shotVk)) g_shotKey = KeyName(g_cfg.shotMod, g_cfg.shotVk);
    else if (g_cfg.shotVk) err += L"截图快捷键 " + KeyName(g_cfg.shotMod, g_cfg.shotVk) + L" 已被其他程序占用。";
    if (g_cfg.gifVk && RegisterHotKey(g_main, 3, g_cfg.gifMod | MOD_NOREPEAT, g_cfg.gifVk)) g_gifKey = KeyName(g_cfg.gifMod, g_cfg.gifVk);
    else if (g_cfg.gifVk) err += L"GIF 快捷键 " + KeyName(g_cfg.gifMod, g_cfg.gifVk) + L" 已被其他程序占用。";
    UpdateTrayTip();
    return err;
}
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool AutoStartOn() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k)) return false;
    bool ok = RegQueryValueExW(k, L"QuickShot", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}
static void SetAutoStart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k)) return;
    if (on) {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        std::wstring v = L"\"" + std::wstring(p) + L"\"";
        RegSetValueExW(k, L"QuickShot", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * 2));
    } else RegDeleteValueW(k, L"QuickShot");
    RegCloseKey(k);
}

// ---------------------------------------------------------------- 设置窗口
static HWND g_settings;
static const wchar_t* kSetClass = L"QuickShotSettings";
enum { S_SHOTKEY = 101, S_GIFKEY, S_FPS = 201, S_MAXSEC, S_CURSOR, S_DIR, S_BROWSE, S_DIRDEF,
       S_FMT = 301, S_AUTO, S_STATUS = 400 };
struct SetData { HFONT font, bold; float s; std::wstring dir; bool confirmEmpty; };
static WORD ModToHk(UINT m) { return (WORD)(((m & MOD_SHIFT) ? HOTKEYF_SHIFT : 0) | ((m & MOD_CONTROL) ? HOTKEYF_CONTROL : 0) | ((m & MOD_ALT) ? HOTKEYF_ALT : 0)); }
static UINT HkToMod(WORD f) { return ((f & HOTKEYF_SHIFT) ? MOD_SHIFT : 0) | ((f & HOTKEYF_CONTROL) ? MOD_CONTROL : 0) | ((f & HOTKEYF_ALT) ? MOD_ALT : 0); }
static void SetDirText(HWND h, SetData* d) {
    SetDlgItemTextW(h, S_DIR, d->dir.empty() ? (ExeDir() + L"\\GIF（默认）").c_str() : d->dir.c_str());
}
static void SetStatus(HWND h, const std::wstring& t) { SetDlgItemTextW(h, S_STATUS, t.c_str()); }
static bool SettingsSave(HWND h, SetData* d) {
    Config c = g_cfg;
    LRESULT k1 = SendDlgItemMessageW(h, S_SHOTKEY, HKM_GETHOTKEY, 0, 0), k2 = SendDlgItemMessageW(h, S_GIFKEY, HKM_GETHOTKEY, 0, 0);
    c.shotVk = LOBYTE(LOWORD(k1)); c.shotMod = HkToMod(HIBYTE(LOWORD(k1)));
    c.gifVk = LOBYTE(LOWORD(k2));  c.gifMod = HkToMod(HIBYTE(LOWORD(k2)));
    if (c.shotVk && c.shotVk == c.gifVk && c.shotMod == c.gifMod) { SetStatus(h, L"截图和 GIF 不能用同一个快捷键。"); return false; }
    if ((c.shotVk && !c.shotMod) || (c.gifVk && !c.gifMod)) { SetStatus(h, L"快捷键要带 Ctrl、Alt 或 Shift，否则会影响正常打字。"); return false; }
    // 快捷键变成空：多半是按的组合键被别的程序抢先占用了，先提醒一次，再点「保存」才真的清空
    bool emptied = (!c.shotVk && g_cfg.shotVk) || (!c.gifVk && g_cfg.gifVk);
    if (emptied && !d->confirmEmpty) {
        d->confirmEmpty = true;
        SetStatus(h, std::wstring(!c.shotVk ? L"截图" : L"录制 GIF") + L"的快捷键是空的。如果刚按了组合键却没显示，说明它被其他程序占用了，请换一个；确实不要这个快捷键就再点一次「保存」。");
        return false;
    }
    static const int fps[4] = { 10, 15, 20, 25 }, secs[5] = { 15, 30, 60, 120, 300 };
    int fi = (int)SendDlgItemMessageW(h, S_FPS, CB_GETCURSEL, 0, 0), si = (int)SendDlgItemMessageW(h, S_MAXSEC, CB_GETCURSEL, 0, 0);
    if (fi >= 0 && fi < 4) c.gifFps = fps[fi];
    if (si >= 0 && si < 5) c.gifMaxSec = secs[si];
    c.gifCursor = IsDlgButtonChecked(h, S_CURSOR) == BST_CHECKED;
    c.gifDir = d->dir;
    c.jpg = SendDlgItemMessageW(h, S_FMT, CB_GETCURSEL, 0, 0) == 1;
    Config old = g_cfg;
    g_cfg = c;
    std::wstring err = ApplyHotkeys();
    if (!err.empty()) {   // 有快捷键注册失败：恢复原来的，留在窗口里让用户改
        g_cfg = old; ApplyHotkeys();
        UnregisterHotKey(g_main, 1); UnregisterHotKey(g_main, 3);   // 窗口还开着，继续让出快捷键
        SetStatus(h, err + L"请换一个。");
        return false;
    }
    SaveConfig();
    bool wantAuto = IsDlgButtonChecked(h, S_AUTO) == BST_CHECKED;
    if (wantAuto != AutoStartOn()) SetAutoStart(wantAuto);
    return true;
}
static void BrowseDir(HWND h, SetData* d) {
    HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<IFileOpenDialog> fd;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fd)))) {
        DWORD o = 0; fd->GetOptions(&o); fd->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        fd->SetTitle(L"选择 GIF 保存位置");
        if (SUCCEEDED(fd->Show(h))) {
            ComPtr<IShellItem> it; PWSTR p = nullptr;
            if (SUCCEEDED(fd->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                d->dir = p; CoTaskMemFree(p); SetDirText(h, d);
            }
        }
    }
    if (SUCCEEDED(ci)) CoUninitialize();
}
static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* d = (SetData*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_CREATE: {
        d = new SetData{};
        d->s = GetDpiForWindow(h) / 96.f;
        d->font = MakeFont(d->s, 14); d->bold = MakeFont(d->s, 14, FW_SEMIBOLD);
        d->dir = g_cfg.gifDir;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)d);
        float s = d->s;
        auto P = [s](int v) { return (int)(v * s + 0.5f); };
        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int cw, int ch, int id, bool bold = false) {
            HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | st, P(x), P(y), P(cw), P(ch), h, (HMENU)(INT_PTR)id, g_inst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)(bold ? d->bold : d->font), TRUE);
            return c;
        };
        const int L = 20, C = 130, W = 300;
        int y = 16;
        mk(L"STATIC", L"快捷键", SS_LEFT, L, y, 200, 22, 0, true); y += 30;
        mk(L"STATIC", L"截图", SS_LEFT, L + 10, y + 3, 100, 22, 0);
        HWND k1 = mk(HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, C, y, 200, 26, S_SHOTKEY); y += 34;
        mk(L"STATIC", L"录制 GIF", SS_LEFT, L + 10, y + 3, 100, 22, 0);
        HWND k2 = mk(HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, C, y, 200, 26, S_GIFKEY); y += 30;
        mk(L"STATIC", L"点一下输入框，直接按想要的组合键；按退格键清空（不用这个快捷键）。", SS_LEFT, C, y, W, 40, 0); y += 50;
        for (HWND k : { k1, k2 }) SendMessageW(k, HKM_SETRULES, HKCOMB_NONE | HKCOMB_S, MAKELPARAM(HOTKEYF_ALT, 0));
        SendMessageW(k1, HKM_SETHOTKEY, MAKEWORD(g_cfg.shotVk, ModToHk(g_cfg.shotMod)), 0);
        SendMessageW(k2, HKM_SETHOTKEY, MAKEWORD(g_cfg.gifVk, ModToHk(g_cfg.gifMod)), 0);

        mk(L"STATIC", L"GIF 录制", SS_LEFT, L, y, 200, 22, 0, true); y += 30;
        mk(L"STATIC", L"帧率", SS_LEFT, L + 10, y + 3, 100, 22, 0);
        HWND cf = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, C, y, 200, 200, S_FPS); y += 34;
        for (const wchar_t* t : { L"10 帧/秒（文件最小）", L"15 帧/秒（推荐）", L"20 帧/秒", L"25 帧/秒（最流畅）" }) SendMessageW(cf, CB_ADDSTRING, 0, (LPARAM)t);
        SendMessageW(cf, CB_SETCURSEL, g_cfg.gifFps == 10 ? 0 : g_cfg.gifFps == 20 ? 2 : g_cfg.gifFps == 25 ? 3 : 1, 0);
        mk(L"STATIC", L"最长时长", SS_LEFT, L + 10, y + 3, 100, 22, 0);
        HWND cm = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, C, y, 200, 200, S_MAXSEC); y += 34;
        static const int secs[5] = { 15, 30, 60, 120, 300 };
        int sel = 2;
        for (int i = 0; i < 5; i++) {
            std::wstring t = secs[i] < 60 ? std::to_wstring(secs[i]) + L" 秒" : std::to_wstring(secs[i] / 60) + L" 分钟";
            SendMessageW(cm, CB_ADDSTRING, 0, (LPARAM)t.c_str());
            if (secs[i] == g_cfg.gifMaxSec) sel = i;
        }
        SendMessageW(cm, CB_SETCURSEL, sel, 0);
        mk(L"BUTTON", L"录入鼠标指针", BS_AUTOCHECKBOX | WS_TABSTOP, C, y, 200, 24, S_CURSOR); y += 32;
        CheckDlgButton(h, S_CURSOR, g_cfg.gifCursor ? BST_CHECKED : BST_UNCHECKED);
        mk(L"STATIC", L"保存位置", SS_LEFT, L + 10, y + 3, 100, 22, 0);
        mk(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, C, y, W, 26, S_DIR); y += 32;
        mk(L"BUTTON", L"选择文件夹…", BS_PUSHBUTTON | WS_TABSTOP, C, y, 110, 28, S_BROWSE);
        mk(L"BUTTON", L"恢复默认", BS_PUSHBUTTON | WS_TABSTOP, C + 118, y, 90, 28, S_DIRDEF); y += 46;
        SetDirText(h, d);

        mk(L"STATIC", L"通用", SS_LEFT, L, y, 200, 22, 0, true); y += 30;
        mk(L"STATIC", L"截图保存格式", SS_LEFT, L + 10, y + 3, 110, 22, 0);
        HWND fmt = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_GROUP, C, y, 200, 120, S_FMT); y += 34;
        SendMessageW(fmt, CB_ADDSTRING, 0, (LPARAM)L"PNG（清晰无损）");
        SendMessageW(fmt, CB_ADDSTRING, 0, (LPARAM)L"JPG（文件更小）");
        SendMessageW(fmt, CB_SETCURSEL, g_cfg.jpg ? 1 : 0, 0);
        mk(L"BUTTON", L"开机自动启动", BS_AUTOCHECKBOX | WS_TABSTOP, C, y, 200, 24, S_AUTO); y += 40;
        CheckDlgButton(h, S_AUTO, AutoStartOn() ? BST_CHECKED : BST_UNCHECKED);

        HWND st = mk(L"STATIC", L"", SS_LEFT, L, y, 450, 60, S_STATUS); (void)st; y += 64;
        mk(L"BUTTON", L"保存", BS_DEFPUSHBUTTON | WS_TABSTOP, 470 - 20 - 90 - 10 - 90, y, 90, 32, IDOK);
        mk(L"BUTTON", L"取消", BS_PUSHBUTTON | WS_TABSTOP, 470 - 20 - 90, y, 90, 32, IDCANCEL); y += 32 + 16;
        // 按内容调整窗口高度
        RECT wr{ 0, 0, P(470), P(y) };
        AdjustWindowRectExForDpi(&wr, WS_CAPTION | WS_SYSMENU, FALSE, 0, GetDpiForWindow(h));
        SetWindowPos(h, nullptr, 0, 0, RW(wr), RH(wr), SWP_NOMOVE | SWP_NOZORDER);
        // 窗口打开期间先让出全局快捷键，否则在输入框里按不出来
        UnregisterHotKey(g_main, 1); UnregisterHotKey(g_main, 3);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        if (GetDlgCtrlID((HWND)l) == S_STATUS) SetTextColor(dc, RGB(200, 40, 40));
        if (GetDlgCtrlID((HWND)l) == S_DIR) { SetBkColor(dc, GetSysColor(COLOR_BTNFACE)); return (LRESULT)GetSysColorBrush(COLOR_BTNFACE); }
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_ERASEBKGND: {
        RECT cr; GetClientRect(h, &cr);
        FillRect((HDC)w, &cr, GetSysColorBrush(COLOR_BTNFACE));
        return 1;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case S_BROWSE: BrowseDir(h, d); break;
        case S_DIRDEF: d->dir.clear(); SetDirText(h, d); break;
        case IDOK: if (SettingsSave(h, d)) DestroyWindow(h); break;
        case IDCANCEL: DestroyWindow(h); break;
        }
        return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY:
        if (d) { DeleteObject(d->font); DeleteObject(d->bold); delete d; }
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        g_settings = nullptr;
        ApplyHotkeys();   // 恢复（或按新设置）注册快捷键
        TrimMemory();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void OpenSettings() {
    if (g_settings) { ShowWindow(g_settings, SW_RESTORE); SetForegroundWindow(g_settings); return; }
    INITCOMMONCONTROLSEX icc{ sizeof icc, ICC_HOTKEY_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    POINT cp; GetCursorPos(&cp);
    RECT wa = WorkAreaAt(cp);
    float s = DpiScaleAt(cp);
    int W = (int)(490 * s), H = (int)(640 * s);
    g_settings = CreateWindowExW(0, kSetClass, L"QuickShot 设置", WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        wa.left + (RW(wa) - W) / 2, wa.top + (RH(wa) - H) / 2, W, H, nullptr, nullptr, g_inst, nullptr);
    if (!g_settings) return;
    RECT wr; GetWindowRect(g_settings, &wr);   // 高度在 WM_CREATE 里调过，重新居中
    SetWindowPos(g_settings, nullptr, wa.left + (RW(wa) - RW(wr)) / 2, std::max((int)wa.top, (int)(wa.top + (RH(wa) - RH(wr)) / 2)), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(g_settings, SW_SHOW);
    SetForegroundWindow(g_settings);
}
static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_msgTaskbarCreated && m) { AddTray(); return 0; }
    switch (m) {
    case WM_HOTKEY:
        if (w == 1) StartCapture();
        else if (w == 2) EndLong(4);
        else if (w == 3) StartCapture(true);
        else if (w == 4) StopGif(true);
        return 0;
    case WM_APP_CAPTURE: StartCapture(); return 0;
    case WM_APP_SETTINGS: OpenSettings(); return 0;
    case WM_TIMER: if (w == 77) { KillTimer(h, 77); StopGif(false); } return 0;
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP) StartCapture();
        else if (LOWORD(l) == WM_RBUTTONUP) {
            HMENU mn = CreatePopupMenu();
            AppendMenuW(mn, MF_STRING, 1, (L"截图	" + g_shotKey).c_str());
            AppendMenuW(mn, MF_STRING, 4, (L"录制 GIF	" + g_gifKey).c_str());
            AppendMenuW(mn, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(mn, MF_STRING, 5, L"设置…");
            AppendMenuW(mn, MF_STRING | (AutoStartOn() ? MF_CHECKED : 0), 2, L"开机自动启动");
            AppendMenuW(mn, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(mn, MF_STRING, 3, L"退出");
            POINT pt; GetCursorPos(&pt);
            SetForegroundWindow(h);
            int cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
            PostMessageW(h, WM_NULL, 0, 0);
            DestroyMenu(mn);
            if (cmd == 1) StartCapture();
            else if (cmd == 2) SetAutoStart(!AutoStartOn());
            else if (cmd == 3) DestroyWindow(h);
            else if (cmd == 4) StartCapture(true);
            else if (cmd == 5) OpenSettings();
        }
        return 0;
    case WM_DESTROY: {
        NOTIFYICONDATAW nid{ sizeof nid }; nid.hWnd = h; nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK BorderProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}

// 测试用：QuickShot.exe --ocr-test 图片 输出.txt  （识别 + 翻译，结果写进文本文件）
static int OcrSelfTest(const wchar_t* in, const wchar_t* out) {
    Image im;
    {
        Gdiplus::Bitmap bmp(in);
        if (bmp.GetLastStatus() != Gdiplus::Ok) return 2;
        im.w = (int)bmp.GetWidth(); im.h = (int)bmp.GetHeight(); im.px.resize((size_t)im.w * im.h);
        Gdiplus::BitmapData bd{}; Gdiplus::Rect rc(0, 0, im.w, im.h);
        bd.Width = im.w; bd.Height = im.h; bd.Stride = im.w * 4; bd.PixelFormat = PixelFormat32bppRGB; bd.Scan0 = im.px.data();
        bmp.LockBits(&rc, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf, PixelFormat32bppRGB, &bd);
        bmp.UnlockBits(&bd);
    }
    RoInitialize(RO_INIT_MULTITHREADED);
    ULONGLONG t0 = GetTickCount64();
    std::wstring text, err, tr, eng;
    bool ok = OcrImage(im, text, err);
    ULONGLONG t1 = GetTickCount64();
    bool tok = ok && Translate(text, tr, eng);
    ULONGLONG t2 = GetTickCount64();
    wchar_t hdr[128]; swprintf_s(hdr, L"OCR %llu ms, translate %llu ms, engine=", t1 - t0, t2 - t1);
    std::wstring all = std::wstring(hdr) + eng + L"\n--- OCR ---\n" + (ok ? text : err) + L"\n--- TR ---\n" + (tok ? tr : L"(failed)") + L"\n";
    FILE* fp = nullptr; _wfopen_s(&fp, out, L"wb");
    if (fp) { std::string u = U8(all); fwrite(u.data(), 1, u.size(), fp); fclose(fp); }
    RoUninitialize();
    return 0;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    g_inst = hi;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    {
        int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argc == 4 && wcscmp(argv[1], L"--ocr-test") == 0) {
            Gdiplus::GdiplusStartupInput gi; Gdiplus::GdiplusStartup(&g_gdipToken, &gi, nullptr);
            int r = OcrSelfTest(argv[2], argv[3]);
            Gdiplus::GdiplusShutdown(g_gdipToken);
            return r;
        }
        if (argc >= 4 && wcscmp(argv[1], L"--gif-enc-test") == 0) {   // 测试用：把若干图片按 10cs 间隔编码成 GIF
            Gdiplus::GdiplusStartupInput gi; Gdiplus::GdiplusStartup(&g_gdipToken, &gi, nullptr);
            GifEnc E; int W = 0, H = 0, cs = 0;
            for (int i = 3; i < argc; i++) {
                Gdiplus::Bitmap bmp(argv[i]);
                if (bmp.GetLastStatus() != Gdiplus::Ok) return 2;
                int w = (int)bmp.GetWidth(), h = (int)bmp.GetHeight();
                std::vector<uint32_t> px((size_t)w * h);
                Gdiplus::BitmapData bd{}; Gdiplus::Rect rc(0, 0, w, h);
                bd.Width = w; bd.Height = h; bd.Stride = w * 4; bd.PixelFormat = PixelFormat32bppRGB; bd.Scan0 = px.data();
                bmp.LockBits(&rc, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf, PixelFormat32bppRGB, &bd);
                bmp.UnlockBits(&bd);
                if (i == 3) { W = w; H = h; E.begin(w, h); }
                if (w != W || h != H) return 3;
                E.frame(px.data(), cs); cs += 10;
            }
            E.finish(cs);
            FILE* fp = nullptr; _wfopen_s(&fp, argv[2], L"wb");
            if (!fp) return 4;
            fwrite(E.out.data(), 1, E.out.size(), fp); fclose(fp);
            return 0;
        }
        if (argc == 7 && wcscmp(argv[1], L"--gif-test") == 0) {   // 测试用：录制屏幕矩形若干毫秒
            g_testGif = RECT{ _wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[2]) + _wtoi(argv[4]), _wtoi(argv[3]) + _wtoi(argv[5]) };
            g_testGifMs = _wtoi(argv[6]);
        }
        if (argc >= 2 && wcscmp(argv[1], L"--settings") == 0) g_openSettings = true;
        if (argc == 6 && wcscmp(argv[1], L"--long-test") == 0) {   // 测试用：直接对屏幕矩形开始长截图
            g_testLong = RECT{ _wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[2]) + _wtoi(argv[4]), _wtoi(argv[3]) + _wtoi(argv[5]) };
        }
        LocalFree(argv);
    }
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"QuickShot.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = FindWindowW(L"QuickShotMain", nullptr);
        if (o) PostMessageW(o, g_openSettings ? WM_APP_SETTINGS : WM_APP_CAPTURE, 0, 0);
        return 0;
    }
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdipToken, &gsi, nullptr);

    WNDCLASSEXW wc{ sizeof wc };
    wc.hInstance = hi; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = MainProc; wc.lpszClassName = L"QuickShotMain"; RegisterClassExW(&wc);
    wc.style = CS_DBLCLKS; wc.hCursor = nullptr; wc.lpfnWndProc = OvProc; wc.lpszClassName = kOvClass; RegisterClassExW(&wc);
    wc.style = CS_DBLCLKS | CS_DROPSHADOW; wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL); wc.lpfnWndProc = PinProc; wc.lpszClassName = kPinClass; RegisterClassExW(&wc);
    wc.style = 0; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.lpfnWndProc = LongProc; wc.lpszClassName = kLongClass; RegisterClassExW(&wc);
    wc.style = CS_DROPSHADOW; wc.lpfnWndProc = BorderProc; wc.lpszClassName = kBorderClass; wc.hbrBackground = CreateSolidBrush(ACCENT); RegisterClassExW(&wc);
    wc.style = 0; wc.lpfnWndProc = BorderProc; wc.lpszClassName = kGifBorderClass; wc.hbrBackground = CreateSolidBrush(RGB(230, 40, 40)); RegisterClassExW(&wc);
    wc.hbrBackground = nullptr; wc.lpfnWndProc = GifProc; wc.lpszClassName = kGifClass; RegisterClassExW(&wc);
    wc.style = 0; wc.hbrBackground = nullptr; wc.lpfnWndProc = TransProc; wc.lpszClassName = kTransClass;
    g_icon = MakeTrayIcon(GetSystemMetrics(SM_CXSMICON) * 2);
    wc.hIcon = g_icon; wc.hIconSm = g_icon;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = SettingsProc; wc.lpszClassName = kSetClass; RegisterClassExW(&wc);

    LoadConfig();
    g_main = CreateWindowExW(0, L"QuickShotMain", L"QuickShot", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hi, nullptr);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray();
    {
        std::wstring err = ApplyHotkeys();
        if (!err.empty()) Balloon(L"QuickShot", (err + L"可以在托盘菜单「设置…」里换一个。").c_str());
    }
    if (g_openSettings) OpenSettings();
    TrimMemory();
    if (g_testLong.right > g_testLong.left) StartLong(g_testLong);
    if (g_testGif.right > g_testGif.left) { StartGif(g_testGif); SetTimer(g_main, 77, g_testGifMs, nullptr); }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_settings && IsDialogMessageW(g_settings, &msg)) continue;   // Tab 切换、回车保存、Esc 取消
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && g_edit && msg.hwnd == g_edit) { CommitText(); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            HWND root = GetAncestor(msg.hwnd, GA_ROOT);
            wchar_t cls[64];
            if (root && GetClassNameW(root, cls, 64) && wcscmp(cls, kTransClass) == 0) { DestroyWindow(root); continue; }
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == 'A' && GetKeyState(VK_CONTROL) < 0) {
            wchar_t cls[16];
            if (GetClassNameW(msg.hwnd, cls, 16) && _wcsicmp(cls, L"Edit") == 0) { SendMessageW(msg.hwnd, EM_SETSEL, 0, -1); continue; }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(g_gdipToken);
    if (mtx) CloseHandle(mtx);
    return 0;
}
