#define NOMINMAX
#ifndef FBWX_UPDATER_TEST
#define FBWX_UPDATER_TEST 0
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winver.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "updater-safety.h"
#include "installer-runtime.h"

namespace {

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) reset(std::exchange(other.value_, nullptr));
        return *this;
    }
    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    void reset(HANDLE value = nullptr) {
        if (*this) CloseHandle(value_);
        value_ = value;
    }
private:
    HANDLE value_;
};

struct Failure {
    int code;
    std::wstring message;
};

[[noreturn]] void fail(int code, const wchar_t* message) {
    throw Failure{code, message};
}

bool sameText(const std::wstring& first, const std::wstring& second) {
    return CompareStringOrdinal(first.c_str(), static_cast<int>(first.size()),
        second.c_str(), static_cast<int>(second.size()), TRUE) == CSTR_EQUAL;
}

bool within(const std::wstring& path, const std::wstring& directory) {
    return sameText(path, directory) || (path.size() > directory.size()
        && path[directory.size()] == L'\\'
        && sameText(path.substr(0, directory.size()), directory));
}

bool reservedComponent(const std::wstring& value) {
    const auto stem = value.substr(0, value.find(L'.'));
    if (sameText(stem, L"CON") || sameText(stem, L"PRN") || sameText(stem, L"AUX")
        || sameText(stem, L"NUL") || sameText(stem, L"CLOCK$")) return true;
    return stem.size() == 4 && stem[3] >= L'1' && stem[3] <= L'9'
        && (sameText(stem.substr(0, 3), L"COM") || sameText(stem.substr(0, 3), L"LPT"));
}

std::wstring absolutePath(std::wstring path) {
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() < 3 || !((path[0] >= L'A' && path[0] <= L'Z')
        || (path[0] >= L'a' && path[0] <= L'z')) || path[1] != L':' || path[2] != L'\\')
        fail(3, L"更新路径需要使用本机的完整目录，请重新启动导演台后重试。");
    for (std::size_t index = 2; index < path.size(); ++index) {
        if (path[index] < 32 || std::wstring(L"\"<>|?*:").find(path[index]) != std::wstring::npos)
            fail(3, L"更新路径含有无效字符，请重新下载更新。");
    }
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    for (std::size_t start = 3; start < path.size();) {
        const auto end = path.find(L'\\', start);
        const auto component = path.substr(start, end == std::wstring::npos ? end : end - start);
        if (component.empty() || component == L"." || component == L".."
            || component.back() == L'.' || component.back() == L' ' || reservedComponent(component))
            fail(3, L"更新目录格式无效，请从已安装的导演台重新发起更新。");
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    const std::wstring drive = path.substr(0, 3);
    const UINT type = GetDriveTypeW(drive.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
        fail(3, L"更新需要使用本机可写磁盘，请检查安装目录。");
    return path;
}

std::wstring finalPath(HANDLE handle) {
    const DWORD length = GetFinalPathNameByHandleW(handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!length || length > 32768) fail(3, L"无法核对更新目录，请检查文件是否仍然存在。");
    std::wstring path(length + 1, L'\0');
    const DWORD actual = GetFinalPathNameByHandleW(handle, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!actual || actual >= path.size()) fail(3, L"更新目录核对失败，请重新启动导演台后重试。");
    path.resize(actual);
    if (path.rfind(L"\\\\?\\", 0) == 0) path.erase(0, 4);
    return absolutePath(std::move(path));
}

BY_HANDLE_FILE_INFORMATION fileInfo(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) fail(3, L"无法读取更新文件信息，请重新下载更新。");
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        fail(3, L"更新目录包含重定向链接，请使用普通本机目录。");
    return info;
}

struct PinnedDirectory {
    std::wstring path;
    std::vector<Handle> handles;
};

PinnedDirectory pinDirectory(const std::wstring& input) {
    const std::wstring path = absolutePath(input);
    PinnedDirectory result;
    for (std::size_t end = 3;;) {
        const std::wstring component = path.substr(0, end);
        Handle handle(CreateFileW(component.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!handle || !(fileInfo(handle.get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            fail(3, L"更新目录不可用或正在被移动，请关闭相关操作后重试。");
        result.path = finalPath(handle.get());
        result.handles.push_back(std::move(handle));
        if (end == path.size()) break;
        const auto next = path.find(L'\\', end + (end == 3 ? 0 : 1));
        end = next == std::wstring::npos ? path.size() : next;
    }
    return result;
}

std::wstring fileParent(const std::wstring& path) {
    const auto separator = path.find_last_of(L'\\');
    return separator == 2 ? path.substr(0, 3) : path.substr(0, separator);
}

std::wstring existingFile(const std::wstring& path) {
    Handle handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle || (fileInfo(handle.get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        fail(3, L"未找到已安装的导演台，请从原安装目录重新发起更新。");
    return finalPath(handle.get());
}

std::wstring localCache() {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder)))
        fail(3, L"无法取得当前用户的更新目录，请重新登录系统后重试。");
    std::wstring result(folder);
    CoTaskMemFree(folder);
    return result + L"\\FBW-X\\Updates";
}

std::uint64_t unsignedNumber(const std::wstring& text, std::uint64_t maximum) {
    if (text.empty() || text.find_first_not_of(L"0123456789") != std::wstring::npos)
        fail(2, L"更新参数不完整，请从导演台的检查更新入口重试。");
    wchar_t* end = nullptr;
    errno = 0;
    const auto value = std::wcstoull(text.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end || value == 0 || value > maximum)
        fail(2, L"更新参数超出有效范围，请重新下载更新。");
    return value;
}

std::vector<Handle> otherInstances(const std::wstring& expectedImage, DWORD excluded) {
    std::vector<Handle> result;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) fail(5, L"无法核对其它实例，未开始安装。");
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.get(), &entry)) fail(5, L"无法枚举实例，未开始安装。");
    do {
        if (entry.th32ProcessID == GetCurrentProcessId() || entry.th32ProcessID == excluded) continue;
        if (!sameText(entry.szExeFile, L"FBW-X Director.exe")) continue; // shortlist only; never a close/kill target
        Handle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        if (!process) { if (GetLastError() == ERROR_INVALID_PARAMETER) continue; fail(5, L"实例路径尚不能核验，请保存工作并自行关闭目标程序后重试。"); }
        std::wstring path(32768, L'\0'); DWORD length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) {
            if (WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) continue;
            fail(5, L"无法核对实例完整路径，未开始安装。");
        }
        path.resize(length);
        if (UpdaterSafety::sameImage(existingFile(absolutePath(path)), expectedImage)) result.push_back(std::move(process));
    } while (Process32NextW(snapshot.get(), &entry));
    return result;
}

