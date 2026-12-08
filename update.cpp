// CppUpdate - C++ 编辑器的后台更新检查 / GitHub 加速（写 hosts）小工具
// 用法：
//   CppUpdate.exe --check --app "C:\path\CppEditor.exe"      检查新版本（默认行为）
//   CppUpdate.exe --hosts                                    只做 GitHub 测速 + 写 hosts（需要管理员）
//   CppUpdate.exe --force                                    忽略冷却时间，强制检查
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wininet.h>
#include <ctime>
#include <cstring>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>



static const wchar_t* APP_NAME = L"C++ 编辑器更新程序";
static const wchar_t* REPO_API = L"https://api.github.com/repos/1lbh1/CppEditor/releases/latest";
static const wchar_t* SET_KEY  = L"Software\\CppEditor\\Settings";
static const wchar_t* HOSTS_TAG = L"# === CppEditor GitHub 加速（自动生成）===";

// ---------------- 小工具 ----------------
static std::wstring GetDir(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return (i == std::wstring::npos) ? std::wstring() : p.substr(0, i);
}
static std::wstring GetName(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return (i == std::wstring::npos) ? p : p.substr(i + 1);
}
static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static std::wstring ExeDir() {
    wchar_t b[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, b, MAX_PATH);
    return GetDir(b);
}
static DWORD RegDword(const wchar_t* name, DWORD def) {
    HKEY k; DWORD v = def, sz = sizeof(v), t = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SET_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, name, NULL, &t, (BYTE*)&v, &sz) != ERROR_SUCCESS || t != REG_DWORD) v = def;
        RegCloseKey(k);
    }
    return v;
}
static void RegSetDword(const wchar_t* name, DWORD val) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, SET_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (BYTE*)&val, sizeof(val));
        RegCloseKey(k);
    }
}

// exe 的版本号（取 VS_VERSIONINFO）
static std::wstring FileVersion(const std::wstring& exe) {
    DWORD dummy = 0, size = GetFileVersionInfoSizeW(exe.c_str(), &dummy);
    if (!size) return L"";
    std::vector<BYTE> buf(size);
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, buf.data())) return L"";
    VS_FIXEDFILEINFO* fi = NULL; UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (void**)&fi, &len) || !fi) return L"";
    wchar_t out[64];
    swprintf(out, 64, L"%u.%u.%u.%u",
             HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
             HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    return out;
}
// 把 "v1.2.3" / "1.2.3" 解析成数字数组
static void ParseVer(const std::wstring& s, int out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    int idx = 0; size_t i = 0;
    while (i < s.size() && idx < 4) {
        if (s[i] >= L'0' && s[i] <= L'9') {
            int v = 0;
            while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') { v = v * 10 + (s[i] - L'0'); ++i; }
            out[idx++] = v;
        } else ++i;
    }
}
static int CmpVer(const int a[4], const int b[4]) {
    for (int i = 0; i < 4; ++i) { if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1; }
    return 0;
}

