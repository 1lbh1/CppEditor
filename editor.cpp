// CppEditor - 原生 Win32 C/C++ 编辑器（纯 Win32 API，静态链接，无第三方 DLL 依赖）
// 功能：打开 / 保存 / 另存为 / 查找 / 编译成 EXE / 编译成 DLL / 编译并运行 / 显示编译输出
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cwchar>

#ifndef WC_ERR_INVALID_CHARS
#define WC_ERR_INVALID_CHARS 0x00000080
#endif

#ifndef EM_GETTEXTRANGE
#define EM_GETTEXTRANGE (WM_USER + 43)
#endif
#ifndef EN_DBLCLK
#define EN_DBLCLK 0x0300
#endif

typedef struct _cpp_charrange { LONG cpMin; LONG cpMax; } CPP_CHARRANGE;
struct CppTextRange { CPP_CHARRANGE chrg; LPWSTR lpstrText; };

#define APP_NAME    L"C++ 编辑器"
#define APP_VERSION L"1.0.0"

enum {
    IDM_NEW = 1001, IDM_OPEN, IDM_SAVE, IDM_SAVEAS, IDM_EXIT,
    IDM_UNDO = 1101, IDM_CUT, IDM_COPY, IDM_PASTE, IDM_SELALL, IDM_FIND, IDM_FINDNEXT, IDM_REPLACE,
    IDM_COMPILE = 1201, IDM_RUN, IDM_MKEXE, IDM_MKDLL, IDM_RUNUI, IDM_OPENBUILD,
    IDM_CLEAN, IDM_SETCC, IDM_INSTALL, IDM_SETTINGS,
    IDM_HELP = 1301, IDM_ABOUT, IDM_UNINSTALL, IDM_CHECKUPDATE, IDM_NETACCEL,
    IDM_RECENT0 = 1401, IDM_RECENT1, IDM_RECENT2, IDM_RECENT3, IDM_RECENT4, IDM_RECENTCLR
};

static std::wstring g_recent[5];

#define IDC_EDIT        2001
#define IDC_OUT         2002
#define IDC_STATUS      2003
#define IDC_SPLIT       2004

#define BTN_FIRST       3001

#define TIMER_PUMP      1
#define TIMER_UPDATE    2
#define RCDATA_UPDATE   200

static HWND  g_hMain = NULL, g_hEdit = NULL, g_hOut = NULL, g_hStatus = NULL;
static HWND  g_hButtons[32] = {0};
static int   g_btnW[32] = {0};
static int   g_btnId[32] = {0};
static int   g_btnIcon[32] = {0};
static std::wstring g_btnText[32];
static int   g_nButtons = 0;
static int   g_hotId = 0;
static bool  g_trackMouse = false;
static HFONT g_hFont = NULL, g_hUIFont = NULL;
static std::wstring g_path;          // 当前文件完整路径
static bool  g_dirty = false;
static bool  g_loading = false;
static int   g_outHeight = 190;      // 输出区高度
static bool  g_dragSplit = false;

static std::wstring g_compiler;      // g++ 完整路径
static bool  g_building = false;
static PROCESS_INFORMATION g_pi = {0, 0, 0, 0};
static HANDLE g_hReadPipe = NULL;
static int   g_buildMode = 0;
static bool  g_useGbk = true;       // 编译器是否支持 -fexec-charset=GBK        // 0=仅编译 1=运行 2=EXE 3=DLL
static std::wstring g_lastExe;

// ---------------- 外观设置 ----------------
struct UiSettings {
    int      fontSize;
    COLORREF bg, fg, gutBg, gutFg;
};
static UiSettings g_set = { 21, RGB(252, 252, 252), RGB(24, 24, 24), RGB(240, 240, 242), RGB(150, 150, 155) };
static HWND   g_hGutter = NULL;
static HBRUSH g_brEdit = NULL;
static int    g_gutterW = 56;
static int    g_packType = 0;   // 0=EXE 1=DLL
static int    g_packMode = 0;   // 0=静态 1=动态
static HWND   g_hSettings = NULL;

// ---------------- 主题配色（工具栏 / 行号 / 状态栏） ----------------
static bool IsDarkUi() {
    int lum = (GetRValue(g_set.bg) * 299 + GetGValue(g_set.bg) * 587 + GetBValue(g_set.bg) * 114) / 1000;
    return lum < 110;
}
static COLORREF UiToolBg()    { return IsDarkUi() ? RGB(32, 34, 38)   : RGB(247, 248, 251); }
static COLORREF UiToolHot()   { return IsDarkUi() ? RGB(54, 60, 72)   : RGB(228, 237, 250); }
static COLORREF UiToolPress() { return IsDarkUi() ? RGB(72, 80, 96)   : RGB(206, 220, 244); }
static COLORREF UiToolTxt()   { return IsDarkUi() ? RGB(226, 228, 234) : RGB(38, 42, 50); }
static COLORREF UiToolSub()   { return IsDarkUi() ? RGB(140, 146, 158) : RGB(128, 134, 144); }
static COLORREF UiLine()      { return IsDarkUi() ? RGB(52, 56, 62)   : RGB(222, 226, 232); }

#define SET_KEY L"Software\\CppEditor\\Settings"

static void ShowSettings();
static void ShowReplace();
static void Layout(HWND hwnd);
static void UpdateStatusBar();
static HMENU BuildMenu();
static void InvalidateGutter();

// ---------------- 字符串工具 ----------------
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::wstring A2W(const char* s) {
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s, -1, &w[0], n);
    w.resize(n - 1);
    return w;
}

// 编译器输出既可能是 GBK 也可能是 UTF-8，试一下
static std::wstring OutToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), NULL, 0);
    if (n > 0) {
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
        return w;
    }
    return A2W(s.c_str());
}

static std::wstring GetFileNamePart(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return (i == std::wstring::npos) ? p : p.substr(i + 1);
}

static std::wstring GetDirPart(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return (i == std::wstring::npos) ? std::wstring() : p.substr(0, i);
}

static std::wstring StripExt(const std::wstring& p) {
    size_t i = p.find_last_of(L'.');
    size_t j = p.find_last_of(L"\\/");
    if (i == std::wstring::npos || (j != std::wstring::npos && i < j)) return p;
    return p.substr(0, i);
}

static std::wstring GetExt(const std::wstring& p) {
    size_t i = p.find_last_of(L'.');
    size_t j = p.find_last_of(L"\\/");
    if (i == std::wstring::npos || (j != std::wstring::npos && i < j)) return L"";
    std::wstring e = p.substr(i);
    for (auto& c : e) c = (wchar_t)towlower(c);
    return e;
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ---------------- 文件读写（UTF-8 无 BOM 保存） ----------------
static bool LoadFileUtf8(const std::wstring& path, std::wstring& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; sz.QuadPart = 0;
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart > 64LL * 1024 * 1024) { CloseHandle(h); return false; }
    std::string buf; buf.resize((size_t)sz.QuadPart);
    DWORD read = 0, total = 0;
    while (total < (DWORD)buf.size()) {
        if (!ReadFile(h, &buf[total], (DWORD)buf.size() - total, &read, NULL) || read == 0) break;
        total += read;
    }
    CloseHandle(h);
    buf.resize(total);

    if (buf.size() >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB &&
        (unsigned char)buf[2] == 0xBF) {
        buf = buf.substr(3);
        out = Utf8ToWide(buf);
        return true;
    }
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, buf.c_str(), (int)buf.size(), NULL, 0);
    if (n > 0) {
        out.assign(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, buf.c_str(), (int)buf.size(), &out[0], n);
    } else {
        out = A2W(buf.c_str());
    }
    return true;
}

static bool SaveFileUtf8(const std::wstring& path, const std::wstring& text) {
    std::string s = WideToUtf8(text);
    for (auto& c : s) if (c == '\n') { }   // 保持原样
    // 统一换行成 CRLF
    std::string crlf;
    crlf.reserve(s.size() + 64);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) crlf += "\r\n";
        else crlf += s[i];
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, crlf.data(), (DWORD)crlf.size(), &wr, NULL);
    CloseHandle(h);
    return ok && wr == crlf.size();
}

// 编辑器里的文本统一成 \n，便于编译和统计
static std::wstring GetEditorText() {
    int len = GetWindowTextLengthW(g_hEdit);
    if (len <= 0) return std::wstring();
    std::wstring s(len + 1, L'\0');
    GetWindowTextW(g_hEdit, &s[0], len + 1);
    s.resize(len);
    std::wstring r; r.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') { if (i + 1 < s.size() && s[i + 1] == '\n') continue; r += L'\n'; }
        else r += s[i];
    }
    return r;
}

static void SetEditorText(const std::wstring& text) {
    // EDIT 控件需要 CRLF 才能正确换行
    std::wstring crlf; crlf.reserve(text.size() + 64);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) crlf += L"\r\n";
        else if (text[i] == L'\r') { }
        else crlf += text[i];
    }
    g_loading = true;
    SetWindowTextW(g_hEdit, crlf.c_str());
    g_loading = false;
    g_dirty = false;
    SendMessageW(g_hEdit, EM_SETSEL, 0, 0);
}

// ---------------- 设置读写 ----------------
static DWORD RegGetDword(HKEY root, const wchar_t* sub, const wchar_t* name, DWORD def) {
    HKEY k = NULL; DWORD v = def, sz = sizeof(v), type = 0;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE*)&v, &sz) != ERROR_SUCCESS || type != REG_DWORD)
            v = def;
        RegCloseKey(k);
    }
    return v;
}

static std::wstring RegGetStr(HKEY root, const wchar_t* sub, const wchar_t* name) {
    HKEY k = NULL; std::wstring out;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[1024]; DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ)
            out = buf;
        RegCloseKey(k);
    }
    return out;
}

static void LoadRecent() {
    for (int i = 0; i < 5; ++i) {
        wchar_t name[16];
        swprintf(name, 16, L"Recent%d", i);
        wchar_t buf[MAX_PATH * 2] = {0};
        DWORD sz = sizeof(buf);
        HKEY k = NULL;
        std::wstring got;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, SET_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
            if (RegQueryValueExW(k, name, NULL, NULL, (BYTE*)buf, &sz) == ERROR_SUCCESS) got = buf;
            RegCloseKey(k);
        }
        g_recent[i] = got;
    }
}

static void SaveRecent() {
    HKEY k = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SET_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL)
        != ERROR_SUCCESS) return;
    for (int i = 0; i < 5; ++i) {
        wchar_t name[16];
        swprintf(name, 16, L"Recent%d", i);
        if (g_recent[i].empty()) RegDeleteValueW(k, name);
        else RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)g_recent[i].c_str(),
                            (DWORD)(g_recent[i].size() * 2 + 2));
    }
    RegCloseKey(k);
}

static void AddRecent(const std::wstring& path) {
    if (path.empty()) return;
    int pos = -1;
    for (int i = 0; i < 5; ++i) if (_wcsicmp(g_recent[i].c_str(), path.c_str()) == 0) { pos = i; break; }
    if (pos == 0) return;
    if (pos > 0) for (int i = pos; i > 0; --i) g_recent[i] = g_recent[i - 1];
    else for (int i = 4; i > 0; --i) g_recent[i] = g_recent[i - 1];
    g_recent[0] = path;
    SaveRecent();
    if (g_hMain) {
        HMENU m = GetMenu(g_hMain);
        if (m) {
            HMENU um = BuildMenu();
            SetMenu(g_hMain, um);
            DrawMenuBar(g_hMain);
            DestroyMenu(m);
        }
    }
}

static void LoadSettings() {
    LoadRecent();
    g_useGbk = (RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"NoGbk", 0) == 0);
    g_set.fontSize = (int)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"FontSize", 21);
    if (g_set.fontSize < 12) g_set.fontSize = 12;
    if (g_set.fontSize > 42) g_set.fontSize = 42;
    g_set.bg    = (COLORREF)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"Bg", RGB(252, 252, 252));
    g_set.fg    = (COLORREF)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"Fg", RGB(24, 24, 24));
    g_set.gutBg = (COLORREF)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"GutterBg", RGB(240, 240, 242));
    g_set.gutFg = (COLORREF)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"GutterFg", RGB(150, 150, 155));
    g_packType  = (int)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"PackType", 0);
    g_packMode  = (int)RegGetDword(HKEY_CURRENT_USER, SET_KEY, L"PackMode", 0);
    std::wstring cc = RegGetStr(HKEY_CURRENT_USER, SET_KEY, L"Compiler");
    if (!cc.empty() && FileExists(cc)) g_compiler = cc;
}