// No window messages and no forced termination: preserve unsaved work on timeout.
void waitOtherInstances(const std::wstring& expectedImage, DWORD excluded, DWORD timeout) {
    auto processes = otherInstances(expectedImage, excluded);
    const auto start = GetTickCount64();
    for (const auto &process : processes) {
        const auto elapsed = GetTickCount64() - start;
        const DWORD remaining = elapsed >= timeout ? 0 : timeout - static_cast<DWORD>(elapsed);
        if (WaitForSingleObject(process.get(), remaining) != WAIT_OBJECT_0)
            fail(6, L"目标安装目录仍有实例运行；未强制关闭、未安装。请保存工作并正常退出后重试。");
    }
}

bool installedVersionMatches(const std::wstring& path, const std::wstring& expected) {
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (!size) return false;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return false;
    VS_FIXEDFILEINFO* info = nullptr; UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<LPVOID*>(&info), &length) ||
        !info || length < sizeof(*info) || info->dwSignature != VS_FFI_SIGNATURE) return false;
    const auto numeric = [](DWORD ms, DWORD ls) { return std::to_wstring(HIWORD(ms)) + L"." + std::to_wstring(LOWORD(ms)) +
        L"." + std::to_wstring(HIWORD(ls)) + L"." + std::to_wstring(LOWORD(ls)); };
    struct Translation { WORD language, codepage; }; Translation* translations = nullptr;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&translations), &length) ||
        !translations || !length || length % sizeof(Translation)) return false;
    const UINT count = length / sizeof(Translation);
    for (UINT index = 0; index < count; ++index) {
        const auto text = [&](const wchar_t* field) {
            wchar_t query[128]{};
            swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%s", translations[index].language, translations[index].codepage, field);
            wchar_t* value = nullptr; UINT chars = 0;
            if (!VerQueryValueW(data.data(), query, reinterpret_cast<LPVOID*>(&value), &chars) || !value || !chars) return std::wstring{};
            return std::wstring(value, chars - 1);
        };
        if (!UpdaterSafety::versionsAgree(expected, numeric(info->dwFileVersionMS, info->dwFileVersionLS),
            numeric(info->dwProductVersionMS, info->dwProductVersionLS), text(L"FileVersion"), text(L"ProductVersion"))) return false;
    }
    return true;
}

bool isDirectorApplication(const std::wstring& path) {
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (!size) return false;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return false;
    struct Translation { WORD language, codepage; };
    Translation* translations = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&translations), &length)
        || !translations) return false;
    for (UINT index = 0; index < length / sizeof(Translation); ++index) {
        wchar_t query[96]{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\ProductName", translations[index].language, translations[index].codepage);
        wchar_t* value = nullptr;
        UINT chars = 0;
        if (VerQueryValueW(data.data(), query, reinterpret_cast<LPVOID*>(&value), &chars) && value && chars > 1
            && (sameText(value, L"FBW-X Director") || sameText(value, L"FBW-X Agent"))) return true;
    }
    return false;
}

std::wstring registryText(const std::wstring& key, const wchar_t* name, DWORD view) {
    std::wstring value(32768, L'\0');
    DWORD bytes = static_cast<DWORD>(value.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | view,
            nullptr, value.data(), &bytes) != ERROR_SUCCESS || bytes < sizeof(wchar_t)) return {};
    value.resize(bytes / sizeof(wchar_t) - 1);
    return value;
}

void appendExecutableDirectory(std::vector<std::wstring>& candidates, const std::wstring& path,
                               const std::wstring& filename) {
    const auto separator = path.find_last_of(L"\\/");
    if (separator != std::wstring::npos && sameText(path.substr(separator + 1), filename))
        candidates.push_back(separator == 2 ? path.substr(0, 3) : path.substr(0, separator));
}

std::wstring shellFolder(REFKNOWNFOLDERID id) {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &folder))) return {};
    const std::wstring result(folder);
    CoTaskMemFree(folder);
    return result;
}

