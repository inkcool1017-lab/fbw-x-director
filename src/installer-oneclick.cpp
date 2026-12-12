// FBW-X Director one-click installer with a minimal tech-styled UI (no NSIS).
// Layout: [installer exe][zip payload][footer: 8-byte zip offset][8-byte zip size]["FBWXZIP1"]
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <thread>
#include <atomic>

static const wchar_t* kAppExe = L"\\FBW-X Director.exe";
static const char kFooterMagic[8] = {'F', 'B', 'W', 'X', 'Z', 'I', 'P', '1'};
static const int kWidth = 620, kHeight = 360;
static const wchar_t* kClass = L"FBWXInstallWindow";

static HWND g_window = nullptr;
static HFONT g_title = nullptr, g_sub = nullptr, g_body = nullptr, g_small = nullptr;
static std::atomic<int> g_progress{0};
static std::atomic<bool> g_done{false};
static std::wstring g_status = L"准备安装…";
static std::wstring g_error;

static const COLORREF kBg = RGB(13, 16, 20);
static const COLORREF kPanel = RGB(20, 25, 31);
static const COLORREF kAccent = RGB(64, 220, 180);
static const COLORREF kText = RGB(236, 241, 245);
static const COLORREF kMuted = RGB(128, 140, 152);

static std::wstring selfPath() {
    wchar_t buffer[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    return buffer;
}

static bool locatePayload(const std::wstring& exe, unsigned long long& offset, unsigned long long& size) {
    HANDLE file = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER length{};
    bool ok = false;
    if (GetFileSizeEx(file, &length) && length.QuadPart > 24) {
        LARGE_INTEGER footerPos{};
        footerPos.QuadPart = length.QuadPart - 24;
        if (SetFilePointerEx(file, footerPos, nullptr, FILE_BEGIN)) {
            unsigned char footer[24] = {};
            DWORD read = 0;
            if (ReadFile(file, footer, sizeof(footer), &read, nullptr) && read == sizeof(footer) &&
                memcmp(footer + 16, kFooterMagic, 8) == 0) {
                memcpy(&offset, footer, 8);
                memcpy(&size, footer + 8, 8);
                ok = offset > 0 && size > 0 && offset + size + 24 == static_cast<unsigned long long>(length.QuadPart);
            }
        }
    }
    CloseHandle(file);
    return ok;
}

static bool run(const std::wstring& command) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring line = command;
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code < 2;  // robocopy uses 1 for success, 0 for no change
}

static void setStatus(const wchar_t* text, int progress) {
    g_status = text ? text : L"";
    g_progress = progress;
    if (g_window) InvalidateRect(g_window, nullptr, FALSE);
}

static void installWorker(std::wstring work, std::wstring zip, std::wstring target) {
    setStatus(L"正在解包安装文件…", 12);
    const std::wstring extractDir = work + L"\\payload";
    CreateDirectoryW(extractDir.c_str(), nullptr);
    if (!run(L"tar.exe -xf \"" + zip + L"\" -C \"" + extractDir + L"\"")) {
        g_error = L"解压失败：系统缺少 tar 组件。";
        g_done = true;
        PostMessageW(g_window, WM_APP + 2, 0, 0);
        return;
    }
    setStatus(L"正在写入程序文件…", 55);
    SHCreateDirectoryExW(nullptr, target.c_str(), nullptr);
    run(L"taskkill /f /im \"FBW-X Director.exe\"");
    if (!run(L"robocopy \"" + extractDir + L"\" \"" + target + L"\" /e /nfl /ndl /njh /njs")) {
        g_error = L"写入程序文件失败，请确认没有其他程序占用。";
        g_done = true;
        PostMessageW(g_window, WM_APP + 2, 0, 0);
        return;
    }
    setStatus(L"正在创建快捷方式…", 82);
    wchar_t desktop[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desktop))) {
        const std::wstring link = std::wstring(desktop) + L"\\FBW-X Director.lnk";
        IShellLinkW* shellLink = nullptr;
        if (SUCCEEDED(CoInitialize(nullptr)) &&
            SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                       reinterpret_cast<void**>(&shellLink)))) {
            const std::wstring appPath = target + kAppExe;
            shellLink->SetPath(appPath.c_str());
            shellLink->SetWorkingDirectory(target.c_str());
            IPersistFile* persist = nullptr;
            if (SUCCEEDED(shellLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persist)))) {
                persist->Save(link.c_str(), TRUE);
                persist->Release();
            }
            shellLink->Release();
        }
    }
    setStatus(L"安装完成，正在启动…", 100);
    const std::wstring appPath = target + kAppExe;
    run(L"\"" + appPath + L"\"");
    std::wstring cleanup = L"cmd.exe /c rmdir /s /q \"" + work + L"\"";
    run(cleanup);
    g_done = true;
    PostMessageW(g_window, WM_APP + 2, 0, 0);
}

