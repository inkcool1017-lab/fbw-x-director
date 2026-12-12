#include "workspace-permissions.h"
#include <QScopeGuard>
#include <windows.h>

namespace {
void need(bool condition, const QString &message) {
    if (!condition) throw Failure(message);
}

QString settingKey(const QString &project) { return "agent-workspace/" + project; }

QString nativePath(const QString &path) { return QDir::toNativeSeparators(path); }

class FolderLock {
public:
    explicit FolderLock(const QString &path) {
        const auto native = nativePath(path);
        handle_ = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION data{};
        if (handle_ == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle_, &data) ||
            !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
            throw Failure("无法核对所选文件夹，请重新选择实际文件夹");
        }
        identity_ = QString("%1-%2-%3").arg(data.dwVolumeSerialNumber).arg(data.nFileIndexHigh).arg(data.nFileIndexLow);
    }

    ~FolderLock() { CloseHandle(handle_); }
    FolderLock(const FolderLock &) = delete;
    FolderLock &operator=(const FolderLock &) = delete;
    const QString &identity() const { return identity_; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    QString identity_;
};

QString filename(const QString &name) {
    static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f])");
    static const QRegularExpression reserved(R"(\A(?:CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])\s*(?:\.|\z))",
                                              QRegularExpression::CaseInsensitiveOption);
    const auto extension = QFileInfo(name).suffix().toLower();
    need(name.size() <= 120 && name == name.trimmed() && !name.startsWith('.') &&
         !invalid.match(name).hasMatch() && !reserved.match(name).hasMatch() &&
         (extension == "md" || extension == "txt"), "请选择有效的 Markdown 或 TXT 文件名");
    return name;
}

QByteArray hash(const QByteArray &bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(); }

QString existingHash(const QString &path) {
    const auto native = nativePath(path);
    const auto attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        need(GetLastError() == ERROR_FILE_NOT_FOUND, "无法核对目标文件");
        return {};
    }
    need(!(attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)), "目标是链接或文件夹，请改用普通文件名");
    QFile file(path);
    need(file.open(QIODevice::ReadOnly) && file.size() <= 2 * 1024 * 1024, "目标超出可替换的文档范围，请另存新文件");
    const auto bytes = file.readAll();
    need(file.error() == QFileDevice::NoError, "无法核对目标文档");
    return QString::fromLatin1(hash(bytes));
}

Object plan(Store &store, const QString &project, const Object &arguments, const Object &grant, const FolderLock &folder) {
    need(grant["folder_id"].toString() == folder.identity(), "所选文件夹已改变，请重新授权");
    const auto id = arguments["media_id"].toString();
    const auto media = store.medium(id, project);
    need(media["kind"] == "document" && media["workspace_run"].isString(), "请先生成当前项目的文档成果");
    const auto sourceName = filename(media["name"].toString());
    const auto name = arguments.contains("filename") ? filename(arguments["filename"].toString()) : sourceName;
    need(QFileInfo(name).suffix().compare(QFileInfo(sourceName).suffix(), Qt::CaseInsensitive) == 0,
         "保存副本时请保留文档格式");
    const auto target = QDir(grant["directory"].toString()).filePath(name);
    const auto previous = existingHash(target);
    return {{"directory", grant["directory"]}, {"folder_id", grant["folder_id"]}, {"filename", name},
        {"media_id", id}, {"sha256", media["sha256"]}, {"previous_sha256", previous},
        {"reused", !previous.isEmpty() && previous == media["sha256"].toString()},
        {"permission_required", WorkspacePermissions::mode(grant) == "ask" ||
             (!previous.isEmpty() && WorkspacePermissions::mode(grant) == "assisted")}};
}
}

