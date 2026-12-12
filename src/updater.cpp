#include "updater.h"
#include "update-public-key.h"
#include "updater-safety.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cmath>

namespace {
constexpr qint64 maximumPackage = 250LL * 1024 * 1024;
constexpr qint64 maximumPart = 20LL * 1024 * 1024;
void requireUpdate(bool valid, const QString &message) {
    if (!valid) throw Failure(message);
}
QVector<int> versionParts(const QString &version) {
    std::array<unsigned, 4> parsed{};
    requireUpdate(UpdaterSafety::version(version.toStdWString(), parsed), "更新版本格式无效");
    QVector<int> parts;
    for (const auto &part : version.split('.')) parts.append(part.toInt());
    return parts;
}
QByteArray decodeUpdate(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    requireUpdate(!text.isEmpty() && text.size() <= 64000, "更新签名封装无效");
    const auto decoded = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
    requireUpdate(bool(decoded) && decoded.decoded.toBase64() == text, "更新签名封装无效");
    return decoded.decoded;
}
bool hexDigest(const QJsonValue &value) {
    return value.isString() && QRegularExpression("^[a-f0-9]{64}$").match(value.toString()).hasMatch();
}
qint64 byteCount(const QJsonValue &value, qint64 maximum) {
    const auto number = value.toDouble(-1);
    requireUpdate(value.isDouble() && number >= 1 && number <= maximum && std::floor(number) == number,
        "更新文件大小无效");
    return qint64(number);
}
QString updateCache() {
    const auto local = qEnvironmentVariable("LOCALAPPDATA");
    requireUpdate(!local.isEmpty() && QDir::isAbsolutePath(local), "无法确定本机更新目录");
    return QDir(local).absoluteFilePath("FBW-X/Updates");
}
QString journalPath(const QString &cache) {
    const auto root = QDir::cleanPath(QCoreApplication::applicationDirPath()).toCaseFolded().toUtf8();
    const auto key = QCryptographicHash::hash(root, QCryptographicHash::Sha256).toHex().left(16);
    return QDir(cache).filePath("update-events-" + QString::fromLatin1(key) + ".json");
}
Object readJournal(const QString &path) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > 32768) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
Object updateEvent(const QString &name, int http) {
    return {{"at",nowSeconds()}, {"area","updates"}, {"event",name}, {"status",http}};
}
QNetworkRequest publicRequest(const QUrl &url) {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setRawHeader("Accept", "application/octet-stream, application/json");
    request.setTransferTimeout(30000);
    return request;
}
}

