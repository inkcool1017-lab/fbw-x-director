#pragma once

#include <cstdint>
#include <fstream>
#include <set>
#include <string_view>
#include <utility>
#include "updater-safety.h"

namespace InstallerRuntime {
namespace fs = std::filesystem;
constexpr auto inventoryName = L".fbwx-runtime-inventory";
constexpr std::uint32_t maxFiles = 150000;
constexpr std::uint64_t maxBytes = 2ull * 1024 * 1024 * 1024;

inline fs::path longPath(const std::wstring &path) { return fs::path(L"\\\\?\\" + path); }

inline void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

inline bool digestText(const std::string &value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}

inline fs::path relativePath(const std::string &text) {
    require(!text.empty() && text.size() <= 1024 && text.front() != '/' &&
        text.find_first_of("\\<>:\"|?*") == std::string::npos, "invalid runtime path");
    require(std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32; }), "invalid runtime path");
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    require(size > 0, "invalid runtime path encoding");
    std::wstring path(size, L'\0');
    require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), path.data(), size) == size,
            "invalid runtime path encoding");
    require(UpdaterSafety::folded(path) != inventoryName, "runtime archive overwrites the inventory");
    for (std::size_t start = 0; start <= path.size();) {
        const auto end = path.find(L'/', start);
        const auto component = path.substr(start, end == std::wstring::npos ? end : end - start);
        require(!component.empty() && component.back() != L'.' && component.back() != L' ' && component.size() <= 255,
                "invalid runtime path component");
        const auto stem = UpdaterSafety::folded(component.substr(0, component.find(L'.')));
        require(stem != L"con" && stem != L"prn" && stem != L"aux" && stem != L"nul" && stem != L"clock$" &&
            !(stem.size() == 4 && ((stem[3] >= L'0' && stem[3] <= L'9') || stem[3] == L'¹' || stem[3] == L'²' || stem[3] == L'³') &&
                (stem.starts_with(L"com") || stem.starts_with(L"lpt"))), "reserved runtime path component");
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    std::replace(path.begin(), path.end(), L'/', L'\\');
    return fs::path(path);
}

inline DWORD attributes(const fs::path &path) {
    const auto result = GetFileAttributesW(path.c_str());
    if (result == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        require(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "cannot inspect runtime path");
    } else require(!(result & FILE_ATTRIBUTE_REPARSE_POINT), "runtime path is redirected");
    return result;
}

class Directories {
public:
    Directories(fs::path root, bool create) : root_(std::move(root)), create_(create) {}

    void check(const fs::path &relative) {
        if (relative.empty() || known_.contains(relative)) return;
        check(relative.parent_path());
        const auto path = root_ / relative;
        const auto flags = attributes(path);
        if (flags == INVALID_FILE_ATTRIBUTES && create_)
            require(CreateDirectoryW(path.c_str(), nullptr) != 0, "cannot create runtime directory");
        else require(flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_DIRECTORY), "runtime directory is a file");
        known_.insert(relative);
    }

    void removeEmpty() const {
        for (auto iter = known_.rbegin(); iter != known_.rend(); ++iter) {
            std::error_code ignored;
            fs::remove(root_ / *iter, ignored);
        }
    }

private:
    fs::path root_;
    bool create_;
    std::set<fs::path> known_;
};

inline bool removeOwned(const fs::path &root, const std::string &expected = {}) {
    if (attributes(root) == INVALID_FILE_ATTRIBUTES) return true;
    const auto inventory = root / inventoryName;
    if (attributes(inventory) == INVALID_FILE_ATTRIBUTES) return false;
    std::ifstream list(inventory, std::ios::binary);
    std::string header;
    require(static_cast<bool>(std::getline(list, header)) && header.starts_with("FBWXHR01 ") &&
        digestText(header.substr(9)) && (expected.empty() || header.substr(9) == expected),
        "runtime inventory does not match this installation");
    Directories directories(root, false);
    std::set<std::wstring> seen;
    std::vector<fs::path> files;
    std::string line;
    while (std::getline(list, line)) {
        require(seen.size() < maxFiles, "too many runtime inventory entries");
        const auto relative = relativePath(line);
        require(seen.insert(UpdaterSafety::folded(relative.native())).second, "duplicate runtime inventory entry");
        directories.check(relative.parent_path());
        const auto path = root / relative;
        const auto flags = attributes(path);
        require(flags == INVALID_FILE_ATTRIBUTES || !(flags & FILE_ATTRIBUTE_DIRECTORY), "runtime file is a directory");
        if (flags != INVALID_FILE_ATTRIBUTES) files.push_back(path);
    }
    require(list.eof(), "cannot read runtime inventory");
    list.close();
    for (const auto &path : files) fs::remove(path);
    directories.removeEmpty();
    fs::remove(inventory);
    std::error_code ignored;
    fs::remove(root, ignored); // An unlisted user file keeps its directory in place.
    return true;
}

inline void readExact(std::ifstream &stream, char *bytes, std::size_t count) {
    require(static_cast<bool>(stream.read(bytes, static_cast<std::streamsize>(count))), "truncated runtime archive");
}

