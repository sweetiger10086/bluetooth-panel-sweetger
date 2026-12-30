#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <objbase.h>

#include <string>

using namespace std;

#define IDI_SETUPICON 101
#define IDR_PAYLOAD_APP 1001
#define IDR_PAYLOAD_REPAIR 1002
#define IDR_PAYLOAD_README 1003
#define IDR_PAYLOAD_UNINSTALL 1004

#define IDC_TITLE 1001
#define IDC_SUBTITLE 1002
#define IDC_PATH 1003
#define IDC_AUTOSTART 1004
#define IDC_STATUS 1005
#define IDC_INSTALL 1006
#define IDC_CANCEL 1007
#define IDC_APPICON 1008

static HINSTANCE g_hinst = nullptr;
static HFONT g_fontTitle = nullptr;
static HFONT g_fontSub = nullptr;
static HFONT g_fontBody = nullptr;
static HFONT g_fontSmall = nullptr;
static HBRUSH g_bg = nullptr;
static int g_dpi = 96;
static bool g_installed = false;
static bool g_busy = false;

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static wstring getLocalAppData() {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, buf)))
        return buf;
    return L".";
}

static wstring getAppData() {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, buf)))
        return buf;
    return L".";
}

static HFONT makeFont(int px, bool bold) {
    return CreateFontW(-px, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static bool extractResource(HINSTANCE hinst, UINT id, const wstring& dest) {
    HRSRC res = FindResourceW(hinst, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!res) return false;
    DWORD size = SizeofResource(hinst, res);
    HGLOBAL mem = LoadResource(hinst, res);
    if (!mem) return false;
    const void* data = LockResource(mem);
    if (!data) return false;
    HANDLE f = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, data, size, &written, nullptr);
    CloseHandle(f);
    return ok && written == size;
}

static void killRunningApp() {
    wchar_t cmd[] = L"taskkill.exe /IM BluetoothPanel.exe /F";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 4000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

static bool setAutostart(const wstring& appPath, bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS st = ERROR_SUCCESS;
    if (enable) {
        wstring value = L"\"" + appPath + L"\" --startup";
        st = RegSetValueExW(key, L"BluetoothPanel", 0, REG_SZ, (const BYTE*)value.c_str(),
            (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(key, L"BluetoothPanel");
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    if (st != ERROR_SUCCESS) return false;

    HKEY cfg = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\BluetoothPanel", 0, nullptr, 0,
        KEY_SET_VALUE, nullptr, &cfg, nullptr) == ERROR_SUCCESS) {
        DWORD one = 1;
        RegSetValueExW(cfg, L"AutostartConfigured", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
        RegCloseKey(cfg);
    }
    return true;
}

static bool createShortcut(const wstring& linkPath, const wstring& target,
    const wstring& args, const wstring& workDir, const wstring& desc,
    const wstring& iconPath) {
    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_IShellLinkW, (void**)&link);
    if (FAILED(hr)) return false;
    link->SetPath(target.c_str());
    if (!args.empty()) link->SetArguments(args.c_str());
    if (!workDir.empty()) link->SetWorkingDirectory(workDir.c_str());
    if (!desc.empty()) link->SetDescription(desc.c_str());
    if (!iconPath.empty()) link->SetIconLocation(iconPath.c_str(), 0);

    IPersistFile* file = nullptr;
    hr = link->QueryInterface(IID_IPersistFile, (void**)&file);
    if (SUCCEEDED(hr)) {
        hr = file->Save(linkPath.c_str(), TRUE);
        file->Release();
    }
    link->Release();
    return SUCCEEDED(hr);
}

static bool createStartMenuShortcuts(const wstring& dest, const wstring& appPath) {
    wstring programs = getAppData() + L"\\Microsoft\\Windows\\Start Menu\\Programs";
    CreateDirectoryW(programs.c_str(), nullptr);
    wstring link = programs + L"\\蓝牙快控.lnk";
    wstring unlink = programs + L"\\卸载蓝牙快控.lnk";
    bool ok = createShortcut(link, appPath, L"", dest, L"蓝牙快控 - 状态栏蓝牙面板", appPath);

    wstring uninstall = dest + L"\\uninstall.bat";
    wstring args = L"/c \"" + uninstall + L"\"";
    wstring cmd = L"C:\\Windows\\System32\\cmd.exe";
    ok = createShortcut(unlink, cmd, args, dest, L"卸载蓝牙快控", appPath) && ok;
    return ok;
}

static bool doInstall(HWND hwnd) {
    const wstring dest = getLocalAppData() + L"\\Programs\\BluetoothPanel";
    if (SHCreateDirectoryExW(nullptr, dest.c_str(), nullptr) != ERROR_SUCCESS &&
        GetFileAttributesW(dest.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(hwnd, L"无法创建安装目录。", L"安装失败", MB_ICONERROR);
        return false;
    }

    killRunningApp();
    const wstring app = dest + L"\\BluetoothPanel.exe";
    const wstring repair = dest + L"\\repair-bluetooth.ps1";
    const wstring readme = dest + L"\\README.txt";
    const wstring uninstall = dest + L"\\uninstall.bat";

    if (!extractResource(g_hinst, IDR_PAYLOAD_APP, app) ||
        !extractResource(g_hinst, IDR_PAYLOAD_REPAIR, repair) ||
        !extractResource(g_hinst, IDR_PAYLOAD_README, readme) ||
        !extractResource(g_hinst, IDR_PAYLOAD_UNINSTALL, uninstall)) {
        MessageBoxW(hwnd, L"释放安装文件失败，请重新下载安装包。", L"安装失败", MB_ICONERROR);
        return false;
    }

    bool autostart = IsDlgButtonChecked(hwnd, IDC_AUTOSTART) == BST_CHECKED;
    if (!setAutostart(app, autostart)) {
        MessageBoxW(hwnd, L"写入开机自启动项失败。", L"安装提示", MB_ICONWARNING);
    }

    createStartMenuShortcuts(dest, app);

    HINSTANCE r = ShellExecuteW(hwnd, L"open", app.c_str(), nullptr, dest.c_str(), SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) {
        MessageBoxW(hwnd, L"程序已安装，但启动失败。请稍后从开始菜单打开。", L"安装提示", MB_ICONWARNING);
    }
    return true;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_bg = CreateSolidBrush(RGB(255, 255, 255));
        g_fontTitle = makeFont(S(24), true);
        g_fontSub = makeFont(S(13), false);
        g_fontBody = makeFont(S(14), false);
        g_fontSmall = makeFont(S(12), false);

        HICON icon = (HICON)LoadImageW(g_hinst, MAKEINTRESOURCEW(IDI_SETUPICON), IMAGE_ICON,
            S(56), S(56), LR_DEFAULTCOLOR);
        HWND hIcon = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ICON,
            S(28), S(26), S(56), S(56), hwnd, (HMENU)IDC_APPICON, g_hinst, nullptr);
        SendMessageW(hIcon, STM_SETICON, (WPARAM)icon, 0);

        HWND t = CreateWindowExW(0, L"STATIC", L"蓝牙快控  安装程序", WS_CHILD | WS_VISIBLE,
            S(100), S(26), S(540), S(34), hwnd, (HMENU)IDC_TITLE, g_hinst, nullptr);
        SendMessageW(t, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
        HWND s = CreateWindowExW(0, L"STATIC",
            L"Windows 10 / 11 · 状态栏蓝牙面板 · 当前用户安装，无需管理员",
            WS_CHILD | WS_VISIBLE, S(102), S(62), S(540), S(24), hwnd,
            (HMENU)IDC_SUBTITLE, g_hinst, nullptr);
        SendMessageW(s, WM_SETFONT, (WPARAM)g_fontSub, TRUE);

        CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ,
            S(28), S(104), S(624), S(2), hwnd, nullptr, g_hinst, nullptr);

        HWND pl = CreateWindowExW(0, L"STATIC", L"安装位置", WS_CHILD | WS_VISIBLE,
            S(28), S(124), S(600), S(22), hwnd, nullptr, g_hinst, nullptr);
        SendMessageW(pl, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
        wstring dest = getLocalAppData() + L"\\Programs\\BluetoothPanel";
        HWND pv = CreateWindowExW(0, L"STATIC", dest.c_str(), WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS,
            S(28), S(148), S(624), S(24), hwnd, (HMENU)IDC_PATH, g_hinst, nullptr);
        SendMessageW(pv, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

        HWND cb = CreateWindowExW(0, L"BUTTON", L"开机自启动（推荐）",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, S(28), S(190), S(300), S(26),
            hwnd, (HMENU)IDC_AUTOSTART, g_hinst, nullptr);
        SendMessageW(cb, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
        SendMessageW(cb, BM_SETCHECK, BST_CHECKED, 0);

        HWND st = CreateWindowExW(0, L"STATIC", L"准备就绪。点击“安装”开始。",
            WS_CHILD | WS_VISIBLE, S(28), S(238), S(624), S(52), hwnd,
            (HMENU)IDC_STATUS, g_hinst, nullptr);
        SendMessageW(st, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

        HWND install = CreateWindowExW(0, L"BUTTON", L"安装",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            S(430), S(310), S(130), S(40), hwnd, (HMENU)IDC_INSTALL, g_hinst, nullptr);
        SendMessageW(install, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            S(570), S(310), S(82), S(40), hwnd, (HMENU)IDC_CANCEL, g_hinst, nullptr);
        SendMessageW(cancel, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        int id = GetDlgCtrlID((HWND)lParam);
        if (id == IDC_SUBTITLE || id == IDC_PATH)
            SetTextColor(hdc, RGB(105, 105, 105));
        else if (id == IDC_STATUS)
            SetTextColor(hdc, RGB(60, 60, 60));
        else
            SetTextColor(hdc, RGB(24, 24, 24));
        return (LRESULT)g_bg;
    }

    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(hwnd, &r);
        FillRect((HDC)wParam, &r, g_bg);
        return 1;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_CANCEL) {
            if (!g_busy) DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDC_INSTALL) {
            if (g_installed) {
                DestroyWindow(hwnd);
                return 0;
            }
            if (g_busy) return 0;
            g_busy = true;
            EnableWindow(GetDlgItem(hwnd, IDC_INSTALL), FALSE);
            EnableWindow(GetDlgItem(hwnd, IDC_CANCEL), FALSE);
            SetWindowTextW(GetDlgItem(hwnd, IDC_STATUS), L"正在安装，请稍候…");
            UpdateWindow(hwnd);

            bool ok = doInstall(hwnd);
            g_busy = false;
            EnableWindow(GetDlgItem(hwnd, IDC_CANCEL), TRUE);
            if (ok) {
                g_installed = true;
                SetWindowTextW(GetDlgItem(hwnd, IDC_STATUS),
                    L"安装完成。程序已启动并驻留状态栏，可在托盘图标上右键打开菜单。");
                SetWindowTextW(GetDlgItem(hwnd, IDC_INSTALL), L"完成");
                EnableWindow(GetDlgItem(hwnd, IDC_INSTALL), TRUE);
                SetFocus(GetDlgItem(hwnd, IDC_INSTALL));
            } else {
                SetWindowTextW(GetDlgItem(hwnd, IDC_STATUS), L"安装未完成，请查看提示。");
                EnableWindow(GetDlgItem(hwnd, IDC_INSTALL), TRUE);
            }
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        if (!g_busy) DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (g_fontTitle) DeleteObject(g_fontTitle);
        if (g_fontSub) DeleteObject(g_fontSub);
        if (g_fontBody) DeleteObject(g_fontBody);
        if (g_fontSmall) DeleteObject(g_fontSmall);
        if (g_bg) DeleteObject(g_bg);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    g_hinst = hinst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    HDC screen = GetDC(nullptr);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (g_dpi < 96) g_dpi = 96;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(IDI_SETUPICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(IDI_SETUPICON), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    wc.lpszClassName = L"BluetoothPanelSetupWnd";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);

    int w = S(680), h = S(382);
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"蓝牙快控 安装程序",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        x, y, w, h, nullptr, nullptr, hinst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