static void SaveSettings() {
    HKEY k = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SET_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL)
        != ERROR_SUCCESS) return;
    DWORD v;
    v = (DWORD)g_set.fontSize; RegSetValueExW(k, L"FontSize", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_set.bg;       RegSetValueExW(k, L"Bg", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_set.fg;       RegSetValueExW(k, L"Fg", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_set.gutBg;    RegSetValueExW(k, L"GutterBg", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_set.gutFg;    RegSetValueExW(k, L"GutterFg", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_packType;     RegSetValueExW(k, L"PackType", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = (DWORD)g_packMode;     RegSetValueExW(k, L"PackMode", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    v = g_useGbk ? 0 : 1;      RegSetValueExW(k, L"NoGbk", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
    if (!g_compiler.empty())
        RegSetValueExW(k, L"Compiler", 0, REG_SZ, (const BYTE*)g_compiler.c_str(),
                       (DWORD)(g_compiler.size() * 2 + 2));
    RegCloseKey(k);
}

static void RebuildFonts() {
    if (g_hFont) { DeleteObject(g_hFont); g_hFont = NULL; }
    g_hFont = CreateFontW(-g_set.fontSize, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FIXED_PITCH | FF_MODERN, L"Consolas");
    if (g_hEdit) SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    if (g_hOut)  SendMessageW(g_hOut, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    if (g_hGutter) SendMessageW(g_hGutter, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void RebuildBrushes() {
    if (g_brEdit) { DeleteObject(g_brEdit); g_brEdit = NULL; }
    g_brEdit = CreateSolidBrush(g_set.bg);
}

// ---------------- 行号栏 ----------------
static void DrawGutter(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    if (!dc) return;
    RECT rc; GetClientRect(h, &rc);
    HBRUSH br = CreateSolidBrush(g_set.gutBg);
    FillRect(dc, &rc, br);
    DeleteObject(br);

    HFONT old = (HFONT)SelectObject(dc, g_hFont);
    TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
    int lh = tm.tmHeight;
    if (lh < 4) lh = 16;

    int first = (int)SendMessageW(g_hEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
    int total = (int)SendMessageW(g_hEdit, EM_GETLINECOUNT, 0, 0);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, g_set.gutFg);

    int cur = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)-1, 0) + 1;
    bool dk = IsDarkUi();

    int y = 1;
    for (int i = 0; y < rc.bottom; ++i) {
        int ln = first + i + 1;
        if (ln > total) break;
        wchar_t buf[16];
        swprintf(buf, 16, L"%d", ln);
        if (ln == cur) {
            HBRUSH hb = CreateSolidBrush(dk ? RGB(44, 52, 66) : RGB(226, 236, 250));
            RECT hr = { 2, y, rc.right - 2, y + lh };
            FillRect(dc, &hr, hb);
            DeleteObject(hb);
            SetTextColor(dc, dk ? RGB(140, 185, 255) : RGB(24, 96, 200));
        } else {
            SetTextColor(dc, g_set.gutFg);
        }
        RECT r = { 4, y, rc.right - 12, y + lh };
        DrawTextW(dc, buf, -1, &r, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        y += lh;
    }
    SelectObject(dc, old);
    EndPaint(h, &ps);
}

static void InvalidateGutter() {
    if (g_hGutter) InvalidateRect(g_hGutter, NULL, FALSE);
}

static LRESULT CALLBACK Gutter_Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: DrawGutter(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: SetFocus(g_hEdit); return 0;
    case WM_SETFONT: return 0;
    default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

// ---------------- 编辑区增强：缩放 / 自动缩进 / 括号补全 / 多行缩进 ----------------
static std::wstring GetEditorTextSub(int a, int b) {
    if (b <= a) return std::wstring();
    std::wstring buf((size_t)(b - a) + 2, L'\0');
    CppTextRange tr;
    tr.chrg.cpMin = a;
    tr.chrg.cpMax = b;
    tr.lpstrText = &buf[0];
    SendMessageW(g_hEdit, EM_GETTEXTRANGE, 0, (LPARAM)&tr);
    size_t n = wcslen(buf.c_str());
    buf.resize(n);
    return buf;
}

static void ApplySettingsFontOnly() {
    RebuildFonts();
    if (g_hMain) Layout(g_hMain);
    InvalidateGutter();
    if (g_hMain) InvalidateRect(g_hMain, NULL, TRUE);
    UpdateStatusBar();
}

static WNDPROC g_oldEditProc = NULL;

static std::wstring LineIndentOf(int caret) {
    // 取光标所在行行首的空白
    int line = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)caret, 0);
    int start = (int)SendMessageW(g_hEdit, EM_LINEINDEX, line, 0);
    if (start < 0) return L"";
    int len = (int)SendMessageW(g_hEdit, EM_LINELENGTH, start, 0);
    wchar_t* buf = new wchar_t[len + 2];
    *(WORD*)buf = (WORD)(len + 1);
    SendMessageW(g_hEdit, EM_GETLINE, line, (LPARAM)buf);
    buf[len] = 0;
    std::wstring line_txt(buf, len);
    delete[] buf;
    std::wstring ind;
    for (size_t i = 0; i < line_txt.size(); ++i) {
        if (line_txt[i] == L' ' || line_txt[i] == L'\t') ind.push_back(line_txt[i]);
        else break;
    }
    return ind;
}

static void ZoomFont(int delta) {
    int ns = g_set.fontSize + delta;
    if (ns < 12) ns = 12;
    if (ns > 42) ns = 42;
    if (ns == g_set.fontSize) return;
    g_set.fontSize = ns;
    ApplySettingsFontOnly();
    SaveSettings();
}

static void IndentSelection(bool outdent) {
    DWORD sel = (DWORD)SendMessageW(g_hEdit, EM_GETSEL, 0, 0);
    int s0 = LOWORD(sel), s1 = HIWORD(sel);
    int l0 = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)s0, 0);
    int l1 = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)s1, 0);
    if (l1 > l0 && s1 == (int)SendMessageW(g_hEdit, EM_LINEINDEX, l1, 0)) l1--;  // 选区末尾正好在行首
    if (l1 < l0) l1 = l0;

    int i0 = (int)SendMessageW(g_hEdit, EM_LINEINDEX, l0, 0);
    int i1 = (int)SendMessageW(g_hEdit, EM_LINEINDEX, l1, 0);
    int i1e = i1 + (int)SendMessageW(g_hEdit, EM_LINELENGTH, i1, 0);

    SendMessageW(g_hEdit, EM_SETSEL, i0, i1e);
    std::wstring block = GetEditorTextSub(i0, i1e);

    std::wstring out;
    size_t pos = 0;
    while (pos <= block.size()) {
        size_t nl = block.find(L'\r', pos);
        std::wstring ln = (nl == std::wstring::npos) ? block.substr(pos) : block.substr(pos, nl - pos);
        if (outdent) {
            if (!ln.empty() && ln[0] == L'\t') ln.erase(0, 1);
            else {
                int sp = 0;
                while (sp < 4 && sp < (int)ln.size() && ln[sp] == L' ') ++sp;
                ln.erase(0, sp);
            }
        } else {
            ln = L"    " + ln;
        }
        out += ln;
        if (nl == std::wstring::npos) break;
        out += L"\r\n";
        pos = nl + 2;
        if (pos > block.size()) break;
    }
    SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)out.c_str());
    SendMessageW(g_hEdit, EM_SETSEL, i0, i0 + (int)out.size());
}

static LRESULT CALLBACK Edit_Sub(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEWHEEL: {
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            int d = GET_WHEEL_DELTA_WPARAM(wp);
            ZoomFont(d > 0 ? 1 : -1);
            return 0;
        }
        break;
    }
    case WM_CONTEXTMENU: {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"撤销");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, 2, L"剪切");
        AppendMenuW(m, MF_STRING, 3, L"复制");
        AppendMenuW(m, MF_STRING, 4, L"粘贴");
        AppendMenuW(m, MF_STRING, 5, L"全选");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, 6, L"查找…");
        AppendMenuW(m, MF_STRING, 7, L"替换…");
        DWORD sel = (DWORD)SendMessageW(h, EM_GETSEL, 0, 0);
        if (LOWORD(sel) == HIWORD(sel)) { EnableMenuItem(m, 2, MF_BYCOMMAND | MF_GRAYED); EnableMenuItem(m, 3, MF_BYCOMMAND | MF_GRAYED); }
        POINT pt; GetCursorPos(&pt);
        int r = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, h, NULL);
        DestroyMenu(m);
        switch (r) {
        case 1: SendMessageW(h, WM_UNDO, 0, 0); break;
        case 2: SendMessageW(h, WM_CUT, 0, 0); break;
        case 3: SendMessageW(h, WM_COPY, 0, 0); break;
        case 4: SendMessageW(h, WM_PASTE, 0, 0); break;
        case 5: SendMessageW(h, EM_SETSEL, 0, -1); break;
        case 6: SendMessageW(g_hMain, WM_COMMAND, IDM_FIND, 0); break;
        case 7: SendMessageW(g_hMain, WM_COMMAND, IDM_REPLACE, 0); break;
        }
        return 0;
    }
    case WM_KEYUP:
        if (wp == VK_UP || wp == VK_DOWN || wp == VK_LEFT || wp == VK_RIGHT ||
            wp == VK_HOME || wp == VK_END || wp == VK_PRIOR || wp == VK_NEXT) {
            InvalidateGutter(); UpdateStatusBar();
        }
        break;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        InvalidateGutter(); UpdateStatusBar();
        break;
    case WM_KEYDOWN: {
        if (wp == VK_TAB) {
            DWORD sel = (DWORD)SendMessageW(h, EM_GETSEL, 0, 0);
            int s0 = LOWORD(sel), s1 = HIWORD(sel);
            int l0 = (int)SendMessageW(h, EM_LINEFROMCHAR, (WPARAM)s0, 0);
            int l1 = (int)SendMessageW(h, EM_LINEFROMCHAR, (WPARAM)s1, 0);
            bool multi = (s1 > s0) && (l1 > l0);
            if (multi) { IndentSelection((GetKeyState(VK_SHIFT) & 0x8000) != 0); return 0; }
            if (GetKeyState(VK_SHIFT) & 0x8000) { IndentSelection(true); return 0; }
        }
        break;
    }
    case WM_CHAR: {
        wchar_t ch = (wchar_t)wp;
        if (ch == L'\r') {
            DWORD sel = (DWORD)SendMessageW(h, EM_GETSEL, 0, 0);
            std::wstring ind = LineIndentOf(LOWORD(sel));
            std::wstring ins = L"\r\n" + ind;
            SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)ins.c_str());
            return 0;
        }
        const wchar_t* pairs = L"()[]{}";
        for (int i = 0; pairs[i]; i += 2) {
            if (ch == pairs[i]) {
                DWORD sel = (DWORD)SendMessageW(h, EM_GETSEL, 0, 0);
                int s0 = LOWORD(sel), s1 = HIWORD(sel);
                if (s1 > s0) {
                    std::wstring inner = GetEditorTextSub(s0, s1);
                    std::wstring all;
                    all.push_back(ch); all += inner; all.push_back(pairs[i + 1]);
                    SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)all.c_str());
                    SendMessageW(h, EM_SETSEL, s0 + 1, s0 + 1 + (int)inner.size());
                    return 0;
                }
                wchar_t two[3] = { ch, pairs[i + 1], 0 };
                SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)two);
                SendMessageW(h, EM_SETSEL, s0 + 1, s0 + 1);
                return 0;
            }
        }
        if (ch == L'"' || ch == L'\'') {
            DWORD sel = (DWORD)SendMessageW(h, EM_GETSEL, 0, 0);
            int s0 = LOWORD(sel), s1 = HIWORD(sel);
            if (s1 == s0) {
                wchar_t two[3] = { ch, ch, 0 };
                SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)two);
                SendMessageW(h, EM_SETSEL, s0 + 1, s0 + 1);
                return 0;
            }
        }
        break;
    }
    }
    return CallWindowProcW(g_oldEditProc, h, msg, wp, lp);
}

// ---------------- 编译器探测 ----------------
static std::wstring FindExe(const wchar_t* name) {
    wchar_t buf[MAX_PATH * 2] = {0};
    if (SearchPathW(NULL, name, NULL, MAX_PATH * 2, buf, NULL)) {
        if (FileExists(buf)) return buf;
    }
    return L"";
}

