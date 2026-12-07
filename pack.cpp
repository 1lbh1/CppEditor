// CppPack - C/C++ 打包器（原生 Win32，静态链接）
// 由编辑器通过命令行唤起，独立进程，自己带进度条和日志，日志单独写文件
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
#include <cwchar>

#define APP_NAME L"C++ 打包器"

#define IDC_SRC        5001
#define IDC_NAME       5002
#define IDC_DIR        5003
#define IDC_BROWSE     5004
#define IDC_RB_EXE     5005
#define IDC_RB_DLL     5006
#define IDC_RB_STATIC  5007
#define IDC_RB_DYN     5008
#define IDC_START      5009
#define IDC_OPENDIR    5010
#define IDC_CLOSE      5011
#define IDC_PROGRESS   5012
#define IDC_LOG        5013
#define IDC_LOGPATH    5014

#define TIMER_PUMP     1

static HWND g_hMain, g_hSrc, g_hName, g_hDir, g_hLog, g_hProg, g_hLogPath, g_hStart;
static HFONT g_hUI, g_hMono;
static std::wstring g_compiler, g_logFile;
static bool g_building = false;
static bool g_useGbk = true;
static HANDLE g_hPipe = NULL;
static PROCESS_INFORMATION g_pi;
static FILE* g_logFp = NULL;