static void paint(HDC dc, RECT client) {
    HBRUSH background = CreateSolidBrush(kBg);
    FillRect(dc, &client, background);
    DeleteObject(background);

    SetBkMode(dc, TRANSPARENT);
    // Accent hairline at top
    RECT top{0, 0, client.right, 2};
    HBRUSH accent = CreateSolidBrush(kAccent);
    FillRect(dc, &top, accent);
    DeleteObject(accent);

    SetTextColor(dc, kText);
    SelectObject(dc, g_title);
    TextOutW(dc, 40, 38, L"FBW-X DIRECTOR", 14);
    SelectObject(dc, g_small);
    SetTextColor(dc, kMuted);
    TextOutW(dc, 40, 74, L"AI 导演台 · 0.11.33", 14);

    // Package / progress panel
    RECT panel{32, 130, client.right - 32, 168};
    HBRUSH panelBrush = CreateSolidBrush(kPanel);
    HBRUSH old = static_cast<HBRUSH>(SelectObject(dc, panelBrush));
    RoundRect(dc, panel.left, panel.top, panel.right, panel.bottom, 8, 8);
    SelectObject(dc, old);
    DeleteObject(panelBrush);

    const int percent = g_progress.load();
    RECT filled = panel;
    filled.right = panel.left + static_cast<int>((panel.right - panel.left) * percent / 100.0);
    if (filled.right > panel.left) {
        HBRUSH accentBrush = CreateSolidBrush(kAccent);
        old = static_cast<HBRUSH>(SelectObject(dc, accentBrush));
        RoundRect(dc, filled.left, filled.top, filled.right, filled.bottom, 8, 8);
        SelectObject(dc, old);
        DeleteObject(accentBrush);
    }

    SelectObject(dc, g_body);
    SetTextColor(dc, kText);
    std::wstring status = g_error.empty() ? g_status : (L"安装未完成：" + g_error);
    TextOutW(dc, 40, 188, status.c_str(), static_cast<int>(status.size()));
    SelectObject(dc, g_small);
    SetTextColor(dc, kMuted);
    const std::wstring counter = std::to_wstring(percent) + L"%";
    TextOutW(dc, client.right - 80, 188, counter.c_str(), static_cast<int>(counter.size()));

    // Footer note
    const wchar_t* note = g_error.empty()
        ? L"安装到 %LOCALAPPDATA%\\Programs\\FBW-X Director · 不需要管理员权限"
        : L"可以关闭窗口后重新运行本安装程序。";
    TextOutW(dc, 40, client.bottom - 62, note, static_cast<int>(wcslen(note)));
    const wchar_t* hint = L"（本安装器不依赖任何第三方安装引擎）";
    TextOutW(dc, 40, client.bottom - 40, hint, static_cast<int>(wcslen(hint)));
}