template <std::size_t Width>
std::uint64_t readNumber(std::ifstream &stream) {
    std::array<unsigned char, Width> bytes{};
    readExact(stream, reinterpret_cast<char *>(bytes.data()), bytes.size());
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < Width; ++i) result |= std::uint64_t{bytes[i]} << (8 * i);
    return result;
}

inline void unpack(const fs::path &package, const fs::path &root, const std::string &digest) {
    std::ifstream archive(package, std::ios::binary);
    std::array<char, 8> magic{};
    readExact(archive, magic.data(), magic.size());
    require(std::string_view(magic.data(), magic.size()) == "FBWXHR01" && digestText(digest), "invalid runtime archive header");
    const auto count = readNumber<4>(archive), groups = readNumber<4>(archive);
    require(count && count <= maxFiles && groups && groups <= count, "runtime archive count out of range");
    if (!CreateDirectoryW(root.c_str(), nullptr)) throw std::runtime_error("cannot create a private runtime staging directory");
    std::ofstream inventory(root / inventoryName, std::ios::binary);
    inventory.exceptions(std::ios::failbit | std::ios::badbit);
    inventory << "FBWXHR01 " << digest << '\n';
    std::set<std::wstring> seen;
    Directories directories(root, true);
    std::array<char, 65536> buffer{};
    std::uint64_t expanded = 0, written = 0;
    for (std::uint64_t group = 0; group < groups; ++group) {
        const auto members = readNumber<4>(archive), bytes = readNumber<8>(archive);
        require(members && members <= count - written && bytes <= (maxBytes - expanded) / members, "runtime expansion exceeds limits");
        std::vector<fs::path> files;
        for (std::uint64_t member = 0; member < members; ++member) {
            const auto length = readNumber<2>(archive);
            require(length && length <= 1024, "invalid runtime filename length");
            std::string name(static_cast<std::size_t>(length), '\0');
            readExact(archive, name.data(), name.size());
            const auto relative = relativePath(name);
            require(seen.insert(UpdaterSafety::folded(relative.native())).second, "duplicate runtime file");
            directories.check(relative.parent_path());
            const auto file = root / relative;
            require(attributes(file) == INVALID_FILE_ATTRIBUTES, "runtime archive file already exists");
            files.push_back(file);
            inventory << name << '\n';
        }
        {
            std::ofstream first(files.front(), std::ios::binary);
            first.exceptions(std::ios::failbit | std::ios::badbit);
            for (auto remaining = bytes; remaining;) {
                const auto part = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, buffer.size()));
                readExact(archive, buffer.data(), part);
                first.write(buffer.data(), static_cast<std::streamsize>(part));
                remaining -= part;
            }
            first.close();
        }
        for (std::size_t member = 1; member < files.size(); ++member)
            require(CopyFileW(files.front().c_str(), files[member].c_str(), TRUE) != 0, "cannot copy runtime file");
        written += members;
        expanded += members * bytes;
    }
    inventory.close();
    require(count == written && archive.peek() == std::char_traits<char>::eof() && !archive.bad(), "extra or missing runtime archive data");
    require(seen.contains(L"node.exe") && seen.contains(L"node_modules\\@deepseek-ai\\dsh\\lib\\bin.js") &&
        seen.contains(L"node_modules\\@deepseek-ai\\dsh-mcp-client\\package.json"), "runtime entrypoint is missing");
}

class Installation {
public:
    Installation(const std::wstring &root, const std::wstring &package, const std::string &digest) {
        const auto parent = longPath(root) / L"runtime";
        const auto flags = attributes(parent);
        if (flags == INVALID_FILE_ATTRIBUTES)
            require(CreateDirectoryW(parent.c_str(), nullptr) != 0, "cannot create runtime parent");
        else require(flags & FILE_ATTRIBUTE_DIRECTORY, "runtime parent must be a directory");
        const auto suffix = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        active_ = parent / L"harness";
        staged_ = parent / (L".fbwx-staged-" + suffix);
        backup_ = parent / (L".fbwx-backup-" + suffix);
        require(attributes(staged_) == INVALID_FILE_ATTRIBUTES && attributes(backup_) == INVALID_FILE_ATTRIBUTES, "runtime stage exists");
        unpack(longPath(package), staged_, digest);
    }

    void activate() {
        const auto flags = attributes(active_);
        if (flags != INVALID_FILE_ATTRIBUTES) {
            require(flags & FILE_ATTRIBUTE_DIRECTORY, "existing runtime is not a directory");
            fs::rename(active_, backup_);
            backedUp_ = true;
        }
        fs::rename(staged_, active_);
        activated_ = true;
    }

    void rollback() {
        if (activated_) fs::rename(active_, staged_);
        if (backedUp_) fs::rename(backup_, active_);
    }

    void finish() const {
        if (backedUp_) {
            try { removeOwned(backup_); } catch (...) {} // Retain an unknown or occupied prior runtime.
        }
    }

private:
    fs::path active_, staged_, backup_;
    bool backedUp_ = false, activated_ = false;
};
} // namespace InstallerRuntime