static std::wstring DetectCompiler() {
    // 1) 随程序一起安装的便携版编译器（安装目录下 toolchain\bin）
    wchar_t self[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, self, MAX_PATH)) {
        std::wstring dir(self);
        size_t pos = dir.find_last_of(L"\\");
        if (pos != std::wstring::npos) {
            dir = dir.substr(0, pos);
            std::wstring rel[] = { L"\\toolchain\\bin\\g++.exe", L"\\mingw64\\bin\\g++.exe" };
            for (auto& r : rel) if (FileExists(dir + r)) return dir + r;
        }
    }
    // 2) PATH 里现成的
    std::wstring p = FindExe(L"g++.exe");
    if (!p.empty()) return p;

    const wchar_t* dirs[] = {
        L"C:\\msys64\\mingw64\\bin", L"C:\\msys64\\ucrt64\\bin", L"C:\\msys64\\clang64\\bin",
        L"C:\\mingw64\\bin", L"C:\\mingw32\\bin", L"C:\\MinGW\\bin", L"C:\\TDM-GCC-64\\bin",
        L"C:\\w64devkit\\bin", L"C:\\Program Files\\mingw64\\bin", L"C:\\msys64\\ucrt64\\bin"
    };
    for (auto d : dirs) {
        std::wstring f = std::wstring(d) + L"\\g++.exe";
        if (FileExists(f)) return f;
    }
    wchar_t local[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local))) {
        std::wstring base(local);
        std::wstring cand[] = {
            base + L"\\Programs\\mingw64\\bin\\g++.exe",
            base + L"\\Microsoft\\WinGet\\Packages\\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\\mingw64\\bin\\g++.exe"
        };
        for (auto& c : cand) if (FileExists(c)) return c;
    }
    return L"";
}

static void UpdateTitle() {
    std::wstring name = g_path.empty() ? L"未命名" : GetFileNamePart(g_path);
    std::wstring t = name + (g_dirty ? L" •" : L"") + L" — " + APP_NAME;
    SetWindowTextW(g_hMain, t.c_str());
}

static std::wstring g_sb[4];

static void DrawStatusPart(LPDRAWITEMSTRUCT d) {
    RECT r = d->rcItem;
    bool dk = IsDarkUi();
    COLORREF bg = dk ? RGB(34, 38, 46) : RGB(241, 243, 246);
    COLORREF fg = dk ? RGB(198, 205, 214) : RGB(70, 76, 84);
    HBRUSH b = CreateSolidBrush(bg);
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
    HPEN pn = CreatePen(PS_SOLID, 1, dk ? RGB(56, 62, 72) : RGB(219, 223, 229));
    HGDIOBJ op = SelectObject(d->hDC, pn);
    MoveToEx(d->hDC, r.left, r.top, NULL); LineTo(d->hDC, r.right, r.top);
    SelectObject(d->hDC, op); DeleteObject(pn);

    if (d->itemData) {
        SetBkMode(d->hDC, TRANSPARENT);
        SetTextColor(d->hDC, fg);
        HFONT of = (HFONT)SelectObject(d->hDC, g_hUIFont);
        RECT tr = r;
        tr.left += 10; tr.right -= 6;
        DrawTextW(d->hDC, (LPCWSTR)d->itemData, -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(d->hDC, of);
    }
}

static void UpdateStatusBar() {
    if (!g_hStatus) return;
    RECT rc; GetClientRect(g_hMain, &rc);
    int W = rc.right - rc.left;
    if (W < 460) W = 460;

    int parts[4];
    parts[0] = (int)(W * 0.26);
    parts[1] = (int)(W * 0.46);
    parts[2] = (int)(W * 0.72);
    parts[3] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);

    int line = (int)SendMessageW(g_hEdit, EM_LINEFROMCHAR, (WPARAM)-1, 0);
    int idx  = (int)SendMessageW(g_hEdit, EM_LINEINDEX, line, 0);
    DWORD sel = (DWORD)SendMessageW(g_hEdit, EM_GETSEL, 0, 0);
    int s0 = LOWORD(sel), s1 = HIWORD(sel);
    int col = s0 - idx; if (col < 0) col = 0;
    int lines = (int)SendMessageW(g_hEdit, EM_GETLINECOUNT, 0, 0);

    wchar_t b1[128];
    if (s1 > s0) swprintf(b1, 128, L"行 %d  列 %d   已选 %d 字符", line + 1, col + 1, s1 - s0);
    else         swprintf(b1, 128, L"行 %d  列 %d   共 %d 行", line + 1, col + 1, lines);
    g_sb[0] = b1;

    wchar_t b2[64];
    swprintf(b2, 64, L"UTF-8 · 字号 %d", g_set.fontSize);
    g_sb[1] = b2;

    g_sb[2] = g_compiler.empty() ? L"未配置编译器（点齿轮）"
                                 : (L"编译器 · " + GetFileNamePart(g_compiler));
    g_sb[3] = g_path.empty() ? L"未保存的新文件" : g_path;

    for (int i = 0; i < 4; ++i)
        SendMessageW(g_hStatus, SB_SETTEXTW, i | SBT_OWNERDRAW, (LPARAM)g_sb[i].c_str());
    InvalidateRect(g_hStatus, NULL, TRUE);
}

// ---------------- 输出区 ----------------
static void AppendOutput(const std::wstring& s) {
    int len = GetWindowTextLengthW(g_hOut);
    SendMessageW(g_hOut, EM_SETSEL, len, len);
    SendMessageW(g_hOut, EM_REPLACESEL, FALSE, (LPARAM)s.c_str());
    SendMessageW(g_hOut, EM_SCROLLCARET, 0, 0);
}

// 从输出框里解析 "路径:行:列:" 或 "行:列:"，回车跳转
static void JumpFromOutput() {
    int line = (int)SendMessageW(g_hOut, EM_LINEFROMCHAR, (WPARAM)-1, 0);
    int len = (int)SendMessageW(g_hOut, EM_LINELENGTH, (WPARAM)-1, 0);
    if (len <= 0) return;
    std::wstring buf((size_t)len + 2, L'\0');
    CppTextRange tr;
    int st = (int)SendMessageW(g_hOut, EM_LINEINDEX, line, 0);
    tr.chrg.cpMin = st; tr.chrg.cpMax = st + len;
    tr.lpstrText = &buf[0];
    SendMessageW(g_hOut, EM_GETTEXTRANGE, 0, (LPARAM)&tr);
    std::wstring txt(buf.c_str());

    // 找 "数字:数字" 形式
    std::vector<int> nums;
    for (size_t i = 0; i < txt.size(); ) {
        if (iswdigit(txt[i])) {
            int v = 0; size_t j = i;
            while (j < txt.size() && iswdigit(txt[j])) { v = v * 10 + (txt[j] - L'0'); ++j; }
            nums.push_back(v);
            i = j;
        } else ++i;
        if (nums.size() >= 3) break;
    }
    int targetLine = 0, targetCol = 1;
    if (nums.size() >= 2) { targetLine = nums[0]; targetCol = nums[1]; }
    else return;
    if (targetLine < 1) return;

    int idx = (int)SendMessageW(g_hEdit, EM_LINEINDEX, targetLine - 1, 0);
    if (idx < 0) return;
    int pos = idx + (targetCol > 0 ? targetCol - 1 : 0);
    SendMessageW(g_hEdit, EM_SETSEL, pos, pos);
    SetFocus(g_hEdit);
    SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
}

static void ClearOutput() {
    SetWindowTextW(g_hOut, L"");
}

// ---------------- 布局 ----------------
static int MeasureCharW() {
    HDC dc = GetDC(g_hEdit ? g_hEdit : g_hMain);
    HFONT old = (HFONT)SelectObject(dc, g_hFont);
    TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g_hEdit ? g_hEdit : g_hMain, dc);
    return tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : (g_set.fontSize / 2);
}

static void Layout(HWND hwnd) {
    if (!hwnd) return;
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);

    RECT sr; GetWindowRect(g_hStatus, &sr);
    int statusH = sr.bottom - sr.top;
    int toolbarH = 60;
    int splitH = 8;
    int avail = H - statusH - toolbarH - splitH;
    if (avail < 140) avail = 140;

    if (g_outHeight > avail - 100) g_outHeight = avail - 100;
    if (g_outHeight < 70) g_outHeight = 70;
    int editH = avail - g_outHeight;

    int x = 12, y = 10;
    for (int i = 0; i < g_nButtons; ++i) {
        int w = g_btnW[i];
        if (w < 0) { x += 16; continue; }
        HWND b = g_hButtons[i];
        if (!b) continue;
        if (w <= 0) w = 96;
        MoveWindow(b, x, y, w, 40, TRUE);
        x += w + 6;
    }

    // 行号栏宽度
    int cw = MeasureCharW();
    g_gutterW = cw * 4 + 24;
    if (g_gutterW < 56) g_gutterW = 56;

    if (g_hGutter) MoveWindow(g_hGutter, 0, toolbarH, g_gutterW, editH, TRUE);
    MoveWindow(g_hEdit, g_gutterW, toolbarH, W - g_gutterW, editH, TRUE);
    MoveWindow(GetDlgItem(hwnd, IDC_SPLIT), 0, toolbarH + editH, W, splitH, TRUE);
    MoveWindow(g_hOut, 0, toolbarH + editH + splitH, W, g_outHeight, TRUE);
    InvalidateGutter();
}