std::wstring shortcutTarget(const std::wstring& filename) {
    if (GetFileAttributesW(filename.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return {};
    IPersistFile* document = nullptr;
    std::wstring target(32768, L'\0');
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&document)))) {
        if (FAILED(document->Load(filename.c_str(), STGM_READ)) ||
            FAILED(link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH)))
            target.front() = L'\0';
        document->Release();
    }
    link->Release();
    target.resize(wcslen(target.c_str()));
    return target;
}

std::vector<BYTE> processOwner(HANDLE process) {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &rawToken)) return {};
    Handle token(rawToken);
    DWORD bytes = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &bytes);
    if (!bytes) return {};
    std::vector<BYTE> owner(bytes);
    if (!GetTokenInformation(token.get(), TokenUser, owner.data(), bytes, &bytes)) return {};
    return owner;
}

std::vector<std::wstring> existingInstallCandidates(const std::wstring& fallback) {
    std::vector<std::wstring> candidates;
    for (const DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
        for (const auto key : {L"Software\\FBW-X\\Director", L"Software\\FBW-X\\Agent"})
            candidates.push_back(registryText(key, L"InstallLocation", view));
        for (const auto name : {L"FBW-X Director", L"FBW-X Agent"}) {
            const auto key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\") + name;
            candidates.push_back(registryText(key, L"InstallLocation", view));
            const auto command = registryText(key, L"UninstallString", view);
            if (!command.empty()) {
                int count = 0;
                auto values = CommandLineToArgvW(command.c_str(), &count);
                if (values && count) appendExecutableDirectory(candidates, values[0], L"Uninstall.exe");
                if (values) LocalFree(values);
            }
        }
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(com)) {
        const auto desktop = shellFolder(FOLDERID_Desktop);
        const auto programs = shellFolder(FOLDERID_Programs);
        if (!desktop.empty()) for (const auto name : {L"FBW-X Agent.lnk", L"FBW-X Director.lnk", L"FBW-X Director 正式版.lnk"})
            appendExecutableDirectory(candidates, shortcutTarget(desktop + L"\\" + name), L"FBW-X Director.exe");
        if (!programs.empty()) for (const auto name : {L"FBW-X Agent\\FBW-X Agent.lnk",
                L"FBW-X Director\\FBW-X Director.lnk", L"FBW-X Director\\FBW-X Director 正式版.lnk"})
            appendExecutableDirectory(candidates, shortcutTarget(programs + L"\\" + name), L"FBW-X Director.exe");
        CoUninitialize();
    }
    const auto owner = processOwner(GetCurrentProcess());
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!owner.empty() && snapshot && Process32FirstW(snapshot.get(), &entry)) do {
        if (!sameText(entry.szExeFile, L"FBW-X Director.exe")) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        if (!process) continue;
        const auto candidateOwner = processOwner(process.get());
        if (candidateOwner.empty() || !EqualSid(reinterpret_cast<const TOKEN_USER*>(owner.data())->User.Sid,
                reinterpret_cast<const TOKEN_USER*>(candidateOwner.data())->User.Sid)) continue;
        std::wstring path(32768, L'\0');
        DWORD length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) continue;
        path.resize(length);
        appendExecutableDirectory(candidates, path, L"FBW-X Director.exe");
    } while (Process32NextW(snapshot.get(), &entry));
    candidates.push_back(fallback);
    candidates.push_back(fileParent(fallback) + L"\\FBW-X Agent");
    return candidates;
}

std::wstring utf8InstallPath(const std::wstring& filename) {
    Handle file(CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > 32768) return {};
    if (fileInfo(file.get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return {};
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size()) return {};
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
    const auto first = bytes.find_first_not_of(" \r\n\t");
    if (first == std::string::npos) return {};
    bytes = bytes.substr(first, bytes.find_last_not_of(" \r\n\t") - first + 1);
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring path(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), path.data(), length);
    return path;
}

