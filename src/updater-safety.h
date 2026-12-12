#pragma once
#include <array>
#include <algorithm>
#include <string>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <stdexcept>
#include <vector>
#include <cwctype>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace UpdaterSafety {
namespace fs = std::filesystem;
inline std::wstring folded(std::wstring value) { for (auto &c : value) c = wchar_t(std::towlower(c)); return value; }
inline bool sameImage(const std::wstring &actual, const std::wstring &expected) {
    // Callers supply already resolved, pinned absolute Windows image paths.
    return !actual.empty() && !expected.empty() && folded(actual) == folded(expected);
}
inline bool payloadPath(const std::wstring &path) {
    if (path.empty() || path.size() > 220 || path.front() == L'\\' || path.front() == L'/') return false;
    std::wstring component;
    const auto allowed = [](const std::wstring &part) {
        const auto p = folded(part), stem = p.substr(0, p.find(L'.'));
        if (p.empty() || p == L"." || p == L".." || p.back() == L'.' || p.back() == L' ') return false;
        if (p == L"user-data" || p == L"userdata" || p == L"projects" || p == L"media" || p == L"data-location.txt" ||
            p == L"data" || p == L".fbwx-update" || p == L"uninstall.exe" || p == L"installer-state.ini") return false;
        if (stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul" || stem == L"clock$" ||
            (stem.size() == 4 && stem[3] >= L'1' && stem[3] <= L'9' && (stem.substr(0, 3) == L"com" || stem.substr(0, 3) == L"lpt"))) return false;
        const auto dot = p.rfind(L'.'); const auto ext = dot == std::wstring::npos ? L"" : p.substr(dot);
        return ext != L".db" && ext != L".sqlite" && ext != L".sqlite3" && ext != L".db-wal" && ext != L".db-shm";
    };
    for (const auto c : path) {
        if (c == L'\\' || c == L'/') { if (!allowed(component)) return false; component.clear(); }
        else { if (c < 32 || c > 126 || std::wstring(L"\"<>|?*:").find(c) != std::wstring::npos) return false; component += c; }
    }
    return allowed(component);
}
inline bool contained(const fs::path &child, const fs::path &parent) {
    const auto a = folded(fs::absolute(child).lexically_normal().generic_wstring()), b = folded(fs::absolute(parent).lexically_normal().generic_wstring());
    return a == b || (a.size() > b.size() && a.compare(0, b.size(), b) == 0 && a[b.size()] == L'/');
}
inline void ordinaryPath(const fs::path &path) {
    fs::path current;
    for (const auto &part : fs::absolute(path)) {
        current /= part;
        const auto status = fs::symlink_status(current);
        if (fs::is_symlink(status)) throw std::runtime_error("payload path is a link");
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) throw std::runtime_error("payload path is a reparse point");
#endif
    }
}
inline bool identicalFiles(const fs::path &first, const fs::path &second) {
    if (!fs::is_regular_file(first) || !fs::is_regular_file(second) || fs::file_size(first) != fs::file_size(second)) return false;
    std::ifstream a(first, std::ios::binary), b(second, std::ios::binary);
    if (!a || !b) return false;
    std::array<char, 65536> x{}, y{};
    while (a && b) { a.read(x.data(), x.size()); b.read(y.data(), y.size());
        if (a.gcount() != b.gcount() || !std::equal(x.begin(), x.begin() + a.gcount(), y.begin())) return false; }
    return a.eof() && b.eof();
}
struct TransactionResult { bool committed = false, rollbackComplete = true; std::string error; };
// Caller verifies staged file hashes/lengths first. Evidence is never removed, even after success.
// This is failure rollback, not a claim of cross-file power-loss atomicity.
inline TransactionResult applyPayload(const fs::path &stage, const fs::path &install, const fs::path &evidence,
                                     const std::vector<std::wstring> &files,
                                     const std::function<void(std::size_t)> &afterWrite = {}) {
    TransactionResult result; struct Entry { fs::path relative; bool existed = false, unchanged = false; }; std::vector<Entry> entries;
    std::size_t touched = 0; std::ofstream journal;
    try {
        ordinaryPath(stage); ordinaryPath(install); ordinaryPath(evidence);
        if (contained(stage, install) || contained(install, stage) || contained(evidence, install) || contained(evidence, stage) ||
            contained(stage, evidence) || contained(install, evidence)) throw std::runtime_error("transaction roots overlap");
        if (files.empty() || fs::exists(evidence)) throw std::runtime_error("empty payload or reused transaction evidence");
        std::set<std::wstring> seen;
        for (const auto &file : files) {
            auto canonical = folded(file); for (auto &c : canonical) if (c == L'/') c = L'\\';
            if (!payloadPath(file) || !seen.insert(canonical).second) throw std::runtime_error("unsafe or duplicate payload path");
            const fs::path relative(file); ordinaryPath(stage / relative); ordinaryPath(install / relative);
            if (!fs::is_regular_file(stage / relative) || (fs::exists(install / relative) && !fs::is_regular_file(install / relative)))
                throw std::runtime_error("payload source/target is not an ordinary file");
            if (fs::hard_link_count(stage / relative) != 1 || (fs::exists(install / relative) && fs::hard_link_count(install / relative) != 1))
                throw std::runtime_error("payload hard links are not allowed");
            entries.push_back({relative, fs::exists(install / relative), identicalFiles(stage / relative, install / relative)});
        }
        fs::create_directories(evidence / L"backup");
        journal.open(evidence / L"journal.txt", std::ios::out | std::ios::app); journal.exceptions(std::ios::badbit | std::ios::failbit);
        journal << "PREPARED (not power-loss atomic)\n" << std::flush;
        for (const auto &entry : entries) if (entry.existed && !entry.unchanged) {
            ordinaryPath(evidence / L"backup" / entry.relative); ordinaryPath(install / entry.relative);
            fs::create_directories((evidence / L"backup" / entry.relative).parent_path());
            fs::copy_file(install / entry.relative, evidence / L"backup" / entry.relative);
        }
        for (const auto &entry : entries) {
            if (entry.unchanged) { journal << "SKIP_IDENTICAL " << entry.relative.generic_string() << "\n" << std::flush;
                ++touched; if (afterWrite) afterWrite(touched); continue; }
            ordinaryPath(install / entry.relative); fs::create_directories((install / entry.relative).parent_path());
            journal << "WRITING " << entry.relative.generic_string() << "\n" << std::flush;
            ++touched; // failed copy may have partially changed a file; include it in rollback.
            fs::copy_file(stage / entry.relative, install / entry.relative, fs::copy_options::overwrite_existing);
            if (afterWrite) afterWrite(touched);
        }
        journal << "COMMITTED\n" << std::flush; result.committed = true;
    } catch (const std::exception &error) {
        result.error = error.what();
        while (touched) {
            const auto &entry = entries[--touched];
            if (entry.unchanged) continue;
            try {
                ordinaryPath(install / entry.relative);
                if (entry.existed) { ordinaryPath(evidence / L"backup" / entry.relative); fs::copy_file(evidence / L"backup" / entry.relative, install / entry.relative, fs::copy_options::overwrite_existing); }
                else fs::remove(install / entry.relative); // only this exact newly introduced payload file
            } catch (...) { result.rollbackComplete = false; }
        }
        if (journal.is_open()) { try { journal << (result.rollbackComplete ? "ROLLED_BACK\n" : "ROLLBACK_INCOMPLETE\n") << result.error << "\n" << std::flush; } catch (...) { result.rollbackComplete = false; } }
    }
    return result;
}
// Stable release versions must fit the Windows numeric VERSIONINFO resource.
inline bool version(const std::wstring &text, std::array<unsigned, 4> &out, bool resource = false) {
    out = {}; unsigned part = 0, digits = 0; bool leadingZero = false;
    for (const auto ch : text) {
        if (ch == L'.') {
            if (!digits || part >= 3) return false;
            ++part; digits = 0; leadingZero = false; continue;
        }
        if (ch < L'0' || ch > L'9' || (leadingZero && digits)) return false;
        leadingZero = digits == 0 && ch == L'0';
        if (++digits > 5) return false;
        out[part] = out[part] * 10 + unsigned(ch - L'0');
        if (out[part] > 65535) return false;
    }
    return digits && (part == 2 || (resource && part == 3 && out[3] == 0));
}
inline bool versionsAgree(const std::wstring &expected, const std::wstring &fileNumeric,
                          const std::wstring &productNumeric, const std::wstring &fileText,
                          const std::wstring &productText) {
    std::array<unsigned, 4> want{}, a{}, b{}, c{}, d{};
    return version(expected, want) && version(fileNumeric, a, true) && version(productNumeric, b, true) &&
        version(fileText, c, true) && version(productText, d, true) && want == a && want == b && want == c && want == d;
}
}