// ---------------- 文件动作 ----------------
static void DoNew() {
    if (g_dirty) {
        int r = MessageBoxW(g_hMain, L"当前文件有未保存的修改，要保存吗？", APP_NAME,
                            MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return;
        if (r == IDYES) SendMessageW(g_hMain, WM_COMMAND, IDM_SAVE, 0);
        if (g_dirty) return;
    }
    g_path.clear();
    SetEditorText(L"");
    UpdateTitle();
    UpdateStatusBar();
}

static bool AskSave() {
    if (!g_dirty) return true;
    int r = MessageBoxW(g_hMain, L"当前文件有未保存的修改，要保存吗？", APP_NAME,
                        MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) {
        SendMessageW(g_hMain, WM_COMMAND, IDM_SAVE, 0);
        return !g_dirty;
    }
    return true;
}

static void OpenPath(const std::wstring& path) {
    if (FileExists(path)) AddRecent(path);
    std::wstring text;
    if (!LoadFileUtf8(path, text)) {
        MessageBoxW(g_hMain, L"文件打不开（可能太大或没有权限）。", APP_NAME, MB_ICONERROR);
        return;
    }
    g_path = path;
    SetEditorText(text);
    UpdateTitle();
    UpdateStatusBar();
    ClearOutput();
}

static void DoOpen() {
    if (!AskSave()) return;
    wchar_t file[MAX_PATH] = {0};
    OPENFILENAMEW ofn; ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hMain;
    ofn.lpstrFilter = L"C/C++ 文件\0*.c;*.cpp;*.cc;*.cxx;*.h;*.hpp;*.txt\0"
                      L"C 源文件\0*.c\0C++ 源文件\0*.cpp;*.cc;*.cxx\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;

    OpenPath(file);
}

static bool DoSaveAs() {
    wchar_t file[MAX_PATH] = {0};
    if (!g_path.empty()) wcsncpy(file, g_path.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn; ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hMain;
    ofn.lpstrFilter = L"C++ 源文件\0*.cpp\0C 源文件\0*.c\0头文件\0*.h\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"cpp";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (!GetSaveFileNameW(&ofn)) return false;

    g_path = file;
    return true;
}

static bool DoSave(bool forceSaveAs) {
    if (g_path.empty() || forceSaveAs) {
        if (!DoSaveAs()) return false;
    }
    if (FileExists(g_path)) CopyFileW(g_path.c_str(), (g_path + L".bak").c_str(), FALSE);
    if (!SaveFileUtf8(g_path, GetEditorText())) {
        MessageBoxW(g_hMain, L"保存失败（文件可能被占用或没有权限）。", APP_NAME, MB_ICONERROR);
        return false;
    }
    g_dirty = false;
    UpdateTitle();
    UpdateStatusBar();
    return true;
}

// ---------------- 编译 ----------------
static std::wstring Quote(const std::wstring& s) {
    return L"\"" + s + L"\"";
}

static bool EnsureSource() {
    if (g_path.empty() || g_dirty) {
        if (!DoSave(false)) return false;
    }
    return true;
}

static void FinishBuild(DWORD rc);

static void DoBuild(int mode) {
    if (g_building) {
        MessageBoxW(g_hMain, L"上一个编译还没结束，等一下。", APP_NAME, MB_ICONINFORMATION);
        return;
    }
    if (g_compiler.empty()) {
        g_compiler = DetectCompiler();
    }
    if (g_compiler.empty()) {
        if (MessageBoxW(g_hMain,
                L"还没配置编译器。\n请到「设置」（工具栏右边那个齿轮）里选一下 g++.exe 的路径。",
                APP_NAME, MB_OKCANCEL | MB_ICONWARNING) == IDOK)
            ShowSettings();
        return;
    }
    if (!EnsureSource()) return;

    std::wstring src = g_path;
    std::wstring dir = GetDirPart(src);
    std::wstring name = StripExt(GetFileNamePart(src));
    std::wstring ext = GetExt(src);

    std::wstring outDir = dir + L"\\" + (mode >= 2 ? L"dist" : L"build");
    SHCreateDirectoryExW(NULL, outDir.c_str(), NULL);

    std::wstring target = outDir + L"\\" + name + (mode == 3 ? L".dll" : L".exe");

    std::wstring cmd = Quote(g_compiler) + L" " + Quote(src) + L" -o " + Quote(target);
    cmd += L" -O2 -Wall -finput-charset=UTF-8";
    if (g_useGbk) cmd += L" -fexec-charset=GBK";
    if (ext == L".c") cmd += L" -std=c11";
    else if (ext != L".h" && ext != L".hpp") cmd += L" -std=c++17";
    if (mode == 3) cmd += L" -shared";
    else cmd += L" -static";
    cmd += L" -s";

    ClearOutput();
    AppendOutput(L"$ " + cmd + L"\r\n\r\n");

    SECURITY_ATTRIBUTES sa; ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hWrite = NULL;
    if (!CreatePipe(&g_hReadPipe, &hWrite, &sa, 0)) {
        AppendOutput(L"创建管道失败。\r\n");
        return;
    }
    SetHandleInformation(g_hReadPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = NULL;

    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);

    ZeroMemory(&g_pi, sizeof(g_pi));
    BOOL ok = CreateProcessW(NULL, buf.data(), NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, dir.empty() ? NULL : dir.c_str(), &si, &g_pi);
    CloseHandle(hWrite);
    if (!ok) {
        AppendOutput(L"启动编译器失败，检查 g++ 路径是否正确。\r\n");
        CloseHandle(g_hReadPipe);
        g_hReadPipe = NULL;
        return;
    }

    g_buildMode = mode;
    g_building = true;
    g_lastExe = target;
    SetTimer(g_hMain, TIMER_PUMP, 60, NULL);
    for (int i = 0; i < g_nButtons; ++i) EnableWindow(g_hButtons[i], FALSE);
}

static void PumpBuild() {
    if (!g_building) return;

    for (;;) {
        DWORD avail = 0;
        if (!g_hReadPipe || !PeekNamedPipe(g_hReadPipe, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
        char tmp[4096];
        DWORD n = 0;
        if (!ReadFile(g_hReadPipe, tmp, (avail > sizeof(tmp) - 1) ? sizeof(tmp) - 1 : avail, &n, NULL) || n == 0) break;
        tmp[n] = 0;
        std::wstring w = OutToWide(tmp);
        AppendOutput(w);
    }

    DWORD wr = WaitForSingleObject(g_pi.hProcess, 0);
    if (wr != WAIT_OBJECT_0) return;

    // 收尾
    for (;;) {
        DWORD avail = 0;
        if (!g_hReadPipe || !PeekNamedPipe(g_hReadPipe, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
        char tmp[4096];
        DWORD n = 0;
        if (!ReadFile(g_hReadPipe, tmp, (avail > sizeof(tmp) - 1) ? sizeof(tmp) - 1 : avail, &n, NULL) || n == 0) break;
        tmp[n] = 0;
        AppendOutput(OutToWide(tmp));
    }

    DWORD code = 0;
    GetExitCodeProcess(g_pi.hProcess, &code);
    CloseHandle(g_pi.hProcess);
    CloseHandle(g_pi.hThread);
    g_pi.hProcess = NULL; g_pi.hThread = NULL;
    if (g_hReadPipe) { CloseHandle(g_hReadPipe); g_hReadPipe = NULL; }
    KillTimer(g_hMain, TIMER_PUMP);
    g_building = false;
    for (int i = 0; i < g_nButtons; ++i) EnableWindow(g_hButtons[i], TRUE);

    FinishBuild(code);
}

static std::wstring GetOutText() {
    int n = GetWindowTextLengthW(g_hOut);
    if (n <= 0) return std::wstring();
    std::wstring b((size_t)n + 1, L'\0');
    GetWindowTextW(g_hOut, &b[0], n + 1);
    b.resize((size_t)n);
    return b;
}

static void FinishBuild(DWORD rc) {
    if (rc != 0 && g_useGbk) {
        std::wstring o = GetOutText();
        if (o.find(L"iconv") != std::wstring::npos) {
            g_useGbk = false;
            SaveSettings();
            AppendOutput(L"\r\n[自动调整] 这个编译器不带 iconv，无法输出 GBK 编码，已改用 UTF-8 重新编译……\r\n\r\n");
            DoBuild(g_buildMode);
            return;
        }
    }
    if (rc != 0) {
        AppendOutput(L"\r\n[编译失败] 返回码 ");
        wchar_t b[32]; swprintf(b, 32, L"%u", rc);
        AppendOutput(b);
        AppendOutput(L"\r\n");
        return;
    }
    if (g_buildMode == 0) {
        AppendOutput(L"\r\n[编译成功] 输出：" + g_lastExe + L"\r\n");
    } else if (g_buildMode == 2) {
        AppendOutput(L"\r\n[打包成功] EXE：" + g_lastExe + L"\r\n");
    } else if (g_buildMode == 3) {
        AppendOutput(L"\r\n[打包成功] DLL：" + g_lastExe + L"\r\n");
    } else if (g_buildMode == 1) {
        AppendOutput(L"\r\n[编译成功] 开始运行…\r\n\r\n");
        // 运行程序并接管输出
        SECURITY_ATTRIBUTES sa; ZeroMemory(&sa, sizeof(sa));
        sa.nLength = sizeof(sa); sa.bInheritHandle = TRUE;
        HANDLE hWrite = NULL;
        if (!CreatePipe(&g_hReadPipe, &hWrite, &sa, 0)) return;
        SetHandleInformation(g_hReadPipe, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWrite; si.hStdError = hWrite;
        std::wstring cmd = Quote(g_lastExe);
        std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
        std::wstring dir = GetDirPart(g_lastExe);
        ZeroMemory(&g_pi, sizeof(g_pi));
        if (CreateProcessW(NULL, buf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW,
                           NULL, dir.c_str(), &si, &g_pi)) {
            CloseHandle(hWrite);
            g_building = true;
            g_buildMode = 4;   // 运行中
            SetTimer(g_hMain, TIMER_PUMP, 60, NULL);
            return;
        }
        CloseHandle(hWrite);
        CloseHandle(g_hReadPipe);
        g_hReadPipe = NULL;
    }
    if (g_buildMode == 4) {
        AppendOutput(L"\r\n[程序结束]\r\n");
    }
}

// ---------------- 菜单 ----------------
static HMENU BuildMenu() {
    HMENU m = CreateMenu();
    HMENU f = CreatePopupMenu();
    AppendMenuW(f, MF_STRING, IDM_NEW, L"新建(&N)\tCtrl+N");
    AppendMenuW(f, MF_STRING, IDM_OPEN, L"打开(&O)…\tCtrl+O");
    AppendMenuW(f, MF_STRING, IDM_SAVE, L"保存(&S)\tCtrl+S");
    AppendMenuW(f, MF_STRING, IDM_SAVEAS, L"另存为(&A)…");
    AppendMenuW(f, MF_SEPARATOR, 0, NULL);

    HMENU r = CreatePopupMenu();
    int cnt = 0;
    for (int i = 0; i < 5; ++i) {
        if (g_recent[i].empty()) continue;
        std::wstring label = L"&" + std::to_wstring(cnt + 1) + L"  " + GetFileNamePart(g_recent[i])
                             + L"   (" + GetDirPart(g_recent[i]) + L")";
        AppendMenuW(r, MF_STRING, IDM_RECENT0 + i, label.c_str());
        ++cnt;
    }
    if (cnt == 0) AppendMenuW(r, MF_STRING | MF_GRAYED, 0, L"（暂无记录）");
    else { AppendMenuW(r, MF_SEPARATOR, 0, NULL); AppendMenuW(r, MF_STRING, IDM_RECENTCLR, L"清除记录"); }
    AppendMenuW(f, MF_POPUP, (UINT_PTR)r, L"最近打开(&R)");

    AppendMenuW(f, MF_SEPARATOR, 0, NULL);
    AppendMenuW(f, MF_STRING, IDM_EXIT, L"退出(&X)");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)f, L"文件(&F)");

    HMENU e = CreatePopupMenu();
    AppendMenuW(e, MF_STRING, IDM_UNDO, L"撤销\tCtrl+Z");
    AppendMenuW(e, MF_SEPARATOR, 0, NULL);
    AppendMenuW(e, MF_STRING, IDM_CUT, L"剪切\tCtrl+X");
    AppendMenuW(e, MF_STRING, IDM_COPY, L"复制\tCtrl+C");
    AppendMenuW(e, MF_STRING, IDM_PASTE, L"粘贴\tCtrl+V");
    AppendMenuW(e, MF_STRING, IDM_SELALL, L"全选\tCtrl+A");
    AppendMenuW(e, MF_SEPARATOR, 0, NULL);
    AppendMenuW(e, MF_STRING, IDM_FIND, L"查找(&F)…\tCtrl+F");
    AppendMenuW(e, MF_STRING, IDM_FINDNEXT, L"查找下一个\tF3");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)e, L"编辑(&E)");

    HMENU b = CreatePopupMenu();
    AppendMenuW(b, MF_STRING, IDM_COMPILE, L"编译(&C)\tF7");
    AppendMenuW(b, MF_STRING, IDM_RUN, L"编译并运行(&R)\tF5");
    AppendMenuW(b, MF_SEPARATOR, 0, NULL);
    AppendMenuW(b, MF_STRING, IDM_MKEXE, L"打包成 EXE\tF8");
    AppendMenuW(b, MF_STRING, IDM_MKDLL, L"打包成 DLL(kernel)");
    AppendMenuW(b, MF_STRING, IDM_RUNUI, L"在终端窗口里运行");
    AppendMenuW(b, MF_SEPARATOR, 0, NULL);
    AppendMenuW(b, MF_STRING, IDM_OPENBUILD, L"打开输出目录");
    AppendMenuW(b, MF_STRING, IDM_CLEAN, L"清理 build / dist");
    AppendMenuW(b, MF_SEPARATOR, 0, NULL);
    AppendMenuW(b, MF_STRING, IDM_SETCC, L"选择编译器(&P)…");
    AppendMenuW(b, MF_STRING, IDM_INSTALL, L"安装到本机 / 创建快捷方式");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)b, L"构建(&B)");

    HMENU h = CreatePopupMenu();
    AppendMenuW(h, MF_STRING, IDM_HELP, L"使用说明");
    AppendMenuW(h, MF_STRING, IDM_ABOUT, L"关于");
    AppendMenuW(h, MF_SEPARATOR, 0, NULL);
    AppendMenuW(h, MF_STRING, IDM_CHECKUPDATE, L"检查更新(从 GitHub)");
    AppendMenuW(h, MF_STRING, IDM_NETACCEL, L"网络加速(GitHub 测速写 hosts)");
    AppendMenuW(h, MF_SEPARATOR, 0, NULL);
    AppendMenuW(h, MF_STRING, IDM_UNINSTALL, L"卸载此程序");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)h, L"帮助(&H)");
    return m;
}

// ---- 工具栏图标 ----
enum { IC_NEW = 0, IC_OPEN, IC_SAVE, IC_BUILD, IC_RUN, IC_EXE, IC_DLL, IC_FIND, IC_REPLACE, IC_GEAR };

