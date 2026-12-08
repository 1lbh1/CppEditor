// CppEditor Setup - 单文件安装程序（原生 Win32，静态链接，无 DLL 依赖）
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <string>
#include <cwchar>

#define APP_NAME    L"C++ 编辑器"
#define APP_VERSION L"1.0.0"

#define IDR_EDITOR      101
#define IDR_TOOLCHAIN   102
#define IDR_PACK        103
#define IDR_UPDATE      104
#define IDD_SETUP       201
#define IDC_PATH        1001
#define IDC_BROWSE      1002
#define IDC_STATUS      1003
#define IDC_PROGRESS    1004

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static HINSTANCE g_hInst;
static std::wstring g_dir;
static bool g_done = false;

static std::wstring GetRegString(HKEY root, const wchar_t* sub, const wchar_t* name) {
    HKEY k = NULL;
    std::wstring out;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[512]; DWORD sz = sizeof(buf); DWORD type = 0;
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ)
            out = buf;
        RegCloseKey(k);
    }
    return out;
}


static bool WriteResToFile(int id, const std::wstring& dst) {
    HRSRC hr = FindResourceW(g_hInst, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!hr) return false;
    HGLOBAL hg = LoadResource(g_hInst, hr);
    if (!hg) return false;
    void* p = LockResource(hg);
    DWORD size = SizeofResource(g_hInst, hr);
    if (!p || !size) return false;
    HANDLE h = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    const BYTE* q = (const BYTE*)p;
    DWORD left = size, wr = 0;
    bool ok = true;
    while (left > 0) {
        DWORD chunk = left > (1u << 22) ? (1u << 22) : left;
        if (!WriteFile(h, q, chunk, &wr, NULL) || wr != chunk) { ok = false; break; }
        q += chunk; left -= chunk;
    }
    CloseHandle(h);
    return ok;
}

// 用系统自带 tar.exe 解压 zip；失败则退回 PowerShell Expand-Archive
static bool ExtractZip(const std::wstring& zip, const std::wstring& dir) {
    wchar_t sys[MAX_PATH] = {0};
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring tar = std::wstring(sys) + L"\\tar.exe";

    std::wstring cmd;
    if (FileExists(tar)) {
        cmd = L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + dir + L"\"";
    } else {
        cmd = L"powershell -NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '"
              + zip + L"' -DestinationPath '" + dir + L"' -Force\"";
    }

    std::wstring cl = L"\"" + tar + L"\"";
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    std::wstring mutableCmd = cmd;
    if (!CreateProcessW(NULL, &mutableCmd[0], NULL, NULL, FALSE, CREATE_NO_WINDOW,
                        NULL, dir.c_str(), &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return code == 0;
}

static void SetStatus(HWND dlg, const std::wstring& s) {
    SetDlgItemTextW(dlg, IDC_STATUS, s.c_str());
}

static bool WriteEmbeddedExe(const std::wstring& dst) {
    HRSRC hr = FindResourceW(g_hInst, MAKEINTRESOURCEW(IDR_EDITOR), (LPCWSTR)RT_RCDATA);
    if (!hr) return false;
    HGLOBAL hg = LoadResource(g_hInst, hr);
    if (!hg) return false;
    void* p = LockResource(hg);
    DWORD size = SizeofResource(g_hInst, hr);
    if (!p || !size) return false;

    HANDLE h = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, p, size, &wr, NULL);
    CloseHandle(h);
    return ok && wr == size;
}

static void CreateShortcut(const std::wstring& lnkPath, const std::wstring& exePath) {
    IShellLinkW* psl = NULL;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                   IID_IShellLinkW, (void**)&psl))) {
        psl->SetPath(exePath.c_str());
        psl->SetWorkingDirectory(exePath.substr(0, exePath.find_last_of(L'\\')).c_str());
        psl->SetDescription(L"C/C++ 编辑器");
        IPersistFile* ppf = NULL;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
            ppf->Save(lnkPath.c_str(), TRUE);
            ppf->Release();
        }
        psl->Release();
    }
}