namespace WorkspacePermissions {
QString mode(const Object &settings) {
    const auto value = settings["mode"].toString();
    return value == "ask" || value == "full" ? value : QString("assisted");
}

QString label(const QString &mode) {
    if (mode == "ask") return "逐项批准";
    if (mode == "full") return "工作区完全访问";
    return "帮我批准";
}

Object settings(Store &store, const QString &project) {
    auto grant = store.setting(settingKey(project));
    const auto owner = store.setting("canvas-session").value("account_id");
    if (owner.toString().isEmpty() || grant["account_id"] != owner) return {};
    return grant;
}

void configure(Store &store, const QString &project, const QString &value, const QString &directory) {
    store.get(project);
    const auto owner = store.setting("canvas-session").value("account_id").toString();
    need(!owner.isEmpty(), "请登录后设置项目权限");
    need(value == "ask" || value == "assisted" || value == "full", "请选择有效权限");
    Object grant{{"mode", value}, {"account_id", owner}};
    if (!directory.isEmpty()) {
        const auto path = QFileInfo(directory).canonicalFilePath();
        need(!path.isEmpty() && !QDir(path).isRoot(), "请选择具体的输出文件夹");
        const FolderLock folder(path);
        grant["directory"] = path;
        grant["folder_id"] = folder.identity();
    }
    store.setSetting(settingKey(project), grant);
}

Object prepare(Store &store, const QString &project, const Object &arguments) {
    const auto grant = settings(store, project);
    const auto directory = grant["directory"].toString();
    need(!directory.isEmpty(), "请在权限菜单中选择本项目的输出文件夹");
    const FolderLock folder(directory);
    return plan(store, project, arguments, grant, folder);
}

Object copy(Store &store, const QString &project, const Object &arguments, const Object &prepared) {
    const auto grant = settings(store, project);
    const auto directory = grant["directory"].toString();
    need(!directory.isEmpty(), "输出文件夹授权已撤回");
    const FolderLock folder(directory);
    const auto current = plan(store, project, arguments, grant, folder);
    need(current == prepared, "目标文件或权限已变化，请重新核对后再保存");
    const auto name = current["filename"].toString();
    Object result{{"status", "saved"}, {"filename", name}, {"sha256", current["sha256"]}, {"reused", current["reused"]}};
    if (current["reused"].toBool()) return result;
    const auto bytes = readBytes(store.mediaPath(current["media_id"].toString(), project));
    need(hash(bytes) == current["sha256"].toString().toLatin1(), "工作区原文与文件记录不一致");
    const QDir output(directory);
    QString stagedFile;
    {
        QTemporaryFile temporary(output.filePath(".fbwx-export-XXXXXX.tmp"));
        need(temporary.open() && temporary.write(bytes) == bytes.size() && temporary.flush(), "无法写入输出文件夹");
        stagedFile = temporary.fileName();
        temporary.setAutoRemove(false);
    }
    const auto cleanup = qScopeGuard([&] { QFile::remove(stagedFile); });
    const auto staging = nativePath(stagedFile), target = nativePath(output.filePath(name));
    if (current["previous_sha256"].toString().isEmpty()) {
        need(MoveFileExW(reinterpret_cast<LPCWSTR>(staging.utf16()), reinterpret_cast<LPCWSTR>(target.utf16()),
                         MOVEFILE_WRITE_THROUGH), "未保存副本，目标可能已存在或无法写入");
    } else {
        need(existingHash(output.filePath(name)) == current["previous_sha256"].toString(), "目标文档已改变，请重新核对");
        const auto backupName = "FBW备份-" + QUuid::createUuid().toString(QUuid::Id128) + "." + QFileInfo(name).suffix();
        const auto backup = nativePath(output.filePath(backupName));
        need(ReplaceFileW(reinterpret_cast<LPCWSTR>(target.utf16()), reinterpret_cast<LPCWSTR>(staging.utf16()),
                          reinterpret_cast<LPCWSTR>(backup.utf16()), 0, nullptr, nullptr),
             "未能替换目标文档，请查看文件是否被其他程序占用");
        result["backup_filename"] = backupName;
    }
    return result;
}
}