bool hasSavedProjects(const std::wstring& installation) {
    const auto dataLocation = installation + L"\\data-location.txt";
    auto dataRoot = installation + L"\\user-data";
    if (GetFileAttributesW(dataLocation.c_str()) != INVALID_FILE_ATTRIBUTES) {
        dataRoot = utf8InstallPath(dataLocation);
        if (dataRoot.empty()) return false;
    }
    const auto sqlitePath = absolutePath(dataRoot) + L"\\production\\production.sqlite3";
    if (GetFileAttributesW(sqlitePath.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const auto parent = pinDirectory(fileParent(sqlitePath));
    const auto database = existingFile(sqlitePath);
    const int length = WideCharToMultiByte(CP_UTF8, 0, database.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (length <= 0) return false;
    std::string utf8(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, database.c_str(), -1, utf8.data(), length, nullptr, nullptr);
    const auto module = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return false;
    const auto open = reinterpret_cast<int(__cdecl*)(const char*, void**, int, const char*)>(GetProcAddress(module, "sqlite3_open_v2"));
    const auto prepare = reinterpret_cast<int(__cdecl*)(void*, const char*, int, void**, const char**)>(GetProcAddress(module, "sqlite3_prepare_v2"));
    const auto step = reinterpret_cast<int(__cdecl*)(void*)>(GetProcAddress(module, "sqlite3_step"));
    const auto finalize = reinterpret_cast<int(__cdecl*)(void*)>(GetProcAddress(module, "sqlite3_finalize"));
    const auto close = reinterpret_cast<int(__cdecl*)(void*)>(GetProcAddress(module, "sqlite3_close"));
    bool found = false;
    if (open && prepare && step && finalize && close) {
        void* connection = nullptr;
        void* statement = nullptr;
        if (open(utf8.c_str(), &connection, 1 /* SQLITE_OPEN_READONLY */, nullptr) == 0
            && prepare(connection, "SELECT 1 FROM projects LIMIT 1", -1, &statement, nullptr) == 0 && statement)
            found = step(statement) == 100; // SQLITE_ROW
        if (statement) finalize(statement);
        if (connection) close(connection);
    }
    FreeLibrary(module);
    return found;
}

int suggestInstallDirectory(const std::wstring& output, const std::wstring& fallback
#if FBWX_UPDATER_TEST
                            , const std::wstring& fixture
#endif
) {
    const auto defaultPath = absolutePath(fallback);
    std::vector<std::wstring> candidates;
#if FBWX_UPDATER_TEST
    if (!fixture.empty()) {
        const auto fixturePath = existingFile(absolutePath(fixture));
        const auto fixtureRoot = fileParent(fixturePath);
        if (GetFileAttributesW((fixtureRoot + L"\\.fbwx-test-only").c_str()) == INVALID_FILE_ATTRIBUTES)
            fail(3, L"安装识别测试必须使用专用目录。");
        for (const auto field : {L"registered", L"uninstall", L"shortcut", L"running"}) {
            std::wstring value(32768, L'\0');
            const auto length = GetPrivateProfileStringW(L"locations", field, L"", value.data(),
                static_cast<DWORD>(value.size()), fixturePath.c_str());
            value.resize(length);
            if (!value.empty() && within(absolutePath(value), fixtureRoot)) candidates.push_back(std::move(value));
        }
        if (within(defaultPath, fixtureRoot)) candidates.push_back(defaultPath);
    } else
#endif
    candidates = existingInstallCandidates(defaultPath);
    std::vector<std::wstring> checked;
    std::wstring choice;
    bool choiceHasProjects = false;
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        try {
            const auto directory = pinDirectory(candidate);
            const auto& path = directory.path;
            if (std::any_of(checked.begin(), checked.end(), [&](const auto& previous) { return sameText(path, previous); }))
                continue;
            checked.push_back(path);
#if !FBWX_UPDATER_TEST
            if (GetFileAttributesW((path + L"\\.fbwx-test-only").c_str()) != INVALID_FILE_ATTRIBUTES) continue;
#endif
            const auto executable = existingFile(path + L"\\FBW-X Director.exe");
            if (!isDirectorApplication(executable)) continue;
            bool projects = false;
            try { projects = hasSavedProjects(path); }
            catch (const Failure&) { /* The executable is still a valid upgrade target. */ }
            if (choice.empty() || (!choiceHasProjects && projects)) {
                choice = path;
                choiceHasProjects = projects;
            }
        } catch (const Failure&) { /* Stale shortcuts and former install locations are common. */ }
    }
    const auto outputPath = absolutePath(output);
    const auto temporary = pinDirectory(fileParent(outputPath));
    Handle file(CreateFileW(outputPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    const auto content = L"\xfeff[install]\r\npath=" + choice + L"\r\n";
    const auto bytes = static_cast<DWORD>(content.size() * sizeof(wchar_t));
    DWORD written = 0;
    if (!file || !WriteFile(file.get(), content.data(), bytes, &written, nullptr) || written != bytes)
        fail(3, L"无法记录识别到的旧安装位置。");
    return 0;
}

struct Arguments {
    DWORD parent = 0;
    std::wstring installer;
    std::wstring sha256;
    std::wstring installDirectory;
    std::wstring version;
    std::uint64_t bytes = 0;
    bool restart = false, staged = false;
    std::wstring stage, inventory, evidence;
    std::wstring runtimeDigest;
    std::uint64_t runtimeBytes = 0;
    bool removeRuntime = false, installerReportsErrors = false;
#if FBWX_UPDATER_TEST
    std::wstring testRoot;
    bool anyTestParent = false;
    std::size_t failAfter = 0;
    DWORD waitMilliseconds = 120000;
#endif
};

Arguments arguments(int count, wchar_t** values) {
    Arguments args;
    std::vector<std::wstring> seen;
    for (int index = 1; index < count; ++index) {
        const std::wstring option(values[index]);
        if (std::find(seen.begin(), seen.end(), option) != seen.end())
            fail(2, L"更新参数重复，请从导演台重新发起更新。");
        seen.push_back(option);
        if (option == L"--restart") { args.restart = true; continue; }
        if (option == L"--apply-staged") { args.staged = true; continue; }
        if (option == L"--remove-runtime") { args.removeRuntime = true; continue; }
        if (option == L"--installer-reports-errors") { args.installerReportsErrors = true; continue; }
#if FBWX_UPDATER_TEST
        if (option == L"--headless") continue;
        if (option == L"--test-parent-any") { args.anyTestParent = true; continue; }
#endif
        if (++index >= count) fail(2, L"更新参数缺失，请从导演台重新发起更新。");
        const std::wstring value(values[index]);
        if (option == L"--pid") args.parent = static_cast<DWORD>(unsignedNumber(value, MAXDWORD));
        else if (option == L"--installer") args.installer = absolutePath(value);
        else if (option == L"--sha256") args.sha256 = value;
        else if (option == L"--bytes") args.bytes = unsignedNumber(value, 262144000);
        else if (option == L"--install-dir") args.installDirectory = absolutePath(value);
        else if (option == L"--version") args.version = value;
        else if (option == L"--stage") args.stage = absolutePath(value);
        else if (option == L"--inventory") args.inventory = absolutePath(value);
        else if (option == L"--evidence") args.evidence = absolutePath(value);
        else if (option == L"--runtime-sha256") args.runtimeDigest = value;
        else if (option == L"--runtime-bytes") args.runtimeBytes = unsignedNumber(value, InstallerRuntime::maxBytes);
#if FBWX_UPDATER_TEST
        else if (option == L"--test-root") args.testRoot = absolutePath(value);
        else if (option == L"--test-wait-ms") args.waitMilliseconds = static_cast<DWORD>(unsignedNumber(value, 120000));
        else if (option == L"--test-fail-after") args.failAfter = static_cast<std::size_t>(unsignedNumber(value, 4096));
#endif
        else fail(2, L"更新参数无法识别，请从导演台的检查更新入口重试。");
    }
    std::array<unsigned, 4> targetVersion{};
    if (!UpdaterSafety::version(args.version, targetVersion)) {
        if (args.staged || args.removeRuntime)
            fail(2, L"安装程序未传入有效的目标版本。请重新运行完整的导演台安装包。");
        fail(2, L"在线更新缺少已核验的目标版本。请从导演台重新检查更新。");
    }
    if (!args.runtimeDigest.empty() && (args.runtimeDigest.size() != 64 ||
        args.runtimeDigest.find_first_not_of(L"0123456789abcdef") != std::wstring::npos))
        fail(2, L"导演运行组件的核验信息无效。");
    if (args.installerReportsErrors && !args.staged && !args.removeRuntime)
        fail(2, L"此参数仅用于安装程序的安装或卸载步骤。");
    if (args.removeRuntime) {
        if (args.installDirectory.empty() || args.runtimeDigest.empty() || args.runtimeBytes || args.staged ||
            !args.stage.empty() || !args.inventory.empty() || !args.evidence.empty() || args.parent ||
            !args.installer.empty() || !args.sha256.empty() || args.bytes || args.restart)
            fail(2, L"导演运行组件的卸载参数无效。");
        return args;
    }
    if (args.staged) {
        if (args.stage.empty() || args.inventory.empty() || args.evidence.empty() || args.installDirectory.empty() ||
            args.parent || !args.installer.empty() || !args.sha256.empty() || args.bytes || args.restart ||
            (args.runtimeDigest.empty() != (args.runtimeBytes == 0)))
            fail(2, L"暂存事务参数无效，未修改安装目录。");
        return args;
    }
    if (!args.stage.empty() || !args.inventory.empty() || !args.evidence.empty() || args.runtimeBytes || !args.runtimeDigest.empty())
        fail(2, L"更新模式参数混用。");
    if (!args.parent || args.parent == GetCurrentProcessId() || args.installer.empty()
        || args.installDirectory.empty() || !args.bytes || args.sha256.size() != 64
        || args.sha256.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos)
        fail(2, L"更新核验信息不完整，请重新下载更新。");
    return args;
}

std::wstring quoteArgument(const std::wstring& value) {
    // Validated local paths contain no quote characters and never end in a slash.
    return L"\"" + value + L"\"";
}

Handle launch(const std::wstring& executable, std::wstring command, const std::wstring& directory, int errorCode, const wchar_t* message) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_UNICODE_ENVIRONMENT, nullptr, directory.c_str(), &startup, &process)) fail(errorCode, message);
    CloseHandle(process.hThread);
    return Handle(process.hProcess);
}

void verifyHash(HANDLE file, const Arguments& args) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || static_cast<std::uint64_t>(size.QuadPart) != args.bytes)
        fail(4, L"更新安装包大小不符，请在导演台中重新下载更新。");
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        fail(4, L"系统无法验证更新安装包，请重新启动系统后重试。");
    struct AlgorithmClose {
        BCRYPT_ALG_HANDLE value;
        ~AlgorithmClose() { BCryptCloseAlgorithmProvider(value, 0); }
    } algorithmClose{algorithm};
    DWORD objectBytes = 0, received = 0;
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectBytes), sizeof(objectBytes), &received, 0) < 0)
        fail(4, L"更新安装包校验初始化失败，请重试。");
    std::vector<UCHAR> object(objectBytes);
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(algorithm, &hash, object.data(), objectBytes, nullptr, 0, 0) < 0)
        fail(4, L"更新安装包校验初始化失败，请重试。");
    struct HashClose {
        BCRYPT_HASH_HANDLE value;
        ~HashClose() { BCryptDestroyHash(value); }
    } hashClose{hash};
    std::array<UCHAR, 65536> buffer{};
    for (;;) {
        DWORD length = 0;
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &length, nullptr))
            fail(4, L"更新安装包读取失败，请重新下载更新。");
        if (!length) break;
        if (BCryptHashData(hash, buffer.data(), length, 0) < 0)
            fail(4, L"更新安装包校验失败，请重新下载更新。");
    }
    std::array<UCHAR, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        fail(4, L"更新安装包校验失败，请重新下载更新。");
    std::wstring actual;
    const wchar_t* digits = L"0123456789abcdef";
    for (const auto value : digest) { actual.push_back(digits[value >> 4]); actual.push_back(digits[value & 15]); }
    if (!sameText(actual, args.sha256)) fail(4, L"更新安装包完整性核验失败，请重新下载更新。");
}