static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        RECT client{};
        GetClientRect(window, &client);
        paint(dc, client);
        EndPaint(window, &ps);
        return 0;
    }
    case WM_APP + 1:
        g_progress = static_cast<int>(wParam);
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_APP + 2:
        InvalidateRect(window, nullptr, FALSE);
        SetTimer(window, 1, 1400, nullptr);
        return 0;
    case WM_TIMER:
        DestroyWindow(window);
        return 0;
    case WM_LBUTTONDOWN:
        SendMessageW(window, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

static void logLine(const char* text) {
    wchar_t tempPath[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempPath);
    const std::wstring path = std::wstring(tempPath) + L"fbwx-install.log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(strlen(text)), &written, nullptr);
    WriteFile(file, "\r\n", 2, &written, nullptr);
    CloseHandle(file);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    logLine("start");
    g_title = CreateFontW(-30, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_sub = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_body = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_small = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    WNDCLASSW cls{};
    cls.lpfnWndProc = windowProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cls.lpszClassName = kClass;
    RegisterClassW(&cls);

    const int screenW = GetSystemMetrics(SM_CXSCREEN), screenH = GetSystemMetrics(SM_CYSCREEN);
    g_window = CreateWindowExW(WS_EX_APPWINDOW, kClass, L"FBW-X Director 安装程序",
                               WS_POPUP, (screenW - kWidth) / 2, (screenH - kHeight) / 2, kWidth, kHeight,
                               nullptr, nullptr, instance, nullptr);
    if (!g_window) { logLine("window-create-failed"); MessageBoxW(nullptr, L"\u65e0\u6cd5\u521b\u5efa\u5b89\u88c5\u7a97\u53e3\u3002", L"FBW-X Director \u5b89\u88c5", MB_ICONERROR); return 1; }
    logLine("window-created");
    ShowWindow(g_window, SW_SHOW);
    UpdateWindow(g_window);

    const std::wstring exe = selfPath();
    unsigned long long offset = 0, size = 0;
    if (!locatePayload(exe, offset, size)) {
        g_error = L"安装包不完整（未找到内嵌载荷）";
        g_done = true;
        InvalidateRect(g_window, nullptr, FALSE);
        SetTimer(g_window, 1, 2600, nullptr);
    } else {
        wchar_t tempRoot[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::wstring work = std::wstring(tempRoot) + L"FBW-X-Install-" + std::to_wstring(GetTickCount64());
        CreateDirectoryW(work.c_str(), nullptr);
        const std::wstring zip = work + L"\\payload.zip";
        HANDLE source = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        HANDLE target = CreateFileW(zip.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        bool copied = false;
        if (source != INVALID_HANDLE_VALUE && target != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER pos{};
            pos.QuadPart = static_cast<LONGLONG>(offset);
            copied = SetFilePointerEx(source, pos, nullptr, FILE_BEGIN) != 0;
            char buffer[1 << 20];
            unsigned long long remaining = size;
            unsigned long long total = size;
            while (copied && remaining > 0) {
                DWORD want = static_cast<DWORD>(remaining > sizeof(buffer) ? sizeof(buffer) : remaining);
                DWORD read = 0;
                if (!ReadFile(source, buffer, want, &read, nullptr) || read == 0) { copied = false; break; }
                DWORD written = 0;
                if (!WriteFile(target, buffer, read, &written, nullptr) || written != read) { copied = false; break; }
                remaining -= read;
                g_progress = static_cast<int>(8 + 30 * (total - remaining) / total);
                InvalidateRect(g_window, nullptr, FALSE);
            }
        }
        if (source != INVALID_HANDLE_VALUE) CloseHandle(source);
        if (target != INVALID_HANDLE_VALUE) CloseHandle(target);
        if (!copied) {
            g_error = L"无法写出临时文件，请检查 TEMP 目录";
            InvalidateRect(g_window, nullptr, FALSE);
            SetTimer(g_window, 1, 2600, nullptr);
        } else {
            wchar_t localAppData[MAX_PATH] = {};
            SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData);
            const std::wstring installTarget = std::wstring(localAppData) + L"\\Programs\\FBW-X Director";
            std::thread(installWorker, work, zip, installTarget).detach();
        }
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return g_error.empty() ? 0 : 3;
}