static void WriteUninstallRegistry(const std::wstring& dxe) {
    HKEY k = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CppEditor",
            0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    std::wstring disp = APP_NAME, ver = APP_VERSION, pub = L"CppEditor";
    std::wstring icon = dxe + L",0";
    std::wstring uninst = L"\"" + dxe + L"\" --uninstall";
    std::wstring loc = dxe.substr(0, dxe.find_last_of(L'\\'));
    DWORD zero = 0, est = 4096;

    RegSetValueExW(k, L"DisplayName", 0, REG_SZ, (const BYTE*)disp.c_str(), (DWORD)((disp.size() + 1) * 2));
    RegSetValueExW(k, L"DisplayVersion", 0, REG_SZ, (const BYTE*)ver.c_str(), (DWORD)((ver.size() + 1) * 2));
    RegSetValueExW(k, L"Publisher", 0, REG_SZ, (const BYTE*)pub.c_str(), (DWORD)((pub.size() + 1) * 2));
    RegSetValueExW(k, L"DisplayIcon", 0, REG_SZ, (const BYTE*)icon.c_str(), (DWORD)((icon.size() + 1) * 2));
    RegSetValueExW(k, L"UninstallString", 0, REG_SZ, (const BYTE*)uninst.c_str(), (DWORD)((uninst.size() + 1) * 2));
    RegSetValueExW(k, L"InstallLocation", 0, REG_SZ, (const BYTE*)loc.c_str(), (DWORD)((loc.size() + 1) * 2));
    RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (const BYTE*)&zero, sizeof(DWORD));
    RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (const BYTE*)&zero, sizeof(DWORD));
    RegSetValueExW(k, L"EstimatedSize", 0, REG_DWORD, (const BYTE*)&est, sizeof(DWORD));
    RegCloseKey(k);
}


static bool EnsureToolchain(HWND dlg) {
    std::wstring gpp = g_dir + L"\\mingw64\\bin\\g++.exe";
    if (FileExists(gpp)) return true;   // 已有，升级时跳过

    if (dlg) SetStatus(dlg, L"正在安装编译器（约 400 MB），请稍等…");
    if (dlg) SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 45, 0);
    UpdateWindow(dlg ? dlg : GetDesktopWindow());

    wchar_t tmp[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring zip = std::wstring(tmp) + L"CppEditor_toolchain.zip";
    if (!WriteResToFile(IDR_TOOLCHAIN, zip)) return false;

    if (dlg) SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 60, 0);
    bool ok = ExtractZip(zip, g_dir);
    DeleteFileW(zip.c_str());
    return ok && FileExists(gpp);
}

static LRESULT Install(HWND dlg) {
    SetStatus(dlg, L"正在写入程序文件…");
    SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 20, 0);

    wchar_t path[MAX_PATH] = {0};
    GetDlgItemTextW(dlg, IDC_PATH, path, MAX_PATH);
    g_dir = path;

    SHCreateDirectoryExW(NULL, g_dir.c_str(), NULL);
    std::wstring dxe = g_dir + L"\\CppEditor.exe";

    WriteResToFile(IDR_PACK, g_dir + L"\\CppPack.exe");
    WriteResToFile(IDR_UPDATE, g_dir + L"\\CppUpdate.exe");

    if (!WriteEmbeddedExe(dxe)) {
        std::wstring msg = std::wstring(L"写入程序文件失败：\n") + g_dir +
                    L"\n\n可能目标文件正在运行，或没有写入权限。";
        MessageBoxW(dlg, msg.c_str(), L"安装失败", MB_ICONERROR);
        return 0;
    }
    SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 40, 0);

    SetStatus(dlg, L"正在安装编译器…");
    if (!EnsureToolchain(dlg)) {
        MessageBoxW(dlg, L"编译器解压失败，编辑器仍可安装，之后可在安装目录手动放置 mingw64 文件夹。",
                    L"提示", MB_ICONWARNING);
    }
    SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 80, 0);

    SetStatus(dlg, L"正在注册卸载信息…");
    WriteUninstallRegistry(dxe);
    SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 80, 0);

    SetStatus(dlg, L"正在创建快捷方式…");
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    wchar_t appdata[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        CreateShortcut(std::wstring(appdata) +
                       L"\\Microsoft\\Windows\\Start Menu\\Programs\\C++ 编辑器.lnk", dxe);
    }
    wchar_t desktop[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desktop))) {
        CreateShortcut(std::wstring(desktop) + L"\\C++ 编辑器.lnk", dxe);
    }
    CoUninitialize();

    SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETPOS, 100, 0);
    SetStatus(dlg, L"安装完成。");
    g_done = true;

    std::wstring okMsg = std::wstring(L"安装完成！\n\n位置：") + dxe +
                    L"\n\n现在启动 C++ 编辑器吗？";
    if (MessageBoxW(dlg, okMsg.c_str(), L"安装完成",
                    MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        ShellExecuteW(NULL, L"open", dxe.c_str(), NULL, g_dir.c_str(), SW_SHOWNORMAL);
    }
    EndDialog(dlg, IDOK);
    return 0;
}