DWORD actualParent() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) fail(5, L"无法核对导演台进程，请从导演台重新发起更新。");
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot.get(), &entry)) {
        do {
            if (entry.th32ProcessID == GetCurrentProcessId()) return entry.th32ParentProcessID;
        } while (Process32NextW(snapshot.get(), &entry));
    }
    fail(5, L"无法核对导演台进程，请从导演台重新发起更新。");
}

Handle parentProcess(const Arguments& args, const std::wstring& expectedImage) {
#if FBWX_UPDATER_TEST
    if (!args.anyTestParent && actualParent() != args.parent)
#else
    if (actualParent() != args.parent)
#endif
        fail(5, L"更新进程与导演台不匹配，请从原安装目录重新发起更新。");
    Handle parent(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, args.parent));
    if (!parent) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) return Handle();
        fail(5, L"无法等待导演台退出，请关闭导演台后重试更新。");
    }
    if (WaitForSingleObject(parent.get(), 0) == WAIT_OBJECT_0) return Handle();
    std::wstring image(32768, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(parent.get(), 0, image.data(), &length)) {
        // Windows can stop reporting the image while the matched parent is still exiting.
        constexpr DWORD exitGraceMilliseconds = 2000;
        if (WaitForSingleObject(parent.get(), exitGraceMilliseconds) == WAIT_OBJECT_0) return Handle();
        fail(5, L"无法核对正在运行的导演台，请重新发起更新。");
    }
    image.resize(length);
    if (!UpdaterSafety::sameImage(existingFile(absolutePath(std::move(image))), expectedImage))
        fail(5, L"更新目标与正在运行的导演台不一致，请从原安装目录重新发起更新。");
    return parent;
}