DesktopUpdater::DesktopUpdater(QObject *parent)
    : DesktopUpdater(QUrl(QStringLiteral("https://cdn.jsdelivr.net")), QByteArray::fromHex(UpdatePublicKeyHex),
        updateCache(), QCoreApplication::applicationVersion(), parent) {
    manifestPath_ = QStringLiteral("/gh/inkcool1017-lab/fbw-x-director@updates-v0.14.0/v2/windows-x64.json");
    legacyFallback_ = false;
    requireUpdate(origin_.scheme() == "https" && origin_.userInfo().isEmpty() && !origin_.host().isEmpty(),
        "更新服务地址无效");
}
DesktopUpdater::DesktopUpdater(QUrl origin, QByteArray key, QString cache, QString current, QObject *parent)
    : QObject(parent), origin_(std::move(origin)), publicKey_(std::move(key)),
      cache_(std::move(cache)), current_(std::move(current)) {
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] {
        if (reply_) { timedOut_ = true; reply_->abort(); }
    });
    retryTimer_.setSingleShot(true);
    connect(&retryTimer_, &QTimer::timeout, this, &DesktopUpdater::nextPart);
    automaticTimer_.setInterval(6 * 60 * 60 * 1000);
    connect(&automaticTimer_, &QTimer::timeout, this, &DesktopUpdater::check);
    connect(this, &DesktopUpdater::changed, this, [this] {
        renderDialog();
        if (!installAfterDownload_) return;
        if (state_ == State::Failed || state_ == State::Available) installAfterDownload_ = false;
        if (state_ == State::Ready) {
            QTimer::singleShot(0, this, [this] {
                if (installAfterDownload_ && state_ == State::Ready) {
                    installAfterDownload_ = false;
                    emit restartRequested();
                }
            });
        }
    });
}
DesktopUpdater::~DesktopUpdater() {
    if (reply_) { reply_->disconnect(this); reply_->abort(); }
}
Object DesktopUpdater::validateManifest(const QByteArray &envelope, const QUrl &origin,
                                        const QByteArray &publicKey, const QString &current) {
    requireUpdate(envelope.size() <= 64000, "更新清单过大");
    QJsonParseError parseError;
    const auto outerDocument = QJsonDocument::fromJson(envelope, &parseError);
    requireUpdate(parseError.error == QJsonParseError::NoError && outerDocument.isObject(), "更新清单格式无效");
    const auto outer = outerDocument.object();
    const bool unsignedManifest = outer["schema"] == "fbwx-update/2" && !outer.contains("payload_base64");
    QByteArray payload = unsignedManifest ? envelope : decodeUpdate(outer["payload_base64"]);
    if (!unsignedManifest) {
    auto signature = decodeUpdate(outer["signature_base64"]);
    requireUpdate(payload.size() <= 40000 && signature.size() == 64 && publicKey.size() == 72, "更新签名格式无效");
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    requireUpdate(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0,
        "更新验签初始化失败");
    const auto imported = BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key,
        reinterpret_cast<PUCHAR>(const_cast<char *>(publicKey.constData())), ULONG(publicKey.size()), 0);
    auto digest = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    const auto verified = imported >= 0 ? BCryptVerifySignature(key, nullptr,
        reinterpret_cast<PUCHAR>(digest.data()), ULONG(digest.size()),
        reinterpret_cast<PUCHAR>(signature.data()), ULONG(signature.size()), 0) : NTSTATUS(-1);
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    requireUpdate(imported >= 0 && verified >= 0, "更新清单签名无效");
    }
    const auto document = QJsonDocument::fromJson(payload, &parseError);
    requireUpdate(parseError.error == QJsonParseError::NoError && document.isObject(), "更新内容格式无效");
    const auto value = document.object();
    requireUpdate((unsignedManifest ? value["schema"] == "fbwx-update/2" : value["schema"] == "fbwx-desktop-update/1") &&
        value["product"] == "FBW-X Director" && value["platform"] == "windows-x64" && value["channel"] == "stable" &&
        (unsignedManifest || value["key_id"] == UpdatePublicKeyId), "更新清单与当前客户端不匹配");
    const auto version = versionParts(value["version"].toString());
    const auto minimum = versionParts(value["minimum_version"].toString());
    const auto installed = versionParts(current);
    requireUpdate(minimum <= version, "更新最低版本要求无效");
    requireUpdate(installed >= minimum, "当前版本需要先手动升级，请联系发行方获取安装包");
    requireUpdate(version >= installed, "更新清单版本早于当前客户端");
    const auto publishedText = value["published_at"].toString();
    const auto published = QDateTime::fromString(publishedText, Qt::ISODate);
    requireUpdate(QRegularExpression("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}(?:\\.\\d{1,3})?Z$")
        .match(publishedText).hasMatch() && published.isValid() &&
        published.toUTC() <= QDateTime::currentDateTimeUtc().addSecs(300), "更新发布时间无效");
    requireUpdate(value["notes"].isArray() && value["notes"].toArray().size() <= 20, "更新说明无效");
    for (const auto &note : value["notes"].toArray())
        requireUpdate(note.isString() && note.toString().size() <= 2000, "更新说明无效");
    const auto expected = byteCount(value["bytes"], maximumPackage);
    requireUpdate(hexDigest(value["sha256"]) && value["parts"].isArray(), "更新文件校验信息无效");
    const auto parts = value["parts"].toArray();
    requireUpdate(!parts.isEmpty() && parts.size() <= 16, "更新分块数量无效");
    qint64 total = 0;
    QString packageStem;
    for (int index = 0; index < parts.size(); ++index) {
        const auto part = parts[index].toObject();
        const auto rawUrl = part["url"].toString();
        const QUrl url(rawUrl, QUrl::StrictMode);
        const auto path = url.path(QUrl::FullyEncoded);
        const auto match = QRegularExpression("^(/[A-Za-z0-9_./-]*)?(FBW-X-Director-[A-Za-z0-9_.-]*-Setup\\.exe)(?:\\.part(0[1-9]|1[0-6]))?$").match(path);
        const auto partNumber = match.captured(3);
        requireUpdate(url.isValid() && url.scheme() == origin.scheme() && url.host() == origin.host() &&
            url.port(-1) == origin.port(-1) && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment() &&
            !rawUrl.contains('%') && !path.contains("..") && match.hasMatch() &&
            (partNumber.isEmpty() ? index == 0 : partNumber.toInt() == index + 1),
            "更新下载地址无效");
        if (index == 0) packageStem = match.captured(2);
        requireUpdate(packageStem == match.captured(2) && hexDigest(part["sha256"]), "更新分块校验信息无效");
        total += byteCount(part["bytes"], maximumPart);
        requireUpdate(total <= maximumPackage, "更新文件超过大小限制");
    }
    requireUpdate(total == expected, "更新分块大小与安装包不一致");
    return value;
}
void DesktopUpdater::check() {
    if (state_ == State::Checking || state_ == State::Downloading || state_ == State::Ready) return;
    manifest_ = {};
    installer_.clear();
    error_.clear();
    envelope_.clear();
    manifestFallback_ = false;
    state_ = State::Checking;
    emit changed();
    request(origin_.resolved(QUrl(manifestPath_)), false);
}
void DesktopUpdater::request(const QUrl &url, bool packagePart) {
    cancelled_ = false;
    timedOut_ = false;
    operationError_.clear();
    try { Access::checkTestNetwork(url); }
    catch (const Failure &) { fail("暂时无法连接更新服务"); return; }
    Access::recordTestNetworkFactory(url);
    auto request = publicRequest(url);
    if (packagePart) {
        const auto part = manifest_.value("parts").toArray().at(part_).toObject();
        const qint64 start = partData_.size();
        rangeEnd_ = qMin(start + rangeSize_, part.value("bytes").toInteger()) - 1;
        request.setRawHeader("Range", "bytes=" + QByteArray::number(start) + "-" + QByteArray::number(rangeEnd_));
        rangeData_.clear();
    }
    reply_ = network_.get(request);
    reply_->setProperty("packagePart", packagePart);
    reply_->setReadBufferSize(512 * 1024);
    connect(reply_, &QNetworkReply::readyRead, this, &DesktopUpdater::consume);
    connect(reply_, &QNetworkReply::finished, this, &DesktopUpdater::finished);
    deadline_.start(packagePart ? qMax(timeoutMs_, 180000) : timeoutMs_);
}
void DesktopUpdater::consume() {
    if (!reply_ || !operationError_.isEmpty() || !reply_->isReadable()) return;
    const bool packagePart = reply_->property("packagePart").toBool();
    auto &buffer = packagePart ? rangeData_ : envelope_;
    const auto bytes = reply_->readAll();
    const auto limit = packagePart ? manifest_.value("parts").toArray().at(part_).toObject().value("bytes").toInteger() : 64000;
    if (buffer.size() + bytes.size() > limit) {
        operationError_ = packagePart ? "更新下载大小与签名清单不一致" : "更新清单过大";
        if (!reply_->isFinished()) reply_->abort();
        return;
    }
    buffer += bytes;
    if (packagePart) emit changed();
}
void DesktopUpdater::finished() {
    if (!reply_) return;
    consume();
    if (!reply_) return;
    auto reply = reply_;
    reply_ = nullptr;
    deadline_.stop();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool packagePart = reply->property("packagePart").toBool();
    const auto networkError = reply->error();
    const auto encoding = reply->rawHeader("Content-Encoding").toLower();
    const auto contentRange = reply->rawHeader("Content-Range");
    const auto contentLength = reply->header(QNetworkRequest::ContentLengthHeader);
    reply->deleteLater();
    if (cancelled_) { cancelDownload(); return; }
    QString failureStage = packagePart ? "download_failed" : "check_failed";
    try {
        requireUpdate(operationError_.isEmpty(), operationError_);
        if (!packagePart) {
            if (status == 404 && !manifestFallback_ && legacyFallback_) {
                manifestFallback_ = true;
                request(origin_.resolved(QUrl("/api/desktop/updates/windows-x64")), false);
                return;
            }
            requireUpdate(status == 200 && networkError == QNetworkReply::NoError && !timedOut_ &&
                (encoding.isEmpty() || encoding == "identity"), "暂时无法检查更新，请稍后重试");
            failureStage = "manifest_invalid";
            manifest_ = validateManifest(envelope_, origin_, publicKey_, current_);
            if (manifest_.value("version").toString() == current_) {
                manifest_ = {};
                state_ = State::Idle;
            } else {
                state_ = State::Available;
                emit updateAvailable(manifest_.value("version").toString());
            }
            checked_ = true;
            emit changed();
            return;
        }
        const auto part = manifest_.value("parts").toArray().at(part_).toObject();
        const auto partSize = part.value("bytes").toInteger();
        const qint64 start = partData_.size();
        const auto expectedRange = "bytes " + QByteArray::number(start) + "-" + QByteArray::number(rangeEnd_) + "/" + QByteArray::number(partSize);
        const bool partial = status == 206;
        const bool successStatus = partial || status == 200;
        const qint64 expectedSize = partial ? rangeEnd_ - start + 1 : partSize;
        const bool shortBody = successStatus && rangeData_.size() < expectedSize;
        const bool transient = timedOut_ || status == 408 || status == 425 || status == 429 || status >= 500 ||
            ((successStatus || status == 0) && (networkError != QNetworkReply::NoError || shortBody));
        if (transient && retries_ < 3) {
            ++retries_;
            appendEvent("range_retry", status, int(networkError));
            rangeData_.clear();
            retryTimer_.start(retryDelayMs_ * (1 << (retries_ - 1)));
            emit changed();
            return;
        }
        requireUpdate(successStatus && !timedOut_ && networkError == QNetworkReply::NoError, "下载连接未完成。可继续下载已核验的部分。");
        failureStage = "range_invalid";
        requireUpdate(encoding.isEmpty() || encoding == "identity", "下载响应的编码与签名文件不符");
        requireUpdate(!partial || contentRange == expectedRange, "下载响应的字节范围与请求不符");
        requireUpdate(rangeData_.size() == expectedSize && (!contentLength.isValid() || contentLength.toLongLong() == expectedSize),
            "更新分块长度与签名清单不符");
        if (partial) partData_ += rangeData_;
        else partData_.swap(rangeData_); // A server may ignore Range and send the complete signed part.
        rangeData_.clear();
        retries_ = 0;
        if (partData_.size() == partSize) {
            if (QCryptographicHash::hash(partData_, QCryptographicHash::Sha256).toHex() != part.value("sha256").toString().toLatin1()) {
                if (integrityRetries_++ == 0) {
                    appendEvent("part_hash_retry", status);
                    partData_.clear();
                    nextPart();
                    return;
                }
                failureStage = "part_hash_failed";
                throw Failure("更新分块校验失败，可从已核验的位置重试");
            }
            failureStage = "cache_write_failed";
            requireUpdate(output_ && output_->write(partData_) == partSize && output_->flush(), "无法保存更新文件，请检查磁盘剩余空间");
            completeHash_.addData(partData_);
            received_ += partSize;
            partData_.clear();
            integrityRetries_ = 0;
            ++part_;
        }
        nextPart();
    } catch (const Failure &failure) {
        appendEvent(failureStage, status, int(networkError));
        fail(QString::fromUtf8(failure.what()));
    }
}
void DesktopUpdater::restoreVerifiedParts() {
    const auto parts = manifest_.value("parts").toArray();
    for (const auto &entry : parts) {
        const auto part = entry.toObject();
        const auto size = part.value("bytes").toInteger();
        if (output_->size() - received_ < size) break;
        const auto bytes = output_->read(size);
        if (bytes.size() != size || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != part.value("sha256").toString().toLatin1()) break;
        completeHash_.addData(bytes);
        received_ += size;
        ++part_;
    }
    requireUpdate((output_->size() == received_ || output_->resize(received_)) && output_->seek(received_), "无法恢复更新下载文件");
}
void DesktopUpdater::download() {
    if (manifest_.isEmpty() || (state_ != State::Available && state_ != State::Failed)) return;
    try {
        requireUpdate(QDir::isAbsolutePath(cache_) && !QFileInfo(cache_).isSymLink() && QDir().mkpath(cache_), "无法创建更新目录");
        const auto name = QString("FBW-X-Director-%1-Windows-x64-Setup.exe").arg(manifest_.value("version").toString());
        installer_ = QDir(cache_).absoluteFilePath(name);
        requireUpdate(!QFileInfo(installer_).isSymLink(), "更新缓存文件路径无效");
        downloadLock_ = std::make_unique<QLockFile>(QDir(cache_).absoluteFilePath("download.lock"));
        requireUpdate(downloadLock_->tryLock(), "另一个导演台窗口正在更新，请在该窗口查看进度");
        error_.clear();
        received_ = 0;
        part_ = 0;
        retries_ = 0;
        integrityRetries_ = 0;
        partData_.clear();
        rangeData_.clear();
        completeHash_.reset();
        if (cachedInstallerMatches()) {
            received_ = manifest_.value("bytes").toInteger();
            state_ = State::Ready;
            downloadLock_.reset();
            appendEvent("cached_ready");
            emit changed();
            return;
        }
        const auto partial = QDir(cache_).absoluteFilePath("download.partial");
        requireUpdate(!QFileInfo(partial).isSymLink(), "更新暂存路径无效");
        output_ = std::make_unique<QFile>(partial);
        requireUpdate(output_->open(QIODevice::ReadWrite), "无法打开更新暂存文件");
        restoreVerifiedParts();
        state_ = State::Downloading;
        appendEvent(received_ ? "resumed" : "download_start");
        emit changed();
        nextPart();
    } catch (const Failure &failure) { appendEvent("prepare_failed"); fail(QString::fromUtf8(failure.what())); }
}
void DesktopUpdater::nextPart() {
    if (state_ != State::Downloading || reply_) return;
    const auto parts = manifest_.value("parts").toArray();
    if (part_ < parts.size()) {
        request(QUrl(parts.at(part_).toObject().value("url").toString()), true);
        return;
    }
    if (received_ != manifest_.value("bytes").toInteger() || completeHash_.result().toHex() != manifest_.value("sha256").toString().toLatin1()) {
        appendEvent("package_hash_failed");
        fail("更新安装包完整校验失败");
        return;
    }
    const auto partial = QDir::toNativeSeparators(output_->fileName()).toStdWString();
    output_.reset();
    const auto target = QDir::toNativeSeparators(installer_).toStdWString();
    if (!MoveFileExW(partial.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        appendEvent("commit_failed", 0, int(GetLastError()));
        fail("安装包已核验，保存失败。请检查文件占用或目录权限后继续。");
        return;
    }
    downloadLock_.reset();
    state_ = State::Ready;
    appendEvent("ready");
    emit changed();
}
void DesktopUpdater::cancelDownload() {
    retryTimer_.stop();
    output_.reset();
    downloadLock_.reset();
    appendEvent("cancelled");
    partData_.clear();
    rangeData_.clear();
    error_ = "已暂停下载，可稍后从已校验的分块继续";
    state_ = manifest_.isEmpty() ? State::Idle : State::Available;
    emit changed();
}
void DesktopUpdater::cancel() {
    if (reply_) { cancelled_ = true; reply_->abort(); }
    else if (state_ == State::Downloading) cancelDownload();
}
void DesktopUpdater::fail(const QString &message) {
    retryTimer_.stop();
    output_.reset();
    downloadLock_.reset();
    rangeData_.clear();
    partData_.clear();
    installer_.clear();
    error_ = message;
    state_ = State::Failed;
    deadline_.stop();
    emit changed();
}
void DesktopUpdater::appendEvent(const QString &step, int http, int networkError, const QString &applyDirectory) {
    if (QFileInfo(cache_).isSymLink() || !QDir().mkpath(cache_)) return;
    const auto path = journalPath(cache_);
    QLockFile lock(path + ".lock");
    if (QFileInfo(path).isSymLink() || !lock.tryLock()) return;
    auto journal = readJournal(path);
    auto events = journal.value("events").toArray();
    const auto target = manifest_.value("version").toString("unknown");
    const auto entry = QString("%1.from.%2.to.%3.part.%4.bytes.%5.attempt.%6.error.%7")
        .arg(step, current_, target).arg(qMin(part_ + 1, int(manifest_.value("parts").toArray().size())))
        .arg(received_ + partData_.size()).arg(retries_ + 1).arg(networkError);
    events.append(updateEvent(entry, http));
    while (events.size() > 24) events.removeFirst();
    journal["events"] = events;
    if (!applyDirectory.isEmpty()) journal["apply"] = applyDirectory;
    QSaveFile file(path);
    const auto data = json(journal);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}
Array DesktopUpdater::diagnosticEvents() const {
    const auto journal = readJournal(journalPath(cache_));
    Array events;
    static const QRegularExpression valid(R"(^[a-z_]{1,24}\.from\.[0-9.]{1,22}\.to\.(?:unknown|[0-9.]{1,22})\.part\.\d{1,2}\.bytes\.\d{1,10}\.attempt\.\d{1,2}\.error\.\d{1,10}$)");
    for (const auto entry : journal.value("events").toArray()) {
        const auto item = entry.toObject();
        const auto event = item.value("event").toString();
        const auto at = item.value("at").toDouble(-1);
        const auto status = item.value("status").toInt(-1);
        if (events.size() < 24 && at >= 0 && at <= 1.e11 && status >= 0 && status <= 599 && valid.match(event).hasMatch())
            events.append(Object{{"at",at},{"area","updates"},{"event",event},{"status",status}});
    }
    const auto apply = journal.value("apply").toString();
    if (QRegularExpression("^apply-[a-f0-9]{8}(-[a-f0-9]{4}){3}-[a-f0-9]{12}$").match(apply).hasMatch()) {
        QFile result(QDir(cache_).filePath(apply + "/install-result.txt"));
        if (!QFileInfo(result).isSymLink() && result.open(QIODevice::ReadOnly) && result.size() <= 3) {
            bool ok = false;
            const auto code = result.readAll().toUInt(&ok);
            if (ok && code <= 255) {
                auto receipt = updateEvent(QString("install_exit_%1").arg(code), 0);
                receipt["at"] = double(QFileInfo(result).lastModified().toSecsSinceEpoch());
                events.append(receipt);
            }
        }
    }
    events.append(updateEvent("running_version_" + current_, 0));
    return events;
}
void DesktopUpdater::recordInstallHandoff(const QString &helper, bool started) {
    appendEvent(started ? "installer_started" : "installer_start_failed", 0, 0, QFileInfo(helper).dir().dirName());
}
bool DesktopUpdater::cachedInstallerMatches() const {
    if (manifest_.isEmpty() || installer_.isEmpty() || QFileInfo(installer_).isSymLink()) return false;
    QFile file(installer_);
    if (file.size() != manifest_.value("bytes").toInteger() || !file.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) && hash.result().toHex() == manifest_.value("sha256").toString().toLatin1();
}
bool DesktopUpdater::verifyInstaller() const {
    return state_ == State::Ready && cachedInstallerMatches();
}
QString DesktopUpdater::stageHelper(const QString &source) const {
    requireUpdate(state_ == State::Ready && QFileInfo(source).isFile() && !QFileInfo(source).isSymLink() &&
        QFileInfo(source).size() > 0 && QFileInfo(source).size() <= 4 * 1024 * 1024, "更新助手尚未完整安装，请重新下载安装包");
    const auto directory = QDir(cache_).absoluteFilePath("apply-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    requireUpdate(QDir().mkpath(directory), "无法创建更新助手目录");
    const auto destination = QDir(directory).absoluteFilePath("FBX-Updater.exe");
    requireUpdate(QFile::copy(source, destination), "无法准备更新助手");
    const auto original = readBytes(source), copied = readBytes(destination);
    requireUpdate(QCryptographicHash::hash(original, QCryptographicHash::Sha256) ==
        QCryptographicHash::hash(copied, QCryptographicHash::Sha256), "更新助手复制校验失败");
    return destination;
}
bool DesktopUpdater::canRestart(const Array &jobs, bool localWork) {
    if (localWork) return false;
    return std::none_of(jobs.begin(), jobs.end(), [](const QJsonValue &value) {
        const auto status = value.toObject()["status"].toString();
        return status == "queued" || status == "running";
    });
}
void DesktopUpdater::startAutomaticChecks(bool enabled) {
    automatic_ = enabled;
    if (enabled) {
        automaticTimer_.start();
        QTimer::singleShot(12000, this, [this] { if (automatic_) check(); });
    } else automaticTimer_.stop();
}
void DesktopUpdater::setWaitingForWork(bool waiting) {
    waitingForWork_ = waiting;
    renderDialog();
}
void DesktopUpdater::showDialog(QWidget *parent) {
    if (!dialog_) {
        dialog_ = new QDialog(parent);
        dialog_->setWindowTitle("客户端更新");
        dialog_->setObjectName("desktopUpdateDialog");
        dialog_->setStyleSheet(R"(
            QDialog#desktopUpdateDialog { background:#f3efe5; color:#2f392b; }
            QDialog#desktopUpdateDialog QLabel { background:transparent; color:#2f392b; }
            QDialog#desktopUpdateDialog QPlainTextEdit { background:transparent; color:#3b4537; border:0; padding:0; selection-background-color:#d6ddca; selection-color:#263124; }
            QDialog#desktopUpdateDialog QPushButton { background:transparent; color:#2f392b; border:0; border-radius:4px; padding:9px 14px; min-height:20px; }
            QDialog#desktopUpdateDialog QPushButton:hover { background:#e4e2d6; }
            QDialog#desktopUpdateDialog QPushButton:pressed { background:#d8ddce; }
            QDialog#desktopUpdateDialog QPushButton:disabled { color:#8b8d80; }
            QDialog#desktopUpdateDialog QPushButton[primary=true] { background:#36422f; color:#faf8f0; }
            QDialog#desktopUpdateDialog QPushButton[primary=true]:hover { background:#4b5941; }
            QDialog#desktopUpdateDialog QCheckBox { color:#47533e; spacing:8px; }
            QDialog#desktopUpdateDialog QProgressBar { background:#dedccd; border:0; border-radius:3px; min-height:6px; max-height:6px; }
            QDialog#desktopUpdateDialog QProgressBar::chunk { background:#56664a; border-radius:3px; }
            QDialog#desktopUpdateDialog QScrollBar:vertical { background:transparent; width:6px; margin:0; }
            QDialog#desktopUpdateDialog QScrollBar::handle:vertical { background:#bbc2ac; border-radius:3px; min-height:24px; }
            QDialog#desktopUpdateDialog QScrollBar::add-line:vertical, QDialog#desktopUpdateDialog QScrollBar::sub-line:vertical { height:0; }
            QDialog#desktopUpdateDialog QScrollBar::add-page:vertical, QDialog#desktopUpdateDialog QScrollBar::sub-page:vertical { background:transparent; }
        )");
        dialog_->setMinimumSize(470, 420);
        dialog_->resize(540, 480);
        auto layout = new QVBoxLayout(dialog_);
        layout->setContentsMargins(28, 42, 28, 24);
        layout->setSpacing(14);
        summary_ = new QLabel(dialog_);
        summary_->setWordWrap(true);
        summary_->setStyleSheet("font-size:20px;font-weight:600;");
        layout->addWidget(summary_);
        message_ = new QLabel(dialog_);
        message_->setWordWrap(true);
        message_->setTextFormat(Qt::PlainText);
        layout->addWidget(message_);
        notes_ = new QPlainTextEdit(dialog_);
        notes_->setReadOnly(true);
        layout->addWidget(notes_, 1);
        progress_ = new QProgressBar(dialog_);
        progress_->setRange(0, 1000);
        progress_->setTextVisible(false);
        layout->addWidget(progress_);
        auto automatic = new QCheckBox("启动时自动检查更新", dialog_);
        automatic->setChecked(automatic_);
        connect(automatic, &QCheckBox::toggled, this, [this](bool enabled) {
            startAutomaticChecks(enabled);
            emit automaticChecksChanged(enabled);
        });
        layout->addWidget(automatic);
        auto actions = new QHBoxLayout;
        checkButton_ = new QPushButton("检查更新", dialog_);
        downloadButton_ = new QPushButton("下载并更新", dialog_);
        downloadButton_->setProperty("primary", true);
        cancelButton_ = new QPushButton("取消下载", dialog_);
        installButton_ = new QPushButton("重启并更新", dialog_);
        websiteButton_ = new QPushButton("官网下载", dialog_);
        auto later = new QPushButton("稍后", dialog_);
        installButton_->setProperty("primary", true);
        actions->addWidget(checkButton_);
        actions->addWidget(downloadButton_);
        actions->addWidget(cancelButton_);
        actions->addWidget(websiteButton_);
        actions->addStretch();
        actions->addWidget(later);
        actions->addWidget(installButton_);
        layout->addLayout(actions);
        connect(checkButton_, &QPushButton::clicked, this, &DesktopUpdater::check);
        connect(downloadButton_, &QPushButton::clicked, this, [this] {
            installAfterDownload_ = true;
            download();
        });
        connect(cancelButton_, &QPushButton::clicked, this, &DesktopUpdater::cancel);
        connect(websiteButton_, &QPushButton::clicked, this, [this] {
            QDesktopServices::openUrl(origin_.resolved(QUrl("/updates/install.html")));
        });
        connect(installButton_, &QPushButton::clicked, this, [this] {
            installAfterDownload_ = false;
            if (waitingForWork_) emit deferredRestartCancelled();
            else emit restartRequested();
        });
        auto postpone = [this] {
            installAfterDownload_ = false;
            if (waitingForWork_) emit deferredRestartCancelled();
            renderDialog();
        };
        connect(later, &QPushButton::clicked, this, [this, postpone] { postpone(); dialog_->hide(); });
        connect(dialog_, &QDialog::rejected, this, postpone);
    }
    renderDialog();
    dialog_->show();
    dialog_->raise();
    dialog_->activateWindow();
}
void DesktopUpdater::renderDialog() {
    if (!dialog_) return;
    const bool downloading = state_ == State::Downloading, checking = state_ == State::Checking;
    const auto wholePart = reply_ && reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
    const auto progressBytes = received_ + (wholePart ? qMax(partData_.size(), rangeData_.size()) : partData_.size() + rangeData_.size());
    summary_->setText(manifest_.isEmpty() ? "当前版本 " + current_ : "当前 " + current_ + "  →  " + manifest_.value("version").toString());
    QString text;
    if (!error_.isEmpty()) text = error_;
    else if (checking) text = "正在核对发行方签名…";
    else if (retryTimer_.isActive()) text = QString("下载连接中断，正在自动重试（%1/3）。已校验的分块已保存。").arg(retries_);
    else if (downloading) {
        text = QString("正在下载 %1 / %2 MiB。").arg(progressBytes / 1048576., 0, 'f', 1).arg(manifest_.value("bytes").toInteger() / 1048576., 0, 'f', 1);
        text += installAfterDownload_ ? "校验完成且任务结束后将重启安装。点「稍后」可保留下载并推迟安装。" : "下载期间可继续制作。";
    }
    else if (state_ == State::Ready && waitingForWork_) text = "更新已准备好，当前任务结束后会自动重启安装。";
    else if (state_ == State::Ready) text = "更新已下载并通过校验，可以重启安装。";
    else if (state_ == State::Available) text = "点击「下载并更新」后，导演台会在下载校验通过且任务结束时重启安装。";
    else text = checked_ ? "已完成更新检查，当前版本与发行方清单一致。" : "可检查发行方提供的最新版本。";
    message_->setText(text);
    QStringList notes;
    for (const auto &note : manifest_.value("notes").toArray()) notes.append(note.toString());
    const auto releaseNotes = notes.join("\n\n");
    if (notes_->toPlainText() != releaseNotes) notes_->setPlainText(releaseNotes);
    notes_->setVisible(!notes.isEmpty());
    progress_->setVisible(downloading || state_ == State::Ready);
    progress_->setValue(state_ == State::Ready ? 1000 : int(qMin<qint64>(1000, progressBytes * 1000 / qMax<qint64>(1, manifest_.value("bytes").toInteger()))));
    checkButton_->setVisible(state_ != State::Ready);
    checkButton_->setEnabled(!downloading && !checking);
    downloadButton_->setVisible(!manifest_.isEmpty() && (state_ == State::Available || state_ == State::Failed));
    cancelButton_->setVisible(downloading);
    websiteButton_->setVisible(state_ == State::Failed && origin_.scheme() == "https");
    installButton_->setVisible(state_ == State::Ready);
    installButton_->setText(waitingForWork_ ? "取消自动重启" : "重启并更新");
}