static void DrawGearIcon(HDC dc, RECT rc, COLORREF col) {
    int cx = (rc.left + rc.right) / 2, cy = (rc.top + rc.bottom) / 2;
    int R = (rc.right - rc.left < rc.bottom - rc.top ? rc.right - rc.left : rc.bottom - rc.top) / 2 - 1;
    if (R < 5) return;
    int r = R * 76 / 100, rin = R * 32 / 100;
    POINT pts[16];
    for (int i = 0; i < 16; ++i) {
        double a = 3.14159265358979 * 2.0 * i / 16.0 - 3.14159265358979 / 2.0;
        int rad = (i % 2 == 0) ? R : r;
        pts[i].x = cx + (int)(rad * cos(a));
        pts[i].y = cy + (int)(rad * sin(a));
    }
    HBRUSH br = CreateSolidBrush(col);
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Polygon(dc, pts, 16);
    HBRUSH hole = CreateSolidBrush(IsDarkUi() ? UiToolBg() : UiToolBg());
    SelectObject(dc, hole);
    HPEN pen2 = CreatePen(PS_SOLID, 1, IsDarkUi() ? UiToolBg() : UiToolBg());
    SelectObject(dc, pen2);
    Ellipse(dc, cx - rin, cy - rin, cx + rin, cy + rin);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(hole); DeleteObject(pen); DeleteObject(pen2);
}

static void DrawToolIcon(HDC dc, int kind, RECT r, COLORREF col) {
    int w = r.right - r.left, h = r.bottom - r.top;
    HPEN pen = CreatePen(PS_SOLID, 2, col);
    HPEN pen1 = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    int l = r.left, t = r.top;

    switch (kind) {
    case IC_NEW: {
        SelectObject(dc, pen1);
        Rectangle(dc, l + 3, t + 1, l + w - 4, t + h - 1);
        MoveToEx(dc, l + 3, t + 6, NULL); LineTo(dc, l + w - 4, t + 6);
        SelectObject(dc, pen);
        MoveToEx(dc, l + w / 2 - 1, t + 10, NULL); LineTo(dc, l + w / 2 - 1, t + h - 4);
        MoveToEx(dc, l + w / 2 - 5, t + h - 7, NULL); LineTo(dc, l + w / 2 + 3, t + h - 7);
        break;
    }
    case IC_OPEN: {
        SelectObject(dc, pen1);
        POINT p1[6] = { {l + 1, t + h - 3}, {l + 1, t + 5}, {l + w / 2 - 2, t + 5},
                        {l + w / 2, t + 2}, {l + w - 2, t + 2}, {l + w - 2, t + h - 3} };
        Polygon(dc, p1, 6);
        MoveToEx(dc, l + 1, t + h - 3, NULL); LineTo(dc, l + w - 2, t + h - 3);
        break;
    }
    case IC_SAVE: {
        SelectObject(dc, pen1);
        Rectangle(dc, l + 2, t + 2, l + w - 3, t + h - 2);
        Rectangle(dc, l + 6, t + 2, l + w - 7, t + 8);
        Rectangle(dc, l + 5, t + h - 9, l + w - 6, t + h - 2);
        break;
    }
    case IC_BUILD: {
        // 锤子
        MoveToEx(dc, l + 4, t + h - 3, NULL); LineTo(dc, l + w - 6, t + 7);
        SelectObject(dc, GetStockObject(LTGRAY_BRUSH));
        POINT hd[4] = { {l + w - 9, t + 2}, {l + w - 1, t + 5}, {l + w - 5, t + 11}, {l + w - 13, t + 8} };
        Polygon(dc, hd, 4);
        break;
    }
    case IC_RUN: {
        HBRUSH br = CreateSolidBrush(col);
        SelectObject(dc, br);
        POINT tri[3] = { {l + 5, t + 3}, {l + w - 3, t + h / 2}, {l + 5, t + h - 3} };
        Polygon(dc, tri, 3);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        DeleteObject(br);
        break;
    }
    case IC_EXE:
    case IC_DLL: {
        SelectObject(dc, pen1);
        Rectangle(dc, l + 2, t + 4, l + w - 4, t + h - 2);
        MoveToEx(dc, l + 2, t + 8, NULL); LineTo(dc, l + w - 4, t + 8);
        if (kind == IC_EXE) {
            SelectObject(dc, pen);
            MoveToEx(dc, l + 3, t + 1, NULL); LineTo(dc, l + w - 9, t + 1);
            MoveToEx(dc, l + w - 6, t + 4, NULL); LineTo(dc, l + w - 3, t + 1);
            MoveToEx(dc, l + w - 6, t - 2 + 4, NULL); LineTo(dc, l + w - 3, t + 1);
        } else {
            HFONT of = (HFONT)SelectObject(dc, g_hUIFont);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, col);
            RECT tr = { l, t + 8, l + w, t + h };
            DrawTextW(dc, L"D", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, of);
        }
        break;
    }
    case IC_FIND: {
        SelectObject(dc, pen);
        Ellipse(dc, l + 2, t + 2, l + w - 8, t + h - 8);
        MoveToEx(dc, l + w - 8, t + h - 8, NULL); LineTo(dc, l + w - 2, t + h - 2);
        break;
    }
    case IC_REPLACE: {
        SelectObject(dc, pen1);
        Rectangle(dc, l + 1, t + 3, l + 7, t + 9);
        Rectangle(dc, l + w - 8, t + h - 9, l + w - 2, t + h - 3);
        SelectObject(dc, pen);
        MoveToEx(dc, l + 9, t + 6, NULL); LineTo(dc, l + w - 9, t + 6);
        MoveToEx(dc, l + w - 12, t + 3, NULL); LineTo(dc, l + w - 9, t + 6);
        MoveToEx(dc, l + 9, t + h - 6, NULL); LineTo(dc, l + w - 9, t + h - 6);
        MoveToEx(dc, l + 12, t + h - 9, NULL); LineTo(dc, l + 9, t + h - 6);
        break;
    }
    case IC_GEAR: {
        DrawGearIcon(dc, r, col);
        break;
    }
    }
    SelectObject(dc, op); SelectObject(dc, ob);
    DeleteObject(pen); DeleteObject(pen1);
}

static void DrawToolBtn(LPDRAWITEMSTRUCT d) {
    int idx = -1;
    for (int i = 0; i < g_nButtons; ++i) if ((int)d->CtlID == g_btnId[i]) { idx = i; break; }
    if (idx < 0) return;
    RECT r = d->rcItem;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool pr = (d->itemState & ODS_SELECTED) != 0;
    bool hot = (!dis && (g_hotId == g_btnId[idx]));
    HDC dc = d->hDC;

    HBRUSH bg = CreateSolidBrush(pr ? UiToolPress() : (hot ? UiToolHot() : UiToolBg()));
    FillRect(dc, &r, bg);
    DeleteObject(bg);

    if (hot || pr) {
        COLORREF bc = IsDarkUi() ? RGB(66, 104, 162) : RGB(190, 212, 244);
        HBRUSH br = CreateSolidBrush(IsDarkUi() ? RGB(44, 50, 60) : RGB(255, 255, 255));
        HPEN pn = CreatePen(PS_SOLID, 1, bc);
        HGDIOBJ ob2 = SelectObject(dc, br), op2 = SelectObject(dc, pn);
        RoundRect(dc, r.left + 2, r.top + 6, r.right - 2, r.bottom - 7, 12, 12);
        SelectObject(dc, ob2); SelectObject(dc, op2);
        DeleteObject(br); DeleteObject(pn);
    }

    COLORREF col = dis ? UiToolSub() : UiToolTxt();
    if (!dis) {
        if (g_btnId[idx] == IDM_RUN) col = RGB(40, 158, 92);
        else if (g_btnId[idx] == IDM_MKEXE || g_btnId[idx] == IDM_MKDLL) col = RGB(210, 122, 30);
        else if (g_btnId[idx] == IDM_COMPILE) col = RGB(66, 118, 200);
    }
    RECT ir = { r.left + 12, (r.top + r.bottom) / 2 - 9, r.left + 30, (r.top + r.bottom) / 2 + 9 };
    DrawToolIcon(dc, g_btnIcon[idx], ir, col);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, dis ? UiToolSub() : UiToolTxt());
    HFONT old = (HFONT)SelectObject(dc, g_hUIFont);
    RECT tr = r;
    tr.left += 36; tr.right -= 4;
    DrawTextW(dc, g_btnText[idx].c_str(), -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void AddButton(HWND hwnd, const wchar_t* text, int id, int width, int icon) {
    if (g_nButtons >= 32) return;
    HWND b = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                           0, 0, width, 40, hwnd, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(b, WM_SETFONT, (WPARAM)g_hUIFont, TRUE);
    g_btnW[g_nButtons] = width;
    g_btnId[g_nButtons] = id;
    g_btnIcon[g_nButtons] = icon;
    g_btnText[g_nButtons] = text;
    g_hButtons[g_nButtons++] = b;
}

static void AddSeparator(HWND) {
    if (g_nButtons >= 32) return;
    g_btnW[g_nButtons] = -1;
    g_btnId[g_nButtons] = 0;
    g_btnIcon[g_nButtons] = 0;
    g_hButtons[g_nButtons++] = NULL;
}

// ---------------- 关于 / 帮助 ----------------
// ---------------- 自动更新 ----------------
// 把内嵌的 CppUpdate.exe 释放出来（安装目录可写就放安装目录，否则放 %LOCALAPPDATA%）
static std::wstring EnsureUpdater() {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    std::wstring dir(self);
    size_t pos = dir.find_last_of(L"\\");
    if (pos != std::wstring::npos) dir = dir.substr(0, pos);
    std::wstring a = dir + L"\\CppUpdate.exe";
    if (FileExists(a)) return a;

    wchar_t local[MAX_PATH] = {0};
    std::wstring b;
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local))) {
        b = std::wstring(local) + L"\\CppEditor\\CppUpdate.exe";
        SHCreateDirectoryExW(NULL, (std::wstring(local) + L"\\CppEditor").c_str(), NULL);
        if (FileExists(b)) return b;
    }

    HRSRC hr = FindResourceW(NULL, MAKEINTRESOURCEW(RCDATA_UPDATE), RT_RCDATA);
    if (!hr) return a;
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!hg) return a;
    void* data = LockResource(hg);
    DWORD sz = SizeofResource(NULL, hr);
    if (!data || !sz) return a;

    std::wstring target = b.empty() ? a : b;
    HANDLE f = CreateFileW(target.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return a;
    DWORD wr = 0;
    WriteFile(f, data, sz, &wr, NULL);
    CloseHandle(f);
    return (wr == sz) ? target : a;
}

// 启动后台更新器；mode: 0=自动检查 1=强制检查 2=只做 hosts 加速（要提权）
static void LaunchUpdater(int mode) {
    std::wstring up = EnsureUpdater();
    if (!FileExists(up)) return;

    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);

    std::wstring args;
    if (mode == 2) {
        args = L"--hosts";
        SHELLEXECUTEINFOW sei; ZeroMemory(&sei, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.lpVerb = L"runas";
        sei.lpFile = up.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_SHOWNORMAL;
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        if (ShellExecuteExW(&sei) && sei.hProcess) CloseHandle(sei.hProcess);
        return;
    }

    args = L"--check --app \"";
    args += self;
    args += L"\"";
    if (mode == 1) args += L" --force";

    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    std::wstring cmd = L"\"" + up + L"\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (CreateProcessW(NULL, buf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW,
                       NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

static void ShowAbout() {
    std::wstring msg = std::wstring(APP_NAME) + L"  v" + APP_VERSION +
        L"\n\n原生 Win32 程序，C++ 编写，静态链接，不需要任何运行库或 Python。\n\n"
        L"· 打开 / 保存 / 另存为\n"
        L"· F7 编译，F5 编译并运行\n"
        L"· F8 打包成 EXE，或打包成 DLL\n"
        L"· 编译靠 g++（MinGW-w64），程序本身不依赖它\n";
    MessageBoxW(g_hMain, msg.c_str(), L"关于", MB_ICONINFORMATION);
}

static void ShowHelp() {
    MessageBoxW(g_hMain,
        L"1. Ctrl+N 新建，Ctrl+O 打开，Ctrl+S 保存。\n"
        L"2. F7 编译，输出显示在下面；F5 编译并直接运行。\n"
        L"3. F8 打包成 EXE（dist 目录），菜单里还可以打包成 DLL。\n"
        L"4. 需要键盘输入的程序，用“构建 → 在终端窗口里运行”。\n"
        L"5. 首次使用要先装 g++：构建 → 选择编译器 里指定 g++.exe。\n"
        L"6. 可以同时开多个窗口，各窗口互不影响，数据不互通。",
        L"使用说明", MB_ICONINFORMATION);
}

// ---------------- 卸载 ----------------
static void DoUninstallSelf() {
    if (MessageBoxW(g_hMain, L"确定要卸载 C++ 编辑器吗？\n（会删除程序文件和右键菜单、快捷方式）",
                    L"卸载", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;

    // 1) 删快捷方式
    wchar_t appdata[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        std::wstring lnk = std::wstring(appdata) +
            L"\\Microsoft\\Windows\\Start Menu\\Programs\\C++ 编辑器.lnk";
        DeleteFileW(lnk.c_str());
    }
    wchar_t desktop[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desktop))) {
        std::wstring lnk = std::wstring(desktop) + L"\\C++ 编辑器.lnk";
        DeleteFileW(lnk.c_str());
    }

    // 2) 删注册表卸载项
    RegDeleteKeyW(HKEY_CURRENT_USER,
                  L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CppEditor");

    // 3) 删自己：先挪到 temp 再删
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wchar_t temp[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, temp);
    std::wstring tmpDel = std::wstring(temp) + L"cppeditor_uninst.bat";
    FILE* f = _wfopen(tmpDel.c_str(), L"wb");
    if (f) {
        std::string s =
            "@echo off\r\n"
            "ping 127.0.0.1 -n 3 >nul\r\n"
            "del /f /q \"";
        s += WideToUtf8(self);
        s += "\"\r\n"
             "rmdir /s /q \"";
        std::wstring dir = GetDirPart(self);
        s += WideToUtf8(dir);
        s += "\"\r\n"
             "del /f /q \"%~f0\"\r\n";
        fwrite(s.data(), 1, s.size(), f);
        fclose(f);

        std::wstring cmd = L"cmd.exe /c \"" + tmpDel + L"\"";
        STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
        PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
        std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
        CreateProcessW(NULL, buf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
        if (pi.hProcess) CloseHandle(pi.hProcess);
        if (pi.hThread) CloseHandle(pi.hThread);
    }
    DestroyWindow(g_hMain);
}

// ---------------- 安装（自己写注册表、建快捷方式） ----------------
static void CreateShortcut(const std::wstring& lnkPath, const std::wstring& exePath) {
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellLinkW* psl = NULL;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   IID_IShellLinkW, (void**)&psl))) {
        psl->SetPath(exePath.c_str());
        psl->SetWorkingDirectory(GetDirPart(exePath).c_str());
        psl->SetDescription(L"C/C++ 编辑器");
        IPersistFile* ppf = NULL;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
            ppf->Save(lnkPath.c_str(), TRUE);
            ppf->Release();
        }
        psl->Release();
    }
    CoUninitialize();
}