static void BrowseFolder(HWND dlg) {
    BROWSEINFOW bi; ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = dlg;
    bi.lpszTitle = L"选择安装目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t p[MAX_PATH] = {0};
        if (SHGetPathFromIDListW(pidl, p)) {
            std::wstring s = p;
            if (s.find(L"CppEditor") == std::wstring::npos) s += L"\\CppEditor";
            SetDlgItemTextW(dlg, IDC_PATH, s.c_str());
        }
        CoTaskMemFree(pidl);
    }
}

static INT_PTR CALLBACK DlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        wchar_t local[MAX_PATH] = {0};
        SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local);
        std::wstring def = std::wstring(local) + L"\\Programs\\CppEditor";
        SetDlgItemTextW(dlg, IDC_PATH, def.c_str());
        SendDlgItemMessageW(dlg, IDC_PROGRESS, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        std::wstring ver = GetRegString(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CppEditor", L"DisplayVersion");
        std::wstring st;
        if (ver.empty()) {
            st = L"未检测到已安装的版本，将全新安装 v";
            st += APP_VERSION;
        } else {
            st = L"检测到已安装 v" + ver + L"，本次安装 v" + APP_VERSION + L"（覆盖升级）。";
        }
        st += L"\n程序为单个 exe，静态链接，不需要运行库和 Python。";
        SetStatus(dlg, st);

        HICON ic = (HICON)LoadImageW(g_hInst, L"MAINICON", IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
        if (ic) {
            SendMessageW(dlg, WM_SETICON, ICON_BIG, (LPARAM)ic);
            SendMessageW(dlg, WM_SETICON, ICON_SMALL, (LPARAM)ic);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: Install(dlg); return TRUE;
        case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
        case IDC_BROWSE: BrowseFolder(dlg); return TRUE;
        }
        return TRUE;
    case WM_CLOSE:
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int) {
    g_hInst = hInst;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc; icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    // 静默安装：Setup.exe /S
    if (lpCmdLine && wcsstr(lpCmdLine, L"/S")) {
        wchar_t local[MAX_PATH] = {0};
        SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, local);
        g_dir = std::wstring(local) + L"\\Programs\\CppEditor";
        SHCreateDirectoryExW(NULL, g_dir.c_str(), NULL);
        std::wstring dxe = g_dir + L"\\CppEditor.exe";
        WriteResToFile(IDR_PACK, g_dir + L"\\CppPack.exe");
    WriteResToFile(IDR_UPDATE, g_dir + L"\\CppUpdate.exe");
        if (WriteEmbeddedExe(dxe)) {
            EnsureToolchain(NULL);
            WriteUninstallRegistry(dxe);
        }
        CoUninitialize();
        return 0;
    }

    DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_SETUP), NULL, DlgProc, 0);
    CoUninitialize();
    return 0;
}