// ---------------- 工具 ----------------
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::string WideToAnsi(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::wstring GetDirPart(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? L"" : p.substr(0, i);
}

static std::wstring GetNamePart(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? p : p.substr(i + 1);
}

static std::wstring StripExt(const std::wstring& p) {
    size_t i = p.find_last_of(L'.');
    size_t s = p.find_last_of(L"\\/");
    if (i == std::wstring::npos || (s != std::wstring::npos && i < s)) return p;
    return p.substr(0, i);
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring Quote(const std::wstring& s) {
    std::wstring out = L"\"";
    for (wchar_t c : s) { out += c; }
    out += L"\"";
    return out;
}

static void AppendLog(const std::wstring& s) {
    int len = GetWindowTextLengthW(g_hLog);
    SendMessageW(g_hLog, EM_SETSEL, len, len);
    SendMessageW(g_hLog, EM_REPLACESEL, FALSE, (LPARAM)s.c_str());
    SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
    if (g_logFp) {
        std::string u8 = WideToUtf8(s);
        fwrite(u8.data(), 1, u8.size(), g_logFp);
        fflush(g_logFp);
    }
}

static void SetStartEnabled(bool on) {
    EnableWindow(g_hStart, on);
    EnableWindow(GetDlgItem(g_hMain, IDC_RB_EXE), on);
    EnableWindow(GetDlgItem(g_hMain, IDC_RB_DLL), on);
    EnableWindow(GetDlgItem(g_hMain, IDC_RB_STATIC), on);
    EnableWindow(GetDlgItem(g_hMain, IDC_RB_DYN), on);
}

// ---------------- 编译器探测 ----------------
static std::wstring DetectCompiler() {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self, MAX_PATH);
    std::wstring dir = GetDirPart(self);
    std::wstring cand[] = { dir + L"\\mingw64\\bin\\g++.exe", dir + L"\\toolchain\\bin\\g++.exe" };
    for (auto& c : cand) if (FileExists(c)) return c;

    wchar_t buf[MAX_PATH * 2] = {0};
    if (SearchPathW(NULL, L"g++.exe", NULL, MAX_PATH * 2, buf, NULL) && FileExists(buf)) return buf;
    return L"";
}

// ---------------- 日志文件 ----------------
static std::wstring Timestamp() {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t b[64];
    swprintf(b, 64, L"%04d%02d%02d_%02d%02d%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return b;
}

// ---------------- 打包 ----------------
static void FinishBuild(DWORD rc);

static void StartPack() {
    if (g_building) return;

    wchar_t src[MAX_PATH] = {0}, name[256] = {0}, dir[MAX_PATH] = {0};
    GetWindowTextW(g_hSrc, src, MAX_PATH);
    GetWindowTextW(g_hName, name, 256);
    GetWindowTextW(g_hDir, dir, MAX_PATH);

    std::wstring s = src, n = name, d = dir;
    if (s.empty() || !FileExists(s)) {
        MessageBoxW(g_hMain, L"源文件不存在，请回到编辑器里重新点打包。", APP_NAME, MB_ICONWARNING);
        return;
    }
    if (n.empty()) n = StripExt(GetNamePart(s));
    if (d.empty()) d = GetDirPart(s) + L"\\dist";

    bool isDll = (SendDlgItemMessageW(g_hMain, IDC_RB_DLL, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool isStatic = (SendDlgItemMessageW(g_hMain, IDC_RB_STATIC, BM_GETCHECK, 0, 0) == BST_CHECKED);

    SHCreateDirectoryExW(NULL, d.c_str(), NULL);
    std::wstring out = d + L"\\" + n + (isDll ? L".dll" : L".exe");

    if (g_compiler.empty()) {
        g_compiler = DetectCompiler();
        if (g_compiler.empty()) {
            MessageBoxW(g_hMain,
                L"还没找到编译器。\n请回到编辑器的「设置」里选择 g++.exe 的路径。",
                APP_NAME, MB_ICONWARNING);
            return;
        }
    }

    std::wstring cmd = Quote(g_compiler) + L" " + Quote(s) + L" -o " + Quote(out);
    cmd += L" -O2 -Wall -finput-charset=UTF-8";
    if (g_useGbk) cmd += L" -fexec-charset=GBK";
    if (isDll) {
        cmd += L" -std=c++17 -shared";
        if (isStatic) cmd += L" -static -static-libgcc -static-libstdc++";
    } else {
        cmd += L" -std=c++17";
        if (isStatic) cmd += L" -static -static-libgcc -static-libstdc++";
        cmd += L" -s";
    }

    // 日志文件：输出目录下 名字_时间戳.log
    if (g_logFp) { fclose(g_logFp); g_logFp = NULL; }
    g_logFile = d + L"\\" + n + L"_" + Timestamp() + L".log";
    g_logFp = _wfopen(g_logFile.c_str(), L"wb");
    if (g_logFp) {
        std::string head = "\xEF\xBB\xBF";
        fwrite(head.data(), 1, head.size(), g_logFp);
    }
    SetWindowTextW(g_hLogPath, (L"日志文件：" + g_logFile).c_str());
    SetWindowTextW(g_hLog, L"");
    AppendLog(L"$ " + cmd + L"\r\n\r\n");

    SECURITY_ATTRIBUTES sa; ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa); sa.bInheritHandle = TRUE;
    HANDLE hWrite = NULL;
    if (!CreatePipe(&g_hPipe, &hWrite, &sa, 0)) return;
    SetHandleInformation(g_hPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    ZeroMemory(&g_pi, sizeof(g_pi));
    BOOL ok = CreateProcessW(NULL, buf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW,
                             NULL, GetDirPart(s).c_str(), &si, &g_pi);
    CloseHandle(hWrite);
    if (!ok) {
        AppendLog(L"启动编译器失败，检查设置里的 g++ 路径。\r\n");
        CloseHandle(g_hPipe); g_hPipe = NULL;
        return;
    }

    g_building = true;
    SetStartEnabled(false);
    SetWindowTextW(g_hStart, L"正在打包…");
    SendMessageW(g_hProg, PBM_SETMARQUEE, TRUE, 30);
    SetTimer(g_hMain, TIMER_PUMP, 60, NULL);
}

static void Pump() {
    if (!g_building) return;
    for (;;) {
        DWORD avail = 0;
        if (!g_hPipe || !PeekNamedPipe(g_hPipe, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
        char tmp[4096];
        DWORD n = 0;
        if (!ReadFile(g_hPipe, tmp, (avail > sizeof(tmp) - 1) ? sizeof(tmp) - 1 : avail, &n, NULL) || n == 0) break;
        tmp[n] = 0;
        AppendLog(Utf8ToWide(tmp));
    }
    DWORD wait = WaitForSingleObject(g_pi.hProcess, 0);
    if (wait == WAIT_OBJECT_0) {
        // 把管道里剩余的输出读干净
        for (;;) {
            DWORD avail = 0;
            if (!g_hPipe || !PeekNamedPipe(g_hPipe, NULL, 0, NULL, &avail, NULL) || avail == 0) break;
            char tmp[4096];
            DWORD n = 0;
            if (!ReadFile(g_hPipe, tmp, (avail > sizeof(tmp) - 1) ? sizeof(tmp) - 1 : avail, &n, NULL) || n == 0) break;
            tmp[n] = 0;
            AppendLog(Utf8ToWide(tmp));
        }
        DWORD code = 0;
        GetExitCodeProcess(g_pi.hProcess, &code);
        FinishBuild(code);
    }
}

static std::wstring LogText() {
    int n = GetWindowTextLengthW(g_hLog);
    if (n <= 0) return std::wstring();
    std::wstring b((size_t)n + 1, L'\0');
    GetWindowTextW(g_hLog, &b[0], n + 1);
    b.resize((size_t)n);
    return b;
}

static void FinishBuild(DWORD rc) {
    KillTimer(g_hMain, TIMER_PUMP);
    g_building = false;
    SetStartEnabled(true);
    SetWindowTextW(g_hStart, L"开始打包");
    SendMessageW(g_hProg, PBM_SETMARQUEE, FALSE, 0);
    SendMessageW(g_hProg, PBM_SETPOS, rc == 0 ? 100 : 0, 0);
    if (g_pi.hProcess) { CloseHandle(g_pi.hProcess); g_pi.hProcess = NULL; }
    if (g_pi.hThread) { CloseHandle(g_pi.hThread); g_pi.hThread = NULL; }
    if (g_hPipe) { CloseHandle(g_hPipe); g_hPipe = NULL; }

    if (rc != 0 && g_useGbk && LogText().find(L"iconv") != std::wstring::npos) {
        g_useGbk = false;
        AppendLog(L"\r\n[自动调整] 编译器不含 iconv，无法输出 GBK，改用 UTF-8 重试……\r\n\r\n");
        if (g_logFp) { fclose(g_logFp); g_logFp = NULL; }
        StartPack();
        return;
    }

    if (rc == 0) {
        AppendLog(L"\r\n[打包成功]\r\n");
        AppendLog(L"日志已保存：" + g_logFile + L"\r\n");
    } else {
        wchar_t b[64]; swprintf(b, 64, L"[打包失败] 返回码 %u\r\n", rc);
        AppendLog(b);
        AppendLog(L"日志已保存：" + g_logFile + L"\r\n");
    }
    if (g_logFp) { fclose(g_logFp); g_logFp = NULL; }
}

// ---------------- 界面 ----------------
static HWND Mk(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                           g_hMain, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_hUI, TRUE);
    return c;
}

static void BrowseDir() {
    BROWSEINFOW bi; ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = g_hMain;
    bi.lpszTitle = L"选择输出目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t p[MAX_PATH] = {0};
        if (SHGetPathFromIDListW(pidl, p)) SetWindowTextW(g_hDir, p);
        CoTaskMemFree(pidl);
    }
}

static LRESULT CALLBACK Pack_Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hMain = hwnd;
        Mk(L"STATIC", L"源文件", 0, 16, 18, 74, 22, 0);
        g_hSrc = Mk(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL, 92, 16, 640, 26, IDC_SRC);

        Mk(L"STATIC", L"输出名称", 0, 16, 54, 74, 22, 0);
        g_hName = Mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 92, 52, 280, 26, IDC_NAME);
        Mk(L"STATIC", L"（不含扩展名）", 0, 380, 54, 160, 22, 0);

        Mk(L"STATIC", L"输出目录", 0, 16, 90, 74, 22, 0);
        g_hDir = Mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 92, 88, 540, 26, IDC_DIR);
        Mk(L"BUTTON", L"浏览…", BS_PUSHBUTTON, 640, 87, 92, 28, IDC_BROWSE);

        Mk(L"BUTTON", L"生成 EXE", BS_AUTORADIOBUTTON | WS_GROUP, 92, 128, 120, 24, IDC_RB_EXE);
        Mk(L"BUTTON", L"生成 DLL", BS_AUTORADIOBUTTON, 220, 128, 120, 24, IDC_RB_DLL);

        Mk(L"BUTTON", L"静态链接（不依赖 DLL）", BS_AUTORADIOBUTTON | WS_GROUP, 92, 158, 230, 24, IDC_RB_STATIC);
        Mk(L"BUTTON", L"动态链接（需要运行库 DLL）", BS_AUTORADIOBUTTON, 330, 158, 250, 24, IDC_RB_DYN);

        g_hStart = Mk(L"BUTTON", L"开始打包", BS_DEFPUSHBUTTON, 16, 192, 150, 40, IDC_START);
        Mk(L"BUTTON", L"打开输出目录", BS_PUSHBUTTON, 178, 192, 150, 40, IDC_OPENDIR);
        Mk(L"BUTTON", L"关闭", BS_PUSHBUTTON, 340, 192, 100, 40, IDC_CLOSE);

        g_hProg = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE,
                                  16, 246, 716, 20, hwnd, (HMENU)IDC_PROGRESS, NULL, NULL);
        SendMessageW(g_hProg, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        g_hLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            16, 278, 716, 300, hwnd, (HMENU)IDC_LOG, NULL, NULL);
        SendMessageW(g_hLog, WM_SETFONT, (WPARAM)g_hMono, TRUE);

        g_hLogPath = Mk(L"STATIC", L"日志文件：打包后自动生成", 0, 16, 588, 716, 22, IDC_LOGPATH);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_PUMP) Pump();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        switch (id) {
        case IDC_BROWSE: BrowseDir(); break;
        case IDC_START: StartPack(); break;
        case IDC_OPENDIR: {
            wchar_t d[MAX_PATH] = {0};
            GetWindowTextW(g_hDir, d, MAX_PATH);
            if (d[0]) ShellExecuteW(hwnd, L"open", d, NULL, NULL, SW_SHOWNORMAL);
            break;
        }
        case IDC_CLOSE: DestroyWindow(hwnd); break;
        }
        return 0;
    }
    case WM_SIZE: {
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right - 32;
        if (w < 200) w = 200;
        MoveWindow(g_hProg, 16, 246, w, 20, TRUE);
        MoveWindow(g_hLog, 16, 278, w, rc.bottom - 278 - 40, TRUE);
        MoveWindow(g_hLogPath, 16, rc.bottom - 32, w, 22, TRUE);
        return 0;
    }
    case WM_CLOSE:
        if (g_building) {
            if (MessageBoxW(hwnd, L"正在打包，确定要中断吗？", APP_NAME, MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
            if (g_pi.hProcess) TerminateProcess(g_pi.hProcess, 1);
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_logFp) fclose(g_logFp);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// 命令行：--src "a.cpp" --type dll --mode dynamic --compiler "g++.exe" --name out
static std::wstring ArgValue(const std::wstring& cmd, const wchar_t* key) {
    std::wstring k = std::wstring(L"--") + key;
    size_t p = cmd.find(k);
    if (p == std::wstring::npos) return L"";
    p += k.size();
    while (p < cmd.size() && cmd[p] == L' ') ++p;
    if (p >= cmd.size()) return L"";
    if (cmd[p] == L'"') {
        size_t q = cmd.find(L'"', p + 1);
        if (q == std::wstring::npos) return L"";
        return cmd.substr(p + 1, q - p - 1);
    }
    size_t sp = cmd.find(L' ', p);
    return cmd.substr(p, sp == std::wstring::npos ? std::wstring::npos : sp - p);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    INITCOMMONCONTROLSEX icc; icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    g_hUI = CreateFontW(-19, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    if (!g_hUI) g_hUI = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    g_hMono = CreateFontW(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FIXED_PITCH | FF_MODERN, L"Consolas");

    WNDCLASSEXW wc; ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Pack_Proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, L"MAINICON");
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"CppPackWnd";
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    std::wstring cmd = lpCmdLine ? lpCmdLine : L"";
    std::wstring src  = ArgValue(cmd, L"src");
    std::wstring type = ArgValue(cmd, L"type");
    std::wstring mode = ArgValue(cmd, L"mode");
    std::wstring cc   = ArgValue(cmd, L"compiler");
    std::wstring name = ArgValue(cmd, L"name");
    g_compiler = cc;
    if (g_compiler.empty()) g_compiler = DetectCompiler();

    HWND hwnd = CreateWindowExW(0, L"CppPackWnd", L"C++ 打包器  —  生成 EXE / DLL",
        WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 780, 660, NULL, NULL, hInst, NULL);
    if (!hwnd) return 0;

    if (!src.empty()) SetWindowTextW(g_hSrc, src.c_str());
    if (!name.empty()) SetWindowTextW(g_hName, name.c_str());
    else if (!src.empty()) SetWindowTextW(g_hName, StripExt(GetNamePart(src)).c_str());
    std::wstring outdir = src.empty() ? L"" : GetDirPart(src) + L"\\dist";
    SetWindowTextW(g_hDir, outdir.c_str());

    bool dll = (type == L"dll");
    SendDlgItemMessageW(hwnd, dll ? IDC_RB_DLL : IDC_RB_EXE, BM_SETCHECK, BST_CHECKED, 0);
    bool dyn = (mode == L"dynamic");
    SendDlgItemMessageW(hwnd, dyn ? IDC_RB_DYN : IDC_RB_STATIC, BM_SETCHECK, BST_CHECKED, 0);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    // --autostart：命令行直接开打（也给自动化测试/批处理用）
    if (cmd.find(L"autostart") != std::wstring::npos)
        PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_START, BN_CLICKED), (LPARAM)g_hStart);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}