static void DoInstallSelf() {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);

    wchar_t local[MAX_PATH] = {0};
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local);
    std::wstring dir = std::wstring(local) + L"\\Programs\\CppEditor";
    SHCreateDirectoryExW(NULL, dir.c_str(), NULL);
    std::wstring dst = dir + L"\\CppEditor.exe";

    if (_wcsicmp(self, dst.c_str()) != 0) {
        if (!CopyFileW(self, dst.c_str(), FALSE)) {
            MessageBoxW(g_hMain, L"复制文件失败，可能目标正在运行。", APP_NAME, MB_ICONERROR);
            return;
        }
    }

    // 注册表卸载信息
    HKEY k = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CppEditor",
            0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        std::wstring disp = APP_NAME, ver = APP_VERSION, pub = L"CppEditor";
        std::wstring icon = dst + L",0";
        std::wstring uninst = L"\"" + dst + L"\" --uninstall";
        std::wstring loc = dir;
        DWORD size = 0;
        RegSetValueExW(k, L"DisplayName", 0, REG_SZ, (const BYTE*)disp.c_str(), (DWORD)(disp.size() * 2 + 2));
        RegSetValueExW(k, L"DisplayVersion", 0, REG_SZ, (const BYTE*)ver.c_str(), (DWORD)(ver.size() * 2 + 2));
        RegSetValueExW(k, L"Publisher", 0, REG_SZ, (const BYTE*)pub.c_str(), (DWORD)(pub.size() * 2 + 2));
        RegSetValueExW(k, L"DisplayIcon", 0, REG_SZ, (const BYTE*)icon.c_str(), (DWORD)(icon.size() * 2 + 2));
        RegSetValueExW(k, L"UninstallString", 0, REG_SZ, (const BYTE*)uninst.c_str(), (DWORD)(uninst.size() * 2 + 2));
        RegSetValueExW(k, L"InstallLocation", 0, REG_SZ, (const BYTE*)loc.c_str(), (DWORD)(loc.size() * 2 + 2));
        RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (const BYTE*)&size, sizeof(DWORD));
        DWORD one = 1;
        RegSetValueExW(k, L"EstimatedSize", 0, REG_DWORD, (const BYTE*)&one, sizeof(DWORD));
        RegCloseKey(k);
    }

    // 快捷方式
    wchar_t appdata[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        CreateShortcut(std::wstring(appdata) +
                       L"\\Microsoft\\Windows\\Start Menu\\Programs\\C++ 编辑器.lnk", dst);
    }
    wchar_t desktop[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desktop))) {
        CreateShortcut(std::wstring(desktop) + L"\\C++ 编辑器.lnk", dst);
    }

    std::wstring msg = L"安装完成！\n\n位置：" + dst +
        L"\n\n已经创建开始菜单和桌面快捷方式，也可以在“设置 → 应用”里卸载。";
    MessageBoxW(g_hMain, msg.c_str(), L"安装", MB_ICONINFORMATION);
}

// ---------------- 查找 ----------------
static FINDREPLACEW g_fr;
static HWND g_hFindDlg = NULL;
static wchar_t g_findBuf[512] = {0};
static bool g_findInit = false;

static void DoFind() {
    ZeroMemory(&g_fr, sizeof(g_fr));
    g_fr.lStructSize = sizeof(g_fr);
    g_fr.hwndOwner = g_hMain;
    g_fr.lpstrFindWhat = g_findBuf;
    g_fr.wFindWhatLen = 512;
    g_fr.Flags = FR_DOWN;
    g_hFindDlg = FindTextW(&g_fr);
    if (g_hFindDlg) g_findInit = true;
}

static void DoFindNext() {
    if (!g_findInit) { DoFind(); return; }
    DWORD sel = (DWORD)SendMessageW(g_hEdit, EM_GETSEL, 0, 0);
    g_fr.hwndOwner = g_hMain;
    g_fr.lpstrFindWhat = g_findBuf;
    g_fr.wFindWhatLen = 512;
    if (!FindTextW(&g_fr)) {
        MessageBoxW(g_hMain, L"没有找到。", APP_NAME, MB_ICONINFORMATION);
    }
    (void)sel;
}

// ---------------- 齿轮 & 设置 ----------------
#define IDD_SETTINGS 200
#define IDD_REPLACE  210
#define IDC_R_FIND   6201
#define IDC_R_REPL   6202
#define IDC_R_CASE   6203
#define IDC_R_NEXT   6204
#define IDC_R_DO     6205
#define IDC_R_ALL    6206
#define IDC_S_FONT   6001
#define IDC_S_BG     6002
#define IDC_S_FG     6003
#define IDC_S_GBG    6004
#define IDC_S_GFG    6005
#define IDC_S_CC     6006
#define IDC_S_BROWSE 6007
#define IDC_S_EXE    6008
#define IDC_S_DLL    6009
#define IDC_S_STATIC 6010
#define IDC_S_DYN    6011
#define IDC_S_OK     6012
#define IDC_S_CANCEL 6013
#define IDC_S_LIGHT  6014
#define IDC_S_DARK   6015

static COLORREF g_tmpBg, g_tmpFg, g_tmpGbg, g_tmpGfg;
static int g_tmpFont;

static void DrawGear(HDC dc, RECT rc, COLORREF col) {
    int cx = (rc.left + rc.right) / 2, cy = (rc.top + rc.bottom) / 2;
    int R = (rc.right - rc.left < rc.bottom - rc.top ? rc.right - rc.left : rc.bottom - rc.top) / 2 - 2;
    if (R < 5) return;
    int r = R * 78 / 100, rin = R * 30 / 100;
    POINT pts[16];
    for (int i = 0; i < 16; ++i) {
        double a = 3.14159265358979 * 2.0 * i / 16.0 - 3.14159265358979 / 2.0;
        int rad = (i % 2 == 0) ? R : r;
        pts[i].x = cx + (int)(rad * cos(a));
        pts[i].y = cy + (int)(rad * sin(a));
    }
    HBRUSH br = CreateSolidBrush(col);
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Polygon(dc, pts, 16);
    HBRUSH hole = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
    SelectObject(dc, hole);
    HPEN pen2 = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_BTNFACE));
    SelectObject(dc, pen2);
    Ellipse(dc, cx - rin, cy - rin, cx + rin, cy + rin);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(hole); DeleteObject(pen); DeleteObject(pen2);
}

static HWND S_Ctl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                  int x, int y, int w, int h, int id) {
    HWND c = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                           parent, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_hUIFont, TRUE);
    return c;
}

static void DrawColorBtn(LPDRAWITEMSTRUCT d, COLORREF col, const wchar_t* label) {
    RECT r = d->rcItem;
    FillRect(d->hDC, &r, GetSysColorBrush(COLOR_BTNFACE));
    if (d->itemState & ODS_SELECTED)
        DrawEdge(d->hDC, &r, BDR_SUNKENOUTER | BDR_SUNKENINNER, BF_RECT);
    else
        DrawEdge(d->hDC, &r, BDR_RAISEDOUTER | BDR_RAISEDINNER, BF_RECT);
    RECT sw = { r.left + 8, r.top + 6, r.left + 70, r.bottom - 6 };
    HBRUSH b = CreateSolidBrush(col);
    FillRect(d->hDC, &sw, b);
    DeleteObject(b);
    FrameRect(d->hDC, &sw, (HBRUSH)GetStockObject(GRAY_BRUSH));
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, GetSysColor(COLOR_BTNTEXT));
    RECT tr = { r.left + 82, r.top, r.right - 6, r.bottom };
    DrawTextW(d->hDC, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static void ApplySettings() {
    RebuildFonts();
    RebuildBrushes();
    if (g_hMain) {
        Layout(g_hMain);
        for (int i = 0; i < g_nButtons; ++i) if (g_hButtons[i]) InvalidateRect(g_hButtons[i], NULL, TRUE);
        InvalidateRect(g_hMain, NULL, TRUE);
        UpdateWindow(g_hMain);
    }
    UpdateStatusBar();
}

static void PickColor(HWND owner, COLORREF* target, HWND btn, const wchar_t* label) {
    COLORREF custom[16] = {0};
    CHOOSECOLORW cc; ZeroMemory(&cc, sizeof(cc));
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = owner;
    cc.lpCustColors = custom;
    cc.rgbResult = *target;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        *target = cc.rgbResult;
        InvalidateRect(btn, NULL, TRUE);
    }
    (void)label;
}

static INT_PTR CALLBACK Settings_Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        g_hSettings = hwnd;
        g_tmpFont = g_set.fontSize;
        g_tmpBg = g_set.bg; g_tmpFg = g_set.fg;
        g_tmpGbg = g_set.gutBg; g_tmpGfg = g_set.gutFg;
        SetDlgItemInt(hwnd, IDC_S_FONT, (UINT)g_tmpFont, FALSE);
        SetDlgItemTextW(hwnd, IDC_S_CC, g_compiler.c_str());
        CheckRadioButton(hwnd, IDC_S_EXE, IDC_S_DLL, g_packType == 1 ? IDC_S_DLL : IDC_S_EXE);
        CheckRadioButton(hwnd, IDC_S_STATIC, IDC_S_DYN, g_packMode == 1 ? IDC_S_DYN : IDC_S_STATIC);
        return TRUE;
    }
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT d = (LPDRAWITEMSTRUCT)lp;
        if (d->CtlID == IDC_S_BG)  { DrawColorBtn(d, g_tmpBg,  L"编辑区背景色"); return TRUE; }
        if (d->CtlID == IDC_S_FG)  { DrawColorBtn(d, g_tmpFg,  L"正文字色");   return TRUE; }
        if (d->CtlID == IDC_S_GBG) { DrawColorBtn(d, g_tmpGbg, L"行号栏背景色"); return TRUE; }
        if (d->CtlID == IDC_S_GFG) { DrawColorBtn(d, g_tmpGfg, L"行号文字色"); return TRUE; }
        return FALSE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        switch (id) {
        case IDOK: {
            BOOL ok = FALSE;
            UINT v = GetDlgItemInt(hwnd, IDC_S_FONT, &ok, FALSE);
            if (ok && v >= 12 && v <= 42) g_set.fontSize = (int)v;
            g_set.bg = g_tmpBg; g_set.fg = g_tmpFg;
            g_set.gutBg = g_tmpGbg; g_set.gutFg = g_tmpGfg;
            g_packType = (IsDlgButtonChecked(hwnd, IDC_S_DLL) == BST_CHECKED) ? 1 : 0;
            g_packMode = (IsDlgButtonChecked(hwnd, IDC_S_DYN) == BST_CHECKED) ? 1 : 0;
            wchar_t cc[MAX_PATH] = {0};
            GetDlgItemTextW(hwnd, IDC_S_CC, cc, MAX_PATH);
            if (lstrlenW(cc) > 0) g_compiler = cc;
            SaveSettings();
            ApplySettings();
            EndDialog(hwnd, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(hwnd, 0);
            return TRUE;
        case IDC_S_LIGHT:
            g_tmpBg = RGB(252, 252, 252); g_tmpFg = RGB(24, 24, 24);
            g_tmpGbg = RGB(240, 240, 242); g_tmpGfg = RGB(150, 150, 155);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_BG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_FG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_GBG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_GFG), NULL, TRUE);
            return TRUE;
        case IDC_S_DARK:
            g_tmpBg = RGB(30, 32, 36); g_tmpFg = RGB(226, 228, 232);
            g_tmpGbg = RGB(42, 44, 48); g_tmpGfg = RGB(120, 124, 132);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_BG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_FG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_GBG), NULL, TRUE);
            InvalidateRect(GetDlgItem(hwnd, IDC_S_GFG), NULL, TRUE);
            return TRUE;
        case IDC_S_BG:  PickColor(hwnd, &g_tmpBg,  GetDlgItem(hwnd, IDC_S_BG), L""); break;
        case IDC_S_FG:  PickColor(hwnd, &g_tmpFg,  GetDlgItem(hwnd, IDC_S_FG), L""); break;
        case IDC_S_GBG: PickColor(hwnd, &g_tmpGbg, GetDlgItem(hwnd, IDC_S_GBG), L""); break;
        case IDC_S_GFG: PickColor(hwnd, &g_tmpGfg, GetDlgItem(hwnd, IDC_S_GFG), L""); break;
        case IDC_S_BROWSE: {
            wchar_t file[MAX_PATH] = {0};
            OPENFILENAMEW ofn; ZeroMemory(&ofn, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"编译器\0g++.exe;gcc.exe\0可执行文件\0*.exe\0所有文件\0*.*\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrTitle = L"选择 g++.exe";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
            if (GetOpenFileNameW(&ofn)) SetDlgItemTextW(hwnd, IDC_S_CC, file);
            break;
        }
        }
        return TRUE;
    }
    case WM_CLOSE:
        EndDialog(hwnd, 0);
        return TRUE;
    case WM_DESTROY:
        g_hSettings = NULL;
        return TRUE;
    }
    return FALSE;
}

// ---------------- 查找 / 替换 ----------------
static std::wstring g_rFind, g_rRepl;

static int FindInText(const std::wstring& hay, int from, const std::wstring& what, bool cs) {
    if (what.empty() || hay.empty()) return -1;
    if (from < 0) from = 0;
    int n = (int)hay.size(), m = (int)what.size();
    for (int i = from; i + m <= n; ++i) {
        if (cs) { if (hay.compare(i, m, what) == 0) return i; }
        else if (_wcsnicmp(hay.c_str() + i, what.c_str(), m) == 0) return i;
    }
    return -1;
}

static INT_PTR CALLBACK Replace_Proc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemTextW(h, IDC_R_FIND, g_rFind.c_str());
        SetDlgItemTextW(h, IDC_R_REPL, g_rRepl.c_str());
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(h, 0); return TRUE; }
        if (id == IDC_R_FIND || id == IDC_R_REPL || id == IDC_R_CASE) return TRUE;
        if (id == IDC_R_NEXT || id == IDC_R_DO) {
            wchar_t fbuf[512] = {0};
            GetDlgItemTextW(h, IDC_R_FIND, fbuf, 512);
            g_rFind = fbuf;
            bool cs = IsDlgButtonChecked(h, IDC_R_CASE) == BST_CHECKED;
            if (g_rFind.empty()) return TRUE;

            if (id == IDC_R_DO) {
                wchar_t rbuf[512] = {0};
                GetDlgItemTextW(h, IDC_R_REPL, rbuf, 512);
                g_rRepl = rbuf;
                DWORD sel = (DWORD)SendMessageW(g_hEdit, EM_GETSEL, 0, 0);
                int s0 = LOWORD(sel), s1 = HIWORD(sel);
                std::wstring cur = GetEditorTextSub(s0, s1);
                if ((int)cur.size() == (int)g_rFind.size() &&
                    (cs ? cur == g_rFind : _wcsicmp(cur.c_str(), g_rFind.c_str()) == 0)) {
                    SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)g_rRepl.c_str());
                }
            }

            std::wstring all = GetEditorText();
            DWORD sel = (DWORD)SendMessageW(g_hEdit, EM_GETSEL, 0, 0);
            int from = HIWORD(sel);
            if (id == IDC_R_DO) from = HIWORD(sel);
            int pos = FindInText(all, from, g_rFind, cs);
            if (pos < 0 && from > 0) pos = FindInText(all, 0, g_rFind, cs);
            if (pos >= 0) {
                SendMessageW(g_hEdit, EM_SETSEL, pos, pos + (int)g_rFind.size());
                SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
            } else {
                MessageBoxW(h, L"没有找到。", APP_NAME, MB_ICONINFORMATION);
            }
            return TRUE;
        }
        if (id == IDC_R_ALL) {
            wchar_t fbuf[512] = {0}, rbuf[512] = {0};
            GetDlgItemTextW(h, IDC_R_FIND, fbuf, 512);
            GetDlgItemTextW(h, IDC_R_REPL, rbuf, 512);
            g_rFind = fbuf; g_rRepl = rbuf;
            bool cs = IsDlgButtonChecked(h, IDC_R_CASE) == BST_CHECKED;
            if (g_rFind.empty()) return TRUE;

            std::wstring all = GetEditorText();
            std::wstring out;
            int cnt = 0, pos = 0;
            while (pos < (int)all.size()) {
                int p = FindInText(all, pos, g_rFind, cs);
                if (p < 0) { out += all.substr(pos); break; }
                out += all.substr(pos, p - pos);
                out += g_rRepl;
                pos = p + (int)g_rFind.size();
                ++cnt;
            }
            if (cnt > 0) {
                SendMessageW(g_hEdit, EM_SETSEL, 0, -1);
                SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)out.c_str());
            }
            wchar_t msg2[128];
            swprintf(msg2, 128, L"共替换 %d 处。", cnt);
            MessageBoxW(h, msg2, APP_NAME, MB_ICONINFORMATION);
            return TRUE;
        }
        break;
    }
    case WM_CLOSE:
        EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

static void ShowReplace() {
    DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_REPLACE), g_hMain, Replace_Proc, 0);
    SetForegroundWindow(g_hMain);
}

static void ShowSettings() {
    if (g_hSettings && IsWindow(g_hSettings)) { SetForegroundWindow(g_hSettings); return; }
    DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_SETTINGS), g_hMain, Settings_Proc, 0);
    if (g_hMain) SetForegroundWindow(g_hMain);
}

// ---------------- 打包（独立进程 CppPack.exe） ----------------
static std::wstring ExeDir() {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    return GetDirPart(self);
}

static void DoPack(int type) {
    if (!EnsureSource()) return;

    if (g_compiler.empty()) {
        g_compiler = DetectCompiler();
        if (g_compiler.empty()) {
            if (MessageBoxW(g_hMain,
                    L"还没配置编译器。\n请到「设置」里选一下 g++.exe 的路径，再来打包。",
                    APP_NAME, MB_OKCANCEL | MB_ICONWARNING) == IDOK)
                ShowSettings();
            return;
        }
    }

    std::wstring pack = ExeDir() + L"\\CppPack.exe";
    if (!FileExists(pack)) {
        MessageBoxW(g_hMain, L"没找到 CppPack.exe（打包器）。\n它应该和编辑器放在同一个目录里。",
                    APP_NAME, MB_ICONERROR);
        return;
    }

    std::wstring name = StripExt(GetFileNamePart(g_path));
    std::wstring cmd = Quote(pack) + L" --src " + Quote(g_path) +
                       L" --type " + (type == 1 ? L"dll" : L"exe") +
                       L" --mode " + (g_packMode == 1 ? L"dynamic" : L"static") +
                       L" --compiler " + Quote(g_compiler) +
                       L" --name " + Quote(name);

    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(NULL, buf.data(), NULL, NULL, FALSE, 0, NULL,
                       GetDirPart(g_path).c_str(), &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        AppendOutput(L"已打开打包器（独立窗口），主窗口可以继续写代码。\r\n");
    } else {
        MessageBoxW(g_hMain, L"启动打包器失败，检查 CppPack.exe 是否被杀毒软件拦了。",
                    APP_NAME, MB_ICONERROR);
    }
}


static LRESULT CALLBACK Split_Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SETCURSOR:
        SetCursor(LoadCursor(NULL, IDC_SIZENS));
        return TRUE;
    case WM_LBUTTONDOWN:
        g_dragSplit = true;
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g_dragSplit) {
            POINT pt; GetCursorPos(&pt);
            ScreenToClient(g_hMain, &pt);
            RECT rc; GetClientRect(g_hMain, &rc);
            RECT sr; GetWindowRect(g_hStatus, &sr);
            int statusH = sr.bottom - sr.top;
            int newOut = rc.bottom - statusH - pt.y - 3;
            if (newOut < 70) newOut = 70;
            if (newOut > rc.bottom - statusH - 56 - 120) newOut = rc.bottom - statusH - 56 - 120;
            g_outHeight = newOut;
            Layout(g_hMain);
        }
        return 0;
    case WM_LBUTTONUP:
        g_dragSplit = false;
        ReleaseCapture();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static LRESULT CALLBACK Main_Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hMain = hwnd;
        g_hUIFont = CreateFontW(-19, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        if (!g_hUIFont) g_hUIFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        AddButton(hwnd, L"新建", IDM_NEW, 104, IC_NEW);
        AddButton(hwnd, L"打开", IDM_OPEN, 104, IC_OPEN);
        AddButton(hwnd, L"保存", IDM_SAVE, 104, IC_SAVE);
        AddSeparator(hwnd);
        AddButton(hwnd, L"编译", IDM_COMPILE, 100, IC_BUILD);
        AddButton(hwnd, L"运行", IDM_RUN, 100, IC_RUN);
        AddButton(hwnd, L"打包 EXE", IDM_MKEXE, 132, IC_EXE);
        AddButton(hwnd, L"打包 DLL", IDM_MKDLL, 132, IC_DLL);
        AddSeparator(hwnd);
        AddButton(hwnd, L"查找", IDM_FIND, 96, IC_FIND);
        AddButton(hwnd, L"替换", IDM_REPLACE, 96, IC_REPLACE);
        AddSeparator(hwnd);
        AddButton(hwnd, L"", IDM_SETTINGS, 52, IC_GEAR);

        g_hGutter = CreateWindowExW(0, L"CppGutter", L"", WS_CHILD | WS_VISIBLE,
                                    0, 0, 56, 100, hwnd, NULL, NULL, NULL);

        g_hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_AUTOHSCROLL | ES_NOHIDESEL | ES_WANTRETURN,
            0, 0, 100, 100, hwnd, (HMENU)IDC_EDIT, NULL, NULL);
        SendMessageW(g_hEdit, EM_SETLIMITTEXT, 0, 0);
        g_oldEditProc = (WNDPROC)SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC, (LONG_PTR)Edit_Sub);
        DragAcceptFiles(hwnd, TRUE);

        g_hOut = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_READONLY | ES_NOHIDESEL,
            0, 0, 100, 100, hwnd, (HMENU)IDC_OUT, NULL, NULL);

        CreateWindowExW(0, L"CppEditorSplit", L"", WS_CHILD | WS_VISIBLE,
                        0, 0, 10, 8, hwnd, (HMENU)IDC_SPLIT, NULL, NULL);

        g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
            WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
            hwnd, (HMENU)IDC_STATUS, NULL, NULL);
        SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hUIFont, TRUE);

        RebuildFonts();
        RebuildBrushes();

        if (g_compiler.empty()) g_compiler = DetectCompiler();
        Layout(hwnd);
        UpdateTitle();
        UpdateStatusBar();
        SetEditorText(L"");
        return 0;
    }
    case WM_SIZE:
        Layout(hwnd);
        return 0;
    case WM_SETFOCUS:
        SetFocus(g_hEdit);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_UPDATE) {
            KillTimer(hwnd, TIMER_UPDATE);
            LaunchUpdater(0);
            return 0;
        }
        if (wp == TIMER_PUMP) PumpBuild();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (HIWORD(wp) == EN_CHANGE && id == IDC_EDIT) {
            if (!g_loading) {
                if (!g_dirty) { g_dirty = true; UpdateTitle(); }
            }
            UpdateStatusBar();
            InvalidateGutter();
            return 0;
        }
        if (HIWORD(wp) == EN_VSCROLL) { InvalidateGutter(); return 0; }
        if (HIWORD(wp) == EN_HSCROLL) { return 0; }
        if (HIWORD(wp) == EN_DBLCLK && id == IDC_OUT) { JumpFromOutput(); break; }
        if (HIWORD(wp) == EN_SETFOCUS && id == IDC_EDIT) { UpdateStatusBar(); }
        switch (id) {
        case IDM_NEW:   DoNew(); break;
        case IDM_OPEN:  DoOpen(); break;
        case IDM_SAVE:  DoSave(false); break;
        case IDM_SAVEAS: if (DoSave(true)) UpdateStatusBar(); break;
        case IDM_EXIT:  SendMessageW(hwnd, WM_CLOSE, 0, 0); break;

        case IDM_UNDO:  SendMessageW(g_hEdit, EM_UNDO, 0, 0); break;
        case IDM_CUT:   SendMessageW(g_hEdit, WM_CUT, 0, 0); break;
        case IDM_COPY:  SendMessageW(g_hEdit, WM_COPY, 0, 0); break;
        case IDM_PASTE: SendMessageW(g_hEdit, WM_PASTE, 0, 0); break;
        case IDM_SELALL: SendMessageW(g_hEdit, EM_SETSEL, 0, -1); break;
        case IDM_FIND:  DoFind(); break;
        case IDM_REPLACE: ShowReplace(); break;
        case IDM_FINDNEXT: DoFindNext(); break;

        case IDM_COMPILE: DoBuild(0); break;
        case IDM_RUN:     DoBuild(1); break;
        case IDM_MKEXE:   DoPack(0); break;
        case IDM_MKDLL:   DoPack(1); break;
        case IDM_SETTINGS: ShowSettings(); break;
        case IDM_RUNUI: {
            if (g_lastExe.empty() || !FileExists(g_lastExe)) {
                MessageBoxW(hwnd, L"还没有可执行文件，先按 F7 编译一下。", APP_NAME, MB_ICONINFORMATION);
                break;
            }
            std::wstring cmd = L"cmd.exe /c start \"\" \"" + g_lastExe + L"\" & pause";
            std::wstring dir = GetDirPart(g_lastExe);
            ShellExecuteW(hwnd, L"open", L"cmd.exe", (L"/c start \"\" \"" + g_lastExe + L"\"").c_str(),
                          dir.c_str(), SW_SHOWNORMAL);
            break;
        }
        case IDM_OPENBUILD: {
            if (g_path.empty()) { MessageBoxW(hwnd, L"先保存文件。", APP_NAME, MB_ICONINFORMATION); break; }
            std::wstring d = GetDirPart(g_path) + L"\\build";
            DWORD attr = GetFileAttributesW(d.c_str());
            if (attr == INVALID_FILE_ATTRIBUTES) SHCreateDirectoryExW(NULL, d.c_str(), NULL);
            ShellExecuteW(hwnd, L"open", d.c_str(), NULL, NULL, SW_SHOWNORMAL);
            break;
        }
        case IDM_CLEAN: {
            if (g_path.empty()) break;
            std::wstring base = GetDirPart(g_path);
            std::wstring cmd = L"cmd.exe /c rmdir /s /q \"" + base + L"\\build\" & rmdir /s /q \"" + base + L"\\dist\"";
            std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
            STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
            CreateProcessW(NULL, buf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
            if (pi.hProcess) CloseHandle(pi.hProcess);
            if (pi.hThread) CloseHandle(pi.hThread);
            AppendOutput(L"已清理 build / dist。\r\n");
            break;
        }
        case IDM_SETCC: {
            wchar_t file[MAX_PATH] = {0};
            OPENFILENAMEW ofn; ZeroMemory(&ofn, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"编译器\0g++.exe;gcc.exe\0可执行文件\0*.exe\0所有文件\0*.*\0";
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrTitle = L"选择 g++.exe";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
            if (GetOpenFileNameW(&ofn)) {
                g_compiler = file;
                UpdateStatusBar();
                AppendOutput(L"编译器已设置为：" + g_compiler + L"\r\n");
            }
            break;
        }
        case IDM_RECENTCLR: {
            for (int i = 0; i < 5; ++i) g_recent[i].clear();
            SaveRecent();
            HMENU m = GetMenu(hwnd);
            if (m) { HMENU nm = BuildMenu(); SetMenu(hwnd, nm); DrawMenuBar(hwnd); DestroyMenu(m); }
            break;
        }
        case IDM_INSTALL: DoInstallSelf(); break;
        case IDM_HELP: ShowHelp(); break;
        case IDM_ABOUT: ShowAbout(); break;
        case IDM_CHECKUPDATE: LaunchUpdater(1); break;
        case IDM_NETACCEL: LaunchUpdater(2); break;
        case IDM_UNINSTALL: DoUninstallSelf(); return 0;
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, g_set.fg);
        SetBkColor(dc, g_set.bg);
        if (!g_brEdit) g_brEdit = CreateSolidBrush(g_set.bg);
        return (LRESULT)g_brEdit;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        if (g_hOut && (HWND)lp == g_hOut) {
            SetTextColor(dc, g_set.fg);
            SetBkColor(dc, g_set.bg);
            if (!g_brEdit) g_brEdit = CreateSolidBrush(g_set.bg);
            return (LRESULT)g_brEdit;
        }
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT d = (LPDRAWITEMSTRUCT)lp;
        if (g_hStatus && d->hwndItem == g_hStatus) { DrawStatusPart(d); return TRUE; }
        for (int i = 0; i < g_nButtons; ++i) {
            if (g_hButtons[i] && (HWND)d->hwndItem == g_hButtons[i]) { DrawToolBtn(d); return TRUE; }
        }
        return FALSE;
    }
    case WM_DROPFILES: {
        HDROP hd = (HDROP)wp;
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < n; ++i) {
            wchar_t f[MAX_PATH] = {0};
            DragQueryFileW(hd, i, f, MAX_PATH);
            if (i == 0) OpenPath(f);
        }
        DragFinish(hd);
        SetForegroundWindow(hwnd);
        return 0;
    }
    case WM_ERASEBKGND: {
        HDC dc = (HDC)wp;
        RECT rc; GetClientRect(hwnd, &rc);
        RECT tb = rc; tb.bottom = 60;
        HBRUSH b1 = CreateSolidBrush(UiToolBg());
        FillRect(dc, &tb, b1);
        DeleteObject(b1);
        HPEN pn = CreatePen(PS_SOLID, 1, UiLine());
        HPEN opn = (HPEN)SelectObject(dc, pn);
        MoveToEx(dc, 0, 59, NULL); LineTo(dc, rc.right, 59);
        SelectObject(dc, opn); DeleteObject(pn);
        RECT rest = rc; rest.top = 60;
        HBRUSH b2 = CreateSolidBrush(IsDarkUi() ? RGB(28, 31, 37) : GetSysColor(COLOR_WINDOW));
        FillRect(dc, &rest, b2);
        DeleteObject(b2);
        return 1;
    }
    case WM_MOUSEMOVE: {
        if (!g_trackMouse) {
            TRACKMOUSEEVENT t; ZeroMemory(&t, sizeof(t));
            t.cbSize = sizeof(t); t.dwFlags = TME_LEAVE; t.hwndTrack = hwnd;
            TrackMouseEvent(&t);
            g_trackMouse = true;
        }
        POINT pt; pt.x = (short)LOWORD(lp); pt.y = (short)HIWORD(lp);
        HWND h = ChildWindowFromPoint(hwnd, pt);
        int id = 0;
        for (int i = 0; i < g_nButtons; ++i) if (g_hButtons[i] && g_hButtons[i] == h) id = g_btnId[i];
        if (id != g_hotId) {
            g_hotId = id;
            for (int i = 0; i < g_nButtons; ++i) if (g_hButtons[i]) InvalidateRect(g_hButtons[i], NULL, TRUE);
        }
        break;
    }
    case WM_MOUSELEAVE: {
        g_trackMouse = false;
        if (g_hotId) {
            g_hotId = 0;
            for (int i = 0; i < g_nButtons; ++i) if (g_hButtons[i]) InvalidateRect(g_hButtons[i], NULL, TRUE);
        }
        break;
    }
    case WM_CLOSE: {
        if (g_building) {
            if (MessageBoxW(hwnd, L"正在编译/运行，确定要关闭吗？", APP_NAME,
                            MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
        }
        if (!AskSave()) return 0;
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        if (g_hFont) DeleteObject(g_hFont);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- 入口 ----------------
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    // 命令行：--uninstall 走卸载流程（注册表里登记的就是这个）
    bool bUninstall = (wcsstr(lpCmdLine, L"--uninstall") != NULL);

    INITCOMMONCONTROLSEX icc; icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    LoadSettings();

    WNDCLASSEXW wc; ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Main_Proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, L"MAINICON");
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"CppEditorMain";
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    WNDCLASSEXW wc2; ZeroMemory(&wc2, sizeof(wc2));
    wc2.cbSize = sizeof(wc2);
    wc2.lpfnWndProc = Split_Proc;
    wc2.hInstance = hInst;
    wc2.hCursor = LoadCursor(NULL, IDC_SIZENS);
    wc2.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc2.lpszClassName = L"CppEditorSplit";
    RegisterClassExW(&wc2);

    WNDCLASSEXW wc3; ZeroMemory(&wc3, sizeof(wc3));
    wc3.cbSize = sizeof(wc3);
    wc3.lpfnWndProc = Gutter_Proc;
    wc3.hInstance = hInst;
    wc3.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc3.hbrBackground = NULL;
    wc3.lpszClassName = L"CppGutter";
    RegisterClassExW(&wc3);

    if (bUninstall) {
        // 无人值守也弹确认框
    }

    HWND hwnd = CreateWindowExW(0, L"CppEditorMain", APP_NAME,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820, NULL, BuildMenu(), hInst, NULL);
    if (!hwnd) return 0;

    if (lpCmdLine && lpCmdLine[0]) {
        std::wstring arg = lpCmdLine;
        if (arg.size() >= 2 && arg[0] == L'"') {
            size_t q = arg.find(L'"', 1);
            if (q != std::wstring::npos) arg = arg.substr(1, q - 1);
        } else {
            size_t sp = arg.find(L' ');
            if (sp != std::wstring::npos) arg = arg.substr(0, sp);
        }
        if (FileExists(arg)) OpenPath(arg);
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    // 界面出来以后再后台检查更新，不耽误打开速度
    SetTimer(hwnd, TIMER_UPDATE, 1500, NULL);

    if (bUninstall) PostMessageW(hwnd, WM_COMMAND, IDM_UNINSTALL, 0);

    ACCEL acc[] = {
        { FVIRTKEY | FCONTROL, 'N', IDM_NEW },
        { FVIRTKEY | FCONTROL, 'O', IDM_OPEN },
        { FVIRTKEY | FCONTROL, 'S', IDM_SAVE },
        { FVIRTKEY | FCONTROL | FSHIFT, 'S', IDM_SAVEAS },
        { FVIRTKEY | FCONTROL, 'F', IDM_FIND },
        { FVIRTKEY | FCONTROL, 'H', IDM_REPLACE },
        { FVIRTKEY, VK_F3,  IDM_FINDNEXT },
        { FVIRTKEY, VK_F5,  IDM_RUN },
        { FVIRTKEY, VK_F7,  IDM_COMPILE },
        { FVIRTKEY, VK_F8,  IDM_MKEXE },
        { FVIRTKEY | FCONTROL, VK_OEM_COMMA, IDM_SETTINGS },
    };
    HACCEL hAcc = CreateAcceleratorTableW(acc, (int)(sizeof(acc) / sizeof(acc[0])));

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (hAcc && TranslateAcceleratorW(hwnd, hAcc, &msg)) continue;
        if (g_hFindDlg && IsDialogMessageW(g_hFindDlg, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}