// ---------------- HTTP ----------------
static std::string HttpGet(const std::wstring& url, bool* ok) {
    if (ok) *ok = false;
    std::string out;
    HINTERNET hInet = InternetOpenW(L"CppUpdate/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hInet) return out;
    DWORD timeout = 8000;
    InternetSetOptionW(hInet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionW(hInet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    HINTERNET hUrl = InternetOpenUrlW(hInet, url.c_str(),
        L"User-Agent: CppEditor-Updater\r\nAccept: application/vnd.github+json\r\n", -1,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (!hUrl) { InternetCloseHandle(hInet); return out; }

    char buf[8192]; DWORD got = 0;
    while (InternetReadFile(hUrl, buf, sizeof(buf), &got) && got > 0) out.append(buf, got);
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hInet);
    if (ok) *ok = !out.empty();
    return out;
}

// 从 JSON 里抠字符串字段
static std::wstring JsonStr(const std::string& js, const char* key) {
    std::string pat = std::string("\"") + key + "\":\"";
    size_t p = js.find(pat);
    if (p == std::string::npos) return L"";
    p += pat.size();
    size_t e = js.find('"', p);
    if (e == std::string::npos) return L"";
    std::string s = js.substr(p, e - p);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
// 找第一个名字里带 needle 的下载地址
static std::wstring JsonAssetUrl(const std::string& js, const char* needle) {
    size_t pos = 0;
    while (true) {
        size_t p = js.find("\"browser_download_url\":\"", pos);
        if (p == std::string::npos) return L"";
        p += 24;
        size_t e = js.find('"', p);
        if (e == std::string::npos) return L"";
        std::string s = js.substr(p, e - p);
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
        std::wstring w((size_t)n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
        std::wstring nw(needle, needle + strlen(needle));
        if (w.find(nw) != std::wstring::npos) return w;
        pos = e;
    }
}

static bool DownloadTo(const std::wstring& url, const std::wstring& file) {
    HINTERNET hInet = InternetOpenW(L"CppUpdate/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hInet) return false;
    HINTERNET hUrl = InternetOpenUrlW(hInet, url.c_str(), L"User-Agent: CppEditor-Updater\r\n", -1,
                                      INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (!hUrl) { InternetCloseHandle(hInet); return false; }

    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { InternetCloseHandle(hUrl); InternetCloseHandle(hInet); return false; }

    char buf[65536]; DWORD got = 0; bool okAll = true;
    while (InternetReadFile(hUrl, buf, sizeof(buf), &got) && got > 0) {
        DWORD wr = 0;
        if (!WriteFile(f, buf, got, &wr, NULL) || wr != got) { okAll = false; break; }
    }
    CloseHandle(f);
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hInet);
    return okAll;
}

// ---------------- GitHub 测速 ----------------
struct HostCand { const wchar_t* host; const wchar_t* ip; };

// 只测延迟，不改 DNS；写 hosts 时用测出来最快的那个 IP
static const HostCand kCands[] = {
    { L"github.com",                L"20.205.243.166" },
    { L"github.com",                L"140.82.112.3"   },
    { L"api.github.com",            L"20.205.243.168" },
    { L"api.github.com",            L"140.82.113.6"   },
    { L"codeload.github.com",       L"20.205.243.165" },
    { L"objects.githubusercontent.com", L"185.199.108.133" },
    { L"raw.githubusercontent.com", L"185.199.108.133" },
};

static int TcpPing(const wchar_t* ip, int port, int timeoutMs) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return -1;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    sockaddr_in a; ZeroMemory(&a, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    char ipa[64] = {0};
    WideCharToMultiByte(CP_ACP, 0, ip, -1, ipa, 64, NULL, NULL);
    a.sin_addr.s_addr = inet_addr(ipa);

    DWORD t0 = GetTickCount();
    connect(s, (sockaddr*)&a, sizeof(a));
    int ms = -1;
    for (;;) {
        fd_set wf, ef;
        FD_ZERO(&wf); FD_SET(s, &wf);
        FD_ZERO(&ef); FD_SET(s, &ef);
        timeval tv; tv.tv_sec = 0; tv.tv_usec = 20000;
        int r = select(0, NULL, &wf, &ef, &tv);
        if (r > 0) {
            if (FD_ISSET(s, &wf)) ms = (int)(GetTickCount() - t0);
            else ms = -1;
            break;
        }
        if ((int)(GetTickCount() - t0) > timeoutMs) { ms = -1; break; }
    }
    closesocket(s);
    return ms;
}

static bool IsAdmin() {
    BOOL admin = FALSE;
    PSID g = NULL; SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &g)) {
        CheckTokenMembership(NULL, g, &admin);
        FreeSid(g);
    }
    return admin != FALSE;
}

static std::wstring HostsPath() {
    wchar_t win[MAX_PATH] = {0};
    GetWindowsDirectoryW(win, MAX_PATH);
    return std::wstring(win) + L"\\System32\\drivers\\etc\\hosts";
}

// 读 hosts、去掉旧块、写新块
static bool WriteHosts(const std::vector<std::pair<std::wstring, std::wstring>>& entries) {
    std::wstring path = HostsPath();
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    std::string old;
    if (f != INVALID_HANDLE_VALUE) {
        char buf[8192]; DWORD got = 0;
        while (ReadFile(f, buf, sizeof(buf), &got, NULL) && got > 0) old.append(buf, got);
        CloseHandle(f);
    }
    // 转成宽字符处理
    int n = MultiByteToWideChar(CP_ACP, 0, old.c_str(), (int)old.size(), NULL, 0);
    std::wstring w((size_t)n, L'\0');
    if (n) MultiByteToWideChar(CP_ACP, 0, old.c_str(), (int)old.size(), &w[0], n);

    // 砍掉旧的标记块
    size_t b = w.find(HOSTS_TAG);
    if (b != std::wstring::npos) {
        size_t e = w.find(L"# === CppEditor 结束 ===", b);
        if (e == std::wstring::npos) w = w.substr(0, b);
        else w = w.substr(0, b) + w.substr(e + 23);
    }
    if (!w.empty() && w.back() != L'\n') w += L"\r\n";
    w += HOSTS_TAG; w += L"\r\n";
    for (auto& e : entries) { w += e.second; w += L"\t"; w += e.first; w += L"\r\n"; }
    w += L"# === CppEditor 结束 ===\r\n";

    int m = WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string out((size_t)m, '\0');
    if (m) WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), &out[0], m, NULL, NULL);

    f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(f, out.data(), (DWORD)out.size(), &wr, NULL);
    CloseHandle(f);
    // 刷 DNS
    typedef BOOL (WINAPI *PFN_FC)(void);
    HMODULE dns = LoadLibraryW(L"dnsapi.dll");
    if (dns) {
        PFN_FC fc = (PFN_FC)GetProcAddress(dns, "DnsFlushResolverCache");
        if (fc) fc();
        FreeLibrary(dns);
    }
    return ok != FALSE;
}

// 测速 → 选最快的 → 写 hosts
static int DoHosts(bool quiet) {
    if (!IsAdmin()) {
        if (!quiet)
            MessageBoxW(NULL,
                L"写入 hosts 需要管理员权限。\n请右键以管理员身份运行 CppUpdate.exe，或在编辑器「帮助」里用「网络加速（写 hosts）」。",
                APP_NAME, MB_ICONINFORMATION);
        return 2;
    }

    int best = -1, bestMs = 1 << 30;
    const wchar_t* hosts[] = { L"github.com", L"api.github.com", L"codeload.github.com", L"objects.githubusercontent.com" };
    std::vector<std::pair<std::wstring, std::wstring>> pick;
    for (auto h : hosts) {
        int hb = -1, hms = 1 << 30;
        for (auto& c : kCands) {
            if (wcscmp(c.host, h) != 0) continue;
            int ms = TcpPing(c.ip, 443, 1500);
            if (ms >= 0 && ms < hms) { hms = ms; hb = (int)(&c - kCands); }
        }
        if (hb >= 0) {
            pick.push_back({ h, kCands[hb].ip });
            if (hms < bestMs) { bestMs = hms; best = hb; }
        }
    }
    if (pick.empty()) {
        if (!quiet) MessageBoxW(NULL, L"没能测到可用的 GitHub 节点，网络可能不通。", APP_NAME, MB_ICONWARNING);
        return 3;
    }
    bool ok = WriteHosts(pick);
    RegSetDword(L"HostsUpdated", (DWORD)time(NULL));
    if (!quiet) {
        wchar_t msg[512];
        swprintf(msg, 512, ok ? L"已写入 hosts，最快节点 %s（%d ms）。" : L"hosts 写入失败（可能被安全软件拦截）。",
                 kCands[best].ip, bestMs);
        MessageBoxW(NULL, msg, APP_NAME, MB_ICONINFORMATION);
    }
    return ok ? 0 : 4;
}

// ---------------- 检查更新 ----------------
static int DoCheck(const std::wstring& appExe, bool force, bool quiet) {
    // 冷却：6 小时内只查一次
    if (!force) {
        DWORD last = RegDword(L"LastCheck", 0);
        DWORD now = (DWORD)time(NULL);
        if (last && now > last && now - last < 6 * 3600) return 0;
    }
    RegSetDword(L"LastCheck", (DWORD)time(NULL));

    bool ok = false;
    std::string js = HttpGet(REPO_API, &ok);
    if (!ok) return 5;          // 网络不通，安静退出

    std::wstring tag = JsonStr(js, "tag_name");
    if (tag.empty()) return 6;  // 还没发过 release

    int nv[4], cv[4];
    ParseVer(tag, nv);
    ParseVer(FileVersion(appExe), cv);
    if (CmpVer(nv, cv) <= 0) return 0;    // 已是最新

    std::wstring body = JsonStr(js, "body");
    std::wstring dlg;
    dlg += L"发现新版本 " + tag + L"（当前 " + FileVersion(appExe) + L"）\n\n";
    dlg += body.empty() ? L"" : (body.substr(0, 600) + L"\n\n");
    dlg += L"现在下载并安装吗？（安装程序会在后台下载，完成后自动打开）";

    if (quiet) {
        // 静默模式也弹，但只有「下载 / 稍后」
    }
    int r = MessageBoxW(NULL, dlg.c_str(), APP_NAME, MB_YESNO | MB_ICONINFORMATION);
    if (r != IDYES) {
        RegSetDword(L"SkipVersion", (DWORD)(nv[0] * 10000 + nv[1] * 100 + nv[2]));
        return 0;
    }

    std::wstring url = JsonAssetUrl(js, "CppEditor-Setup.exe");
    if (url.empty()) {
        ShellExecuteW(NULL, L"open", L"https://github.com/1lbh1/CppEditor/releases", NULL, NULL, SW_SHOWNORMAL);
        return 7;
    }

    wchar_t tmp[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring file = std::wstring(tmp) + L"CppEditor-Setup-" + tag + L".exe";
    if (!DownloadTo(url, file)) {
        MessageBoxW(NULL, L"下载失败，可以打开 GitHub 发布页手动下载。", APP_NAME, MB_ICONWARNING);
        ShellExecuteW(NULL, L"open", L"https://github.com/1lbh1/CppEditor/releases", NULL, NULL, SW_SHOWNORMAL);
        return 8;
    }
    ShellExecuteW(NULL, L"open", file.c_str(), NULL, NULL, SW_SHOWNORMAL);
    return 0;
}

static std::wstring ArgValue(const std::wstring& cmd, const wchar_t* key) {
    std::wstring k = std::wstring(L"--") + key + L" ";
    size_t p = cmd.find(k);
    if (p == std::wstring::npos) return L"";
    p += k.size();
    if (p < cmd.size() && cmd[p] == L'"') {
        ++p;
        size_t e = cmd.find(L'"', p);
        return (e == std::wstring::npos) ? cmd.substr(p) : cmd.substr(p, e - p);
    }
    size_t e = cmd.find(L' ', p);
    return (e == std::wstring::npos) ? cmd.substr(p) : cmd.substr(p, e - p);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    std::wstring cmd = lpCmdLine ? lpCmdLine : L"";
    std::wstring app = ArgValue(cmd, L"app");
    if (app.empty()) {
        // 默认找同目录 / 上级目录的 CppEditor.exe
        std::wstring d = ExeDir();
        if (FileExists(d + L"\\CppEditor.exe")) app = d + L"\\CppEditor.exe";
        else if (FileExists(d + L"\\..\\CppEditor.exe")) app = d + L"\\..\\CppEditor.exe";
    }
    bool force = cmd.find(L"--force") != std::wstring::npos;
    bool onlyHosts = cmd.find(L"--hosts") != std::wstring::npos;
    bool quiet = cmd.find(L"--silent") != std::wstring::npos;

    int rc = 0;
    if (onlyHosts) {
        rc = DoHosts(quiet);
    } else {
        // 后台顺手做一次 hosts 优化（有管理员权限才写，静默失败）
        DoHosts(true);
        rc = app.empty() ? 1 : DoCheck(app, force, quiet);
    }
    WSACleanup();
    return rc;
}