void writableDirectory(const std::wstring& path) {
    const std::wstring probe = path + L"\\.fbwx-update-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(GetTickCount64()) + L".tmp";
    Handle file(CreateFileW(probe.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (!file) fail(10, L"当前用户无法更新此安装目录，请检查目录权限后重试。");
}

Handle installationLock(const std::wstring &path) {
    const auto lockPath = InstallerRuntime::longPath(path) / L".fbwx-installation.lock";
    Handle lock(CreateFileW(lockPath.c_str(), GENERIC_READ | DELETE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (!lock) fail(10, L"无法锁定此安装目录，请关闭其他安装或卸载窗口后重试。");
    return lock;
}

int removeRuntime(const Arguments &args) {
    auto install = pinDirectory(args.installDirectory);
    auto lock = installationLock(install.path);
    waitOtherInstances(install.path + L"\\FBW-X Director.exe", 0, 0);
    const auto parent = InstallerRuntime::longPath(install.path) / L"runtime";
    if (InstallerRuntime::attributes(parent) == INVALID_FILE_ATTRIBUTES) return 0;
    try {
        InstallerRuntime::removeOwned(parent / L"harness", std::string(args.runtimeDigest.begin(), args.runtimeDigest.end()));
        std::error_code ignored;
        std::filesystem::remove(parent, ignored);
    } catch (...) {
        fail(16, L"无法移除已安装的导演运行组件。请退出此安装的导演台后重试。");
    }
    return 0;
}

int applyStaged(const Arguments& args) {
    auto stage = pinDirectory(args.stage), install = pinDirectory(args.installDirectory), evidenceParent = pinDirectory(fileParent(args.evidence));
    std::array<wchar_t, MAX_PATH + 1> windows{};
    const auto n = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
    if (!n || n >= windows.size() || install.path.size() <= 3 || within(install.path, absolutePath(windows.data())) ||
        within(stage.path, install.path) || within(install.path, stage.path) || within(evidenceParent.path, install.path) ||
        !sameText(fileParent(args.inventory), stage.path) || !sameText(fileParent(args.evidence), evidenceParent.path))
        fail(3, L"暂存事务路径不安全，未修改安装目录。");
    const auto originalExecutable = install.path + L"\\FBW-X Director.exe";
    auto lock = installationLock(install.path);
    waitOtherInstances(originalExecutable, 0, 0); // installer never closes or kills any instance.
    UpdaterSafety::ordinaryPath(args.inventory);
    std::ifstream inventory{std::filesystem::path(args.inventory)}; if (!inventory) fail(3, L"暂存包清单缺失。");
    std::vector<std::wstring> files; std::vector<Handle> pinned; std::string line; std::uint64_t total = 0;
    while (std::getline(inventory, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.size() > 400 || files.size() >= 4096 ||
            std::any_of(line.begin(), line.end(), [](unsigned char c) { return c < 32 || c > 126; })) fail(3, L"包清单格式无效。");
        const auto first = line.find('|'), second = first == std::string::npos ? first : line.find('|', first + 1);
        if (first != 64 || second == std::string::npos || line.find('|', second + 1) != std::string::npos) fail(3, L"包清单格式无效。");
        const std::wstring hash(line.begin(), line.begin() + first), bytes(line.begin() + first + 1, line.begin() + second), relative(line.begin() + second + 1, line.end());
        if (!UpdaterSafety::payloadPath(relative) || hash.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) fail(3, L"包清单含不安全路径。");
        Arguments expected; expected.bytes = unsignedNumber(bytes, 262144000); expected.sha256 = hash;
        if ((total += expected.bytes) > 262144000) fail(3, L"暂存包超过大小上限。");
        const auto path = stage.path + L"\\" + relative; UpdaterSafety::ordinaryPath(path);
        Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!file || (fileInfo(file.get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fileInfo(file.get()).nNumberOfLinks != 1) fail(3, L"暂存文件类型不安全。");
        verifyHash(file.get(), expected); files.push_back(relative); pinned.push_back(std::move(file));
    }
    if (std::find(files.begin(), files.end(), L"FBW-X Director.exe") == files.end() ||
        !installedVersionMatches(stage.path + L"\\FBW-X Director.exe", args.version)) fail(13, L"暂存包数值/字符串版本与目标不一致，未修改安装目录。");
    writableDirectory(install.path);
    std::unique_ptr<InstallerRuntime::Installation> runtime;
    if (args.runtimeBytes) {
        const auto package = stage.path + L"\\harness.pack";
        const auto address = InstallerRuntime::longPath(package);
        Handle input(CreateFileW(address.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!input || (fileInfo(input.get()).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fileInfo(input.get()).nNumberOfLinks != 1)
            fail(4, L"导演运行组件的文件类型无效。");
        Arguments expected; expected.sha256 = args.runtimeDigest; expected.bytes = args.runtimeBytes;
        verifyHash(input.get(), expected);
        try {
            runtime = std::make_unique<InstallerRuntime::Installation>(install.path, package,
                std::string(args.runtimeDigest.begin(), args.runtimeDigest.end()));
        } catch (...) {
            fail(16, L"导演运行组件未能解包。已保留原安装，请检查可用磁盘空间和安装目录权限。");
        }
    }
    const auto result = UpdaterSafety::applyPayload(stage.path, install.path, args.evidence, files, [&](std::size_t written) {
#if FBWX_UPDATER_TEST
        if (args.failAfter && written == args.failAfter) throw std::runtime_error("TEST ONLY injected payload failure");
#endif
        if (written == files.size()) {
            if (!installedVersionMatches(originalExecutable, args.version)) throw std::runtime_error("installed version mismatch");
            if (runtime) runtime->activate();
        }
    });
    if (!result.committed) {
        bool restored = result.rollbackComplete;
        if (runtime) try { runtime->rollback(); } catch (...) { restored = false; }
        fail(restored ? 14 : 15, restored ? L"安装失败，原文件已回滚；暂存和备份已保留。"
            : L"安装失败且回滚未完整完成；请勿启动，保留事务目录联系支持。");
    }
    if (runtime) runtime->finish();
    return 0;
}

int applyUpdate(const Arguments& args) {
    std::wstring cacheRoot = localCache();
#if FBWX_UPDATER_TEST
    if (!args.testRoot.empty()) cacheRoot = args.testRoot;
#endif
    auto cache = pinDirectory(cacheRoot);
    auto installerDirectory = pinDirectory(fileParent(args.installer));
    if (!within(installerDirectory.path, cache.path))
        fail(3, L"更新安装包不在当前用户的下载目录，请从导演台重新下载。");
    if (args.installer.size() < 5 || !sameText(args.installer.substr(args.installer.size() - 4), L".exe"))
        fail(3, L"更新安装包格式无效，请重新下载更新。");
    Handle installer(CreateFileW(args.installer.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!installer) fail(3, L"更新安装包不可读取或正在被修改，请稍后重试。");
    const auto info = fileInfo(installer.get());
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || info.nNumberOfLinks != 1)
        fail(3, L"更新安装包类型无效，请重新下载更新。");
    const std::wstring installerPath = finalPath(installer.get());
    if (!within(installerPath, cache.path)) fail(3, L"更新安装包位置核验失败，请重新下载。");
    verifyHash(installer.get(), args);

    auto installation = pinDirectory(args.installDirectory);
    std::array<wchar_t, MAX_PATH + 1> windows{};
    const UINT windowsLength = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
    if (!windowsLength || windowsLength >= windows.size() || installation.path.size() <= 3
        || within(installation.path, absolutePath(windows.data())) || within(installation.path, cache.path))
        fail(3, L"当前安装目录无法用于自动更新，请检查导演台安装位置。");
    const std::wstring executable = installation.path + L"\\FBW-X Director.exe";
    const std::wstring originalImage = existingFile(executable);
    Handle parent = parentProcess(args, originalImage);
    writableDirectory(installation.path);

    const std::wstring lockPath = cache.path + L"\\.update-apply.lock";
    Handle lock(CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!lock) {
        if (GetLastError() == ERROR_SHARING_VIOLATION)
            fail(7, L"已有一个更新任务正在运行，请等待其完成。");
        fail(10, L"当前用户无法写入更新缓存目录，请检查目录权限后重试。");
    }
    const auto lockInfo = fileInfo(lock.get());
    if ((lockInfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || lockInfo.nNumberOfLinks != 1)
        fail(7, L"更新任务锁异常，请重新启动导演台后重试。");

    DWORD waitMilliseconds = 120000;
#if FBWX_UPDATER_TEST
    waitMilliseconds = args.waitMilliseconds;
#endif
    if (parent && WaitForSingleObject(parent.get(), waitMilliseconds) != WAIT_OBJECT_0)
        fail(6, L"导演台尚未退出，更新暂未安装。请保存工作并关闭导演台后重新更新。");
    parent.reset();
    waitOtherInstances(originalImage, args.parent, waitMilliseconds);
    // NSIS consumes the unquoted /D= remainder as the complete installation path.
    // /D= must be the final argument, including when the path contains spaces.
    Handle setup = launch(installerPath, quoteArgument(installerPath) + L" /S /D=" + installation.path,
        installation.path, 8, L"更新安装程序未能启动，安装包已保留，请重新启动导演台后重试。");
    if (WaitForSingleObject(setup.get(), INFINITE) != WAIT_OBJECT_0)
        fail(8, L"更新安装状态暂时无法确认，请等待安装程序结束后重试。");
    DWORD exitCode = 0;
    if (!GetExitCodeProcess(setup.get(), &exitCode) || exitCode != 0)
        fail(8, L"更新安装未完成，安装包已保留。请关闭占用目录的程序后重试。");
    if (!sameText(existingFile(executable), originalImage))
        fail(8, L"更新后的导演台位置核验失败，请重新运行安装程序。");
    // Mandatory signed-manifest version; filename never decides whether verification runs.
    if (!installedVersionMatches(executable, args.version))
        fail(13, L"安装结果的数值/字符串版本与已签名清单不一致；未重装或启动，安装包及事务证据已保留。");
    if (args.restart) {
        Handle restarted = launch(executable, quoteArgument(executable), installation.path, 9,
            L"更新已安装，导演台未能自动启动。请从原安装目录手动打开导演台。");
    }
    return 0;
}

void recordInstallerResult(unsigned code) {
    wchar_t name[32768];
    const auto length = GetModuleFileNameW(nullptr, name, ARRAYSIZE(name));
    if (!length || length >= ARRAYSIZE(name)) return;
    const std::wstring path(name, length);
    const auto sep = path.rfind(L'\\');
    if (sep == std::wstring::npos) return;
    const auto dir = path.substr(0, sep);
    const auto leaf = dir.substr(dir.rfind(L'\\') + 1);
    if (leaf.size() != 42 || leaf.compare(0, 6, L"apply-") != 0) return;
    const auto receipt = dir + L"\\install-result.txt";
    Handle file(CreateFileW(receipt.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return;
    const auto number = std::to_string(code);
    DWORD written = 0;
    WriteFile(file.get(), number.data(), static_cast<DWORD>(number.size()), &written, nullptr);
}

void reportFailure(const Failure& failure, bool headless) {
#if FBWX_UPDATER_TEST
    if (headless) {
        OutputDebugStringW(failure.message.c_str());
        const std::wstring line = failure.message + L"\r\n";
        const int length = WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
        std::string bytes(length, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), bytes.data(), length, nullptr, nullptr);
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        return;
    }
#else
    (void)headless;
#endif
    MessageBoxW(nullptr, failure.message.c_str(), L"FBW-X Director 更新", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;
    wchar_t** values = CommandLineToArgvW(GetCommandLineW(), &count);
    bool headless = false;
#if FBWX_UPDATER_TEST
    for (int index = 1; values && index < count; ++index) if (sameText(values[index], L"--headless")) headless = true;
#endif
    bool installerReportsErrors = false;
    bool recordingUpdate = false;
    int result = 0;
    try {
        if (!values) fail(2, L"更新启动参数读取失败，请从导演台重新发起更新。");
        if (count >= 2 && sameText(values[1], L"--suggest-install-dir")) {
            // This mode only reads existing installation information and writes the installer-owned result.
            installerReportsErrors = true;
#if FBWX_UPDATER_TEST
            if (count != 4 && count != 5) fail(2, L"安装识别参数无效。");
            result = suggestInstallDirectory(values[2], values[3], count == 5 ? values[4] : L"");
#else
            if (count != 4) fail(2, L"安装识别参数无效。");
            result = suggestInstallDirectory(values[2], values[3]);
#endif
            LocalFree(values);
            return result;
        }
        if (count == (headless ? 2 : 1))
            fail(2, L"这是导演台的安装与更新助手。首次安装请运行 FBW-X Director 的 Setup.exe 安装包。");
        const auto args = arguments(count, values);
        installerReportsErrors = args.installerReportsErrors;
        if (args.removeRuntime) result = removeRuntime(args);
        else {
            recordingUpdate = !args.staged;
            result = args.staged ? applyStaged(args) : applyUpdate(args);
            if (recordingUpdate) recordInstallerResult(result);
        }
    } catch (const Failure& failure) {
        if (recordingUpdate) recordInstallerResult(failure.code);
        if (!installerReportsErrors) reportFailure(failure, headless);
        result = failure.code;
    } catch (...) {
        if (recordingUpdate) recordInstallerResult(11);
        if (!installerReportsErrors) reportFailure({11, L"更新遇到异常，安装包已保留，请重新启动导演台后重试。"}, headless);
        result = 11;
    }
    if (values) LocalFree(values);
    return result;
}
