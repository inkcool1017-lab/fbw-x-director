#include "updater.h"
#include "update-public-key.h"
#include "updater-safety.h"
#include <windows.h>
#include <bcrypt.h>

namespace {
class UpdateFixtureKey {
  public:
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    QByteArray publicKey;
    UpdateFixtureKey() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptGenerateKeyPair(algorithm, &key, 256, 0) < 0 || BCryptFinalizeKeyPair(key, 0) < 0)
            throw Failure("无法创建更新隔离签名夹具");
        publicKey.resize(72);
        ULONG written = 0;
        if (BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB,
            reinterpret_cast<PUCHAR>(publicKey.data()), ULONG(publicKey.size()), &written, 0) < 0 || written != 72)
            throw Failure("无法读取更新隔离公钥");
    }
    ~UpdateFixtureKey() {
        if (key) BCryptDestroyKey(key);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    QByteArray sign(const Object &value) const {
        const auto payload = json(value);
        auto hash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
        QByteArray signature(64, Qt::Uninitialized);
        ULONG written = 0;
        if (BCryptSignHash(key, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()),
            reinterpret_cast<PUCHAR>(signature.data()), ULONG(signature.size()), &written, 0) < 0 || written != 64)
            throw Failure("更新隔离签名失败");
        return json(Object{{"payload_base64", QString::fromLatin1(payload.toBase64())},
            {"signature_base64", QString::fromLatin1(signature.toBase64())}});
    }
};
void waitUpdateEvents(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
QString hashText(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
}

Array updaterTests(const QString &directory) {
    Array checks;
    auto record = [&](const QString &name, bool passed, Object details = {}) {
        details["name"] = name;
        details["passed"] = passed;
        checks.append(details);
    };
    record("更新目标版本必须明确且严格匹配数值与字符串", UpdaterSafety::versionsAgree(L"0.11.32", L"0.11.32.0", L"0.11.32.0", L"0.11.32", L"0.11.32.0") &&
        !UpdaterSafety::versionsAgree(L"", L"0.11.32.0", L"0.11.32.0", L"0.11.32", L"0.11.32") &&
        !UpdaterSafety::versionsAgree(L"0.11.32", L"0.11.25.0", L"0.11.32.0", L"0.11.32", L"0.11.32") &&
        !UpdaterSafety::versionsAgree(L"0.11.32", L"0.11.32.0", L"0.11.32.0", L"", L"0.11.32") &&
        !UpdaterSafety::versionsAgree(L"0.11.32", L"0.11.32.1", L"0.11.32.0", L"0.11.32", L"0.11.32"));
    std::array<unsigned, 4> version{};
    bool strictVersions = true;
    for (const auto &text : {L"0.11", L"0.11.32-beta", L"0.11.32.0", L"00.11.32", L"0.11.65536", L"0..32", L"0.11.32x"}) strictVersions &= !UpdaterSafety::version(text, version);
    record("助手版本不从安装包文件名推导也不接受缺失或宽松版本", strictVersions);
    record("进程身份策略比较完整已解析路径而非同名exe", UpdaterSafety::sameImage(L"C:\\Apps\\FBW-X Director.exe", L"c:\\apps\\fbw-x director.exe") &&
        !UpdaterSafety::sameImage(L"D:\\Other\\FBW-X Director.exe", L"C:\\Apps\\FBW-X Director.exe") && !UpdaterSafety::sameImage(L"", L"C:\\Apps\\FBW-X Director.exe"));
    bool safeInventory = UpdaterSafety::payloadPath(L"tools\\FBX-Updater.exe");
    for (const auto &path : {L"..\\project.db", L"C:\\x.exe", L"\\\\host\\x", L"tools\\..\\x", L"user-data\\project.json", L"media\\clip.mp4", L"data-location.txt", L"x:ads", L"tools\\CON.exe", L"tools\\x. ", L"project.sqlite3"}) safeInventory &= !UpdaterSafety::payloadPath(path);
    record("包清单拒绝越界设备ADS数据库和用户目录", safeInventory);
    auto transactionCheck = [&](const QString &name, const std::function<bool()> &call) {
        try { record(name, call()); } catch (const std::exception &e) { record(name, false, {{"error", QString::fromUtf8(e.what())}}); }
    };
    transactionCheck("真实共用文件事务失败反向回滚并保留备份journal和未知文件", [&] {
        QTemporaryDir temp; const auto base = temp.path();
        writeBytes(base + "/stage/app.exe", "new"); writeBytes(base + "/stage/tools/new.dll", "new-dll");
        writeBytes(base + "/installed/app.exe", "old"); writeBytes(base + "/installed/unknown.txt", "keep");
        writeBytes(base + "/installed/user-data/project.json", "project-preserved");
        const auto result = UpdaterSafety::applyPayload((base + "/stage").toStdWString(), (base + "/installed").toStdWString(),
            (base + "/evidence").toStdWString(), {L"app.exe", L"tools\\new.dll"}, [](std::size_t n) { if (n == 2) throw std::runtime_error("injected second write failure"); });
        return !result.committed && result.rollbackComplete && readBytes(base + "/installed/app.exe") == "old" &&
            !QFileInfo::exists(base + "/installed/tools/new.dll") && readBytes(base + "/installed/unknown.txt") == "keep" &&
            readBytes(base + "/installed/user-data/project.json") == "project-preserved" && readBytes(base + "/evidence/backup/app.exe") == "old" &&
            readBytes(base + "/evidence/journal.txt").contains("ROLLED_BACK");
    });
    transactionCheck("真实共用文件事务成功仅替换清单文件并跳过完全相同文件", [&] {
        QTemporaryDir temp; const auto base = temp.path();
        writeBytes(base + "/stage/app.exe", "new"); writeBytes(base + "/stage/Qt6Core.dll", "same");
        writeBytes(base + "/installed/app.exe", "old"); writeBytes(base + "/installed/Qt6Core.dll", "same"); writeBytes(base + "/installed/unknown.txt", "keep");
        const auto result = UpdaterSafety::applyPayload((base + "/stage").toStdWString(), (base + "/installed").toStdWString(),
            (base + "/evidence").toStdWString(), {L"app.exe", L"Qt6Core.dll"});
        return result.committed && readBytes(base + "/installed/app.exe") == "new" && readBytes(base + "/installed/unknown.txt") == "keep" &&
            readBytes(base + "/evidence/journal.txt").contains("SKIP_IDENTICAL Qt6Core.dll") && !QFileInfo::exists(base + "/evidence/backup/Qt6Core.dll");
    });
    transactionCheck("伪造清单或不完整stage在任何覆盖前拒绝且保留原文件", [&] {
        QTemporaryDir temp; const auto base = temp.path(); writeBytes(base + "/installed/app.exe", "old"); writeBytes(base + "/stage/app.exe", "new");
        const auto unsafe = UpdaterSafety::applyPayload((base + "/stage").toStdWString(), (base + "/installed").toStdWString(), (base + "/unsafe").toStdWString(), {L"..\\escape.exe"});
        const auto missing = UpdaterSafety::applyPayload((base + "/stage").toStdWString(), (base + "/installed").toStdWString(), (base + "/missing").toStdWString(), {L"app.exe", L"missing.dll"});
        const auto duplicate = UpdaterSafety::applyPayload((base + "/stage").toStdWString(), (base + "/installed").toStdWString(), (base + "/duplicate").toStdWString(), {L"app.exe", L"APP.EXE"});
        return !unsafe.committed && !missing.committed && !duplicate.committed && readBytes(base + "/installed/app.exe") == "old" && !QFileInfo::exists(base + "/escape.exe");
    });
    const auto sourceRoot = QFileInfo(QString::fromUtf8(__FILE__)).absolutePath();
    const auto candidatePath = QDir(sourceRoot).absoluteFilePath("../packaging/installer-032-candidate.nsi");
    transactionCheck("本workspace032NSIS仅适配共用事务无全局强杀或递归删除", [&] {
        const auto source = readBytes(candidatePath), helper = readBytes(sourceRoot + "/updater-helper.cpp");
        return source.contains("--apply-staged") && source.contains("--version") && source.contains("FBWX_TEST_MODE") &&
            source.contains("TEST-ONLY.exe") && !source.contains("taskkill") && !source.contains("RMDir /r") &&
            !source.contains("payload-install-031") && helper.contains("UpdaterSafety::applyPayload") &&
            !helper.contains("TerminateProcess(") && !helper.contains("PostMessageW(") && !helper.contains("versionFromInstaller");
    });
    record("本机制作和画布同步期间推迟安装", !DesktopUpdater::canRestart({}, true));
    record("已排队或运行中任务推迟安装", !DesktopUpdater::canRestart(Array{Object{{"status", "queued"}}}, false) &&
        !DesktopUpdater::canRestart(Array{Object{{"status", "running"}}}, false));
    record("任务结束后允许用户确认更新", DesktopUpdater::canRestart(Array{Object{{"status", "succeeded"}},
        Object{{"status", "failed"}}}, false));
    if (!directory.isEmpty()) QDir().mkpath(directory);
    QTemporaryDir temporary;
    UpdateFixtureKey fixtureKey;
    QTcpServer server;
    if (!temporary.isValid() || !server.listen(QHostAddress::LocalHost)) throw Failure("无法创建更新隔离环境");
    const QUrl origin(QString("http://127.0.0.1:%1").arg(server.serverPort()));
    const QByteArray first(32768, 'a'), second(32768, 'b'), package = first + second;
    const auto pathPrefix = QString("/updates/FBW-X-Director-0.11.15-Windows-x64-Setup.exe");
    const auto partUrl = [&](int index) { return origin.resolved(QUrl(pathPrefix + QString(".part%1").arg(index, 2, 10, QChar('0')))).toString(); };
    const Object valid{{"schema", "fbwx-desktop-update/1"}, {"product", "FBW-X Director"},
        {"platform", "windows-x64"}, {"channel", "stable"}, {"version", "0.11.15"},
        {"minimum_version", "0.11.13"}, {"key_id", UpdatePublicKeyId},
        {"published_at", QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate)},
        {"notes", Array{"新增账号注册入口", "增加客户端在线更新，安装前核对发行方签名"}},
        {"bytes", package.size()}, {"sha256", hashText(package)},
        {"parts", Array{Object{{"url", partUrl(1)}, {"bytes", first.size()}, {"sha256", hashText(first)}},
            Object{{"url", partUrl(2)}, {"bytes", second.size()}, {"sha256", hashText(second)}}}}};
    auto rejected = [&](const Object &value, const QString &current = "0.11.13") {
        try { DesktopUpdater::validateManifest(fixtureKey.sign(value), origin, fixtureKey.publicKey, current); return false; }
        catch (const Failure &) { return true; }
    };
    record("独立P256更新签名可核验原始payload字节", DesktopUpdater::validateManifest(
        fixtureKey.sign(valid), origin, fixtureKey.publicKey, "0.11.13")["version"] == "0.11.15");
    auto tampered = QJsonDocument::fromJson(fixtureKey.sign(valid)).object();
    auto payload = QByteArray::fromBase64(tampered["payload_base64"].toString().toLatin1());
    payload.replace("新增", "篡改");
    tampered["payload_base64"] = QString::fromLatin1(payload.toBase64());
    bool tamperRejected = false;
    try { DesktopUpdater::validateManifest(json(tampered), origin, fixtureKey.publicKey, "0.11.13"); }
    catch (const Failure &) { tamperRejected = true; }
    record("已签清单内容被修改后拒绝执行", tamperRejected);
    UpdateFixtureKey wrongKey;
    bool wrongKeyRejected = false;
    try { DesktopUpdater::validateManifest(fixtureKey.sign(valid), origin, wrongKey.publicKey, "0.11.13"); }
    catch (const Failure &) { wrongKeyRejected = true; }
    record("其他公钥签名无法替代更新发行公钥", wrongKeyRejected);
    auto modified = valid;
    modified["version"] = "0.11.12";
    record("签名正确的旧版本清单仍被拒绝", rejected(modified));
    modified = valid; modified["minimum_version"] = "0.11.14";
    record("不满足最低版本时提示手动升级", rejected(modified));
    modified = valid; modified["version"] = "0.11.15-beta";
    record("稳定通道版本格式严格验证", rejected(modified));
    modified = valid; modified["bytes"] = 262144001;
    record("大于250MiB安装包在下载前被拒绝", rejected(modified));
    modified = valid; modified["bytes"] = 65536.5;
    record("非整数大小清单被拒绝", rejected(modified));
    modified = valid; modified["product"] = "Other Product";
    record("其他产品更新清单被拒绝", rejected(modified));
    modified = valid; modified["published_at"] = QDateTime::currentDateTimeUtc().addDays(2).toString(Qt::ISODate);
    record("不合理未来发布时间被拒绝", rejected(modified));
    bool unsafeUrlsRejected = true;
    for (const auto &url : QStringList{"https://other.example/updates/App-Setup.exe.part01",
        origin.toString() + "/updates/../App-Setup.exe.part01", partUrl(1) + "?token=private",
        partUrl(1) + "#fragment", origin.toString() + "/updates/App%2fSetup.exe.part01",
        origin.toString() + "/updates/App-Setup.exe.part02", origin.toString() + "/updates/App.exe.part01",
        origin.toString().replace("127.0.0.1", "user:password@127.0.0.1") + pathPrefix + ".part01"}) {
        modified = valid;
        auto parts = valid["parts"].toArray();
        auto part = parts[0].toObject(); part["url"] = url; parts[0] = part; modified["parts"] = parts;
        unsafeUrlsRejected &= rejected(modified);
    }
    record("即使签名有效也拒绝跨域凭据参数编码与非连续下载URL", unsafeUrlsRejected);
    modified = valid;
    auto oversizedParts = modified["parts"].toArray();
    auto oversized = oversizedParts[0].toObject(); oversized["bytes"] = 20971521;
    oversizedParts[0] = oversized; modified["parts"] = oversizedParts;
    record("大于20MiB的单块在下载前被拒绝", rejected(modified));

    QString manifestMode = "ok", downloadMode = "ok";
    Object served = valid;
    int manifestRequests = 0, partRequests = 0, unexpectedRequests = 0;
    QStringList ranges;
    bool droppedRange = false;
    bool credentialsSent = false;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (auto socket = server.nextPendingConnection()) {
            auto buffered = std::make_shared<QByteArray>();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffered] {
                *buffered += socket->readAll();
                if (!buffered->contains("\r\n\r\n") || socket->property("answered").toBool()) return;
                socket->setProperty("answered", true);
                const auto request = buffered->toLower();
                credentialsSent |= request.contains("\r\ncookie:") || request.contains("\r\nauthorization:") ||
                    request.contains("\r\nproxy-authorization:");
                const auto path = buffered->split(' ').value(1);
                int status = 200;
                QByteArray body, extra;
                QString mode;
                if (path == "/api/desktop/updates/windows-x64" || path == "/updates/v2/windows-x64.json") {
                    ++manifestRequests;
                    mode = manifestMode;
                    body = fixtureKey.sign(served);
                    if (mode == "tampered") body.replace("signature_base64\":\"", "signature_base64\":\"A");
                } else if (path == (pathPrefix + ".part01").toUtf8() || path == (pathPrefix + ".part02").toUtf8()) {
                    ++partRequests;
                    mode = downloadMode;
                    body = path.endsWith("01") ? first : second;
                    if (mode == "corrupt") body[0] = 'x';
                    if (mode == "oversize") body += 'x';
                    if (mode == "truncated") body.chop(1);
                    if (mode.startsWith("range_")) {
                        const auto match = QRegularExpression("range: bytes=(\\d+)-(\\d+)").match(QString::fromLatin1(request));
                        const int from = match.captured(1).toInt(), to = match.captured(2).toInt();
                        const int size = body.size();
                        ranges.append(QString::fromLatin1(path.right(2)) + ":" + QString::number(from));
                        if (!match.hasMatch() || from > to || to >= size) status = 416;
                        else if (mode == "range_offline" && path.endsWith("02")) status = 503;
                        else {
                            status = 206;
                            extra = "Content-Range: bytes " + QByteArray::number(from + (mode == "range_wrong")) + "-" +
                                QByteArray::number(to) + "/" + QByteArray::number(size) + "\r\n";
                            body = body.mid(from, to - from + 1);
                            if (mode == "range_drop" && from == 8192 && !droppedRange) {
                                droppedRange = true;
                                socket->write("HTTP/1.1 206 Partial Content\r\n" + extra + "Content-Length: " +
                                    QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body.left(100));
                                socket->disconnectFromHost();
                                return;
                            }
                        }
                    }
                } else { ++unexpectedRequests; status = 404; }
                if (mode == "wait") return;
                if (mode == "http") status = 503;
                if (mode == "redirect") { status = 302; extra = "Location: http://127.0.0.1:9/should-not-follow\r\n"; }
                const auto header = "HTTP/1.1 " + QByteArray::number(status) + " Fixture\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\nConnection: close\r\n" + extra + "\r\n";
                if (mode == "slow") {
                    socket->write(header + body.left(4096));
                    const auto rest = body.mid(4096);
                    QTimer::singleShot(180, socket, [socket, rest] { socket->write(rest); socket->disconnectFromHost(); });
                } else { socket->write(header + body); socket->disconnectFromHost(); }
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
        }
    });
    DesktopUpdater updater(origin, fixtureKey.publicKey, temporary.path() + "/Updates", "0.11.13", nullptr);
    int restartRequests = 0;
    QObject::connect(&updater, &DesktopUpdater::restartRequested, &updater, [&] { ++restartRequests; });
    updater.timeoutMs_ = 300;
    updater.retryDelayMs_ = 5;
    auto settle = [&] {
        QElapsedTimer elapsed;
        elapsed.start();
        while ((updater.state() == DesktopUpdater::State::Checking || updater.state() == DesktopUpdater::State::Downloading) &&
            elapsed.elapsed() < 4000) waitUpdateEvents(5);
    };
    updater.check(); settle();
    record("后台只检查签名清单且不会自动下载", updater.state() == DesktopUpdater::State::Available &&
        manifestRequests == 1 && partRequests == 0 && updater.installer().isEmpty() && restartRequests == 0);
    if (!directory.isEmpty()) {
        updater.showDialog(nullptr);
        waitUpdateEvents(30);
        updater.dialog_->grab().save(directory + "/update-available.png");
        updater.dialog_->hide();
    }
    downloadMode = "slow";
    int uiTicks = 0;
    QTimer uiTimer;
    uiTimer.setInterval(10);
    QObject::connect(&uiTimer, &QTimer::timeout, &uiTimer, [&] { ++uiTicks; });
    uiTimer.start();
    updater.download();
    updater.showDialog(nullptr);
    waitUpdateEvents(40);
    if (!directory.isEmpty()) updater.dialog_->grab().save(directory + "/update-downloading.png");
    updater.dialog_->hide();
    record("稍后隐藏更新窗口时下载保持进行", updater.state() == DesktopUpdater::State::Downloading);
    settle(); uiTimer.stop();
    record("顺序下载分块并校验完整安装包", updater.state() == DesktopUpdater::State::Ready &&
        updater.verifyInstaller() && readBytes(updater.installer()) == package && partRequests == 2,
        {{"state",int(updater.state())},{"error",updater.error()},{"manifest_requests",manifestRequests},
         {"part_requests",partRequests},{"events",updater.diagnosticEvents()}});
    if (updater.state() != DesktopUpdater::State::Ready) {
        if (updater.dialog_) delete updater.dialog_;
        return checks;
    }
    record("下载期间主事件循环保持响应", uiTicks >= 10, {{"timer_ticks", uiTicks}});
    record("安装动作必须由用户明确点击触发", restartRequests == 0 && updater.installButton_->isEnabled());
    updater.installButton_->click();
    record("下载就绪后点击只请求一次重启更新", restartRequests == 1);
    updater.state_ = DesktopUpdater::State::Available;
    updater.renderDialog();
    const int beforeCachedClick = partRequests;
    updater.downloadButton_->click();
    waitUpdateEvents(15);
    record("用户点击下载并更新后已校验安装包自动交接一次", restartRequests == 2 &&
        updater.state() == DesktopUpdater::State::Ready && beforeCachedClick == partRequests);
    int cancelledRestarts = 0;
    QObject::connect(&updater, &DesktopUpdater::deferredRestartCancelled, &updater, [&] {
        ++cancelledRestarts;
        updater.setWaitingForWork(false);
    });
    updater.setWaitingForWork(true);
    updater.installButton_->click();
    record("当前任务结束前可撤销自动重启并保留已校验安装包", cancelledRestarts == 1 && !updater.waitingForWork_ &&
        restartRequests == 2 && updater.verifyInstaller());
    updater.state_ = DesktopUpdater::State::Available;
    updater.renderDialog();
    updater.downloadButton_->click();
    for (auto button : updater.dialog_->findChildren<QPushButton *>())
        if (button->text() == "稍后") button->click();
    waitUpdateEvents(15);
    record("推迟安装保留下载且不触发后台重启", restartRequests == 2 && updater.verifyInstaller());
    if (!directory.isEmpty()) {
        updater.showDialog(nullptr); waitUpdateEvents(20);
        updater.dialog_->grab().save(directory + "/update-ready.png");
        updater.dialog_->hide();
    }
    const auto helperSource = temporary.path() + "/FBX-Updater.exe";
    writeBytes(helperSource, "synthetic-helper-never-executed");
    const auto staged = updater.stageHelper(helperSource);
    record("安装助手复制到缓存后使用且字节一致", staged != helperSource &&
        staged.startsWith(temporary.path() + "/Updates/apply-") && readBytes(staged) == readBytes(helperSource));
    const auto validInstaller = updater.installer();
    writeBytes(validInstaller, "tampered-cache");
    record("下载后的缓存被修改时复核失败", !updater.verifyInstaller());
    QFile::remove(validInstaller);
    updater.state_ = DesktopUpdater::State::Available;
    for (const auto &mode : QStringList{"http", "corrupt", "truncated", "oversize", "redirect"}) {
        downloadMode = mode;
        updater.download(); settle();
        record("下载异常清理临时文件且无法安装 " + mode, updater.state() == DesktopUpdater::State::Failed &&
            updater.installer().isEmpty() && !updater.output_ && !QFileInfo::exists(validInstaller));
    }
    downloadMode = "slow";
    updater.download();
    QTimer::singleShot(35, &updater, &DesktopUpdater::cancel);
    settle();
    record("用户取消下载释放文件并保留稍后下载入口", updater.state() == DesktopUpdater::State::Available &&
        !updater.output_ && !QFileInfo::exists(validInstaller));
    updater.rangeSize_ = 8192;
    downloadMode = "range_drop";
    updater.download(); settle();
    record("原生分段传输中途断连只重取当前范围", updater.verifyInstaller() && droppedRange &&
        ranges.count("01:8192") == 2 && ranges.count("01:0") == 1 && ranges.count("02:0") == 1);
    const auto requestCount = partRequests;
    updater.state_ = DesktopUpdater::State::Available;
    updater.download();
    record("已下载的同哈希安装包再次打开可直接安装", updater.verifyInstaller() && partRequests == requestCount);
    QFile::remove(validInstaller);
    updater.state_ = DesktopUpdater::State::Available;
    downloadMode = "range_wrong";
    updater.download(); settle();
    record("与请求不符的206范围不进入安装", updater.state() == DesktopUpdater::State::Failed && !QFileInfo::exists(validInstaller));
    downloadMode = "range_offline";
    updater.download(); settle();
    record("网络离线保留已通过签名校验的首块", updater.state() == DesktopUpdater::State::Failed &&
        readBytes(temporary.path() + "/Updates/download.partial") == first);
    {
        DesktopUpdater reopened(origin, fixtureKey.publicKey, temporary.path() + "/Updates", "0.11.13", nullptr);
        reopened.rangeSize_ = 8192;
        reopened.manifest_ = valid;
        reopened.state_ = DesktopUpdater::State::Available;
        ranges.clear();
        downloadMode = "range_ok";
        reopened.download();
        QElapsedTimer elapsed; elapsed.start();
        while (reopened.state() == DesktopUpdater::State::Downloading && elapsed.elapsed() < 4000) waitUpdateEvents(5);
        record("重新启动后跳过已验证分块并交付同一个签名安装包", reopened.verifyInstaller() && ranges.size() == 4 &&
            ranges.first() == "02:0" && readBytes(validInstaller) == package);
        const auto report = json(reopened.diagnosticEvents());
        record("首页报告跨进程读回失败重试和成功阶段", report.contains("range_retry") && report.contains("download_failed") &&
            report.contains("resumed") && report.contains("running_version_0.11.13") && report.contains("ready.from"));
    }
    QFile::remove(validInstaller);
    downloadMode = "ok";
    served = valid; served["sha256"] = QString(64, '0');
    updater.check(); settle(); updater.download(); settle();
    record("全部单块校验通过但全包摘要不符仍拒绝安装", updater.state() == DesktopUpdater::State::Failed &&
        updater.installer().isEmpty() && !updater.output_);
    served = valid;
    manifestMode = "http";
    updater.check(); settle();
    record("更新服务不可用时显示真实失败并允许重试", updater.state() == DesktopUpdater::State::Failed &&
        updater.error().contains("暂时无法检查更新"));
    manifestMode = "redirect";
    updater.check(); settle();
    record("更新清单请求不跟随重定向", updater.state() == DesktopUpdater::State::Failed && unexpectedRequests == 0);
    manifestMode = "tampered";
    updater.check(); settle();
    record("网络返回无效签名清单时拒绝下载", updater.state() == DesktopUpdater::State::Failed && updater.manifest().isEmpty(),
        {{"state", int(updater.state())}, {"error", updater.error()}, {"manifest_empty", updater.manifest().isEmpty()}});
    const auto failedSnapshot = updater.manifest();
    updater.renderDialog(); updater.renderDialog();
    record("错误页重绘不插入清单字段或显示下载动作", updater.manifest() == failedSnapshot &&
        updater.manifest().isEmpty() && updater.downloadButton_->isHidden());
    manifestMode = "wait";
    updater.timeoutMs_ = 60;
    QElapsedTimer deadline; deadline.start();
    updater.check(); settle();
    record("清单无响应时异步超时且无需重启应用", updater.state() == DesktopUpdater::State::Failed && deadline.elapsed() < 1500);
    manifestMode = "ok"; updater.timeoutMs_ = 300;
    served = valid; served["version"] = "0.11.13";
    updater.check(); settle();
    record("同版签名清单显示已更新且不产生下载", updater.state() == DesktopUpdater::State::Idle && updater.manifest().isEmpty(),
        {{"state", int(updater.state())}, {"error", updater.error()}, {"manifest_empty", updater.manifest().isEmpty()}});
    const auto idleSnapshot = updater.manifest();
    updater.renderDialog(); updater.renderDialog();
    record("同版本空闲页重绘保持空清单与安装按钮隐藏", updater.manifest() == idleSnapshot &&
        updater.manifest().isEmpty() && updater.installButton_->isHidden() && updater.downloadButton_->isHidden());
    record("公开更新请求全程不携带账号或API凭据", !credentialsSent && unexpectedRequests == 0);
    const auto arguments = QCoreApplication::arguments();
    const auto fixtureIndex = arguments.indexOf("--signed-update-fixture");
    if (fixtureIndex >= 0 && fixtureIndex + 1 < arguments.size()) {
        bool official = false;
        try {
            const auto value = DesktopUpdater::validateManifest(readBytes(arguments[fixtureIndex + 1]),
                CloudSession::serviceOrigin(), QByteArray::fromHex(UpdatePublicKeyHex), "0.11.13");
            official = value["version"] == QCoreApplication::applicationVersion();
        } catch (const Failure &) {}
        record("发行方实际清单通过正式公钥离线验签", official);
    }
    if (updater.dialog_) { delete updater.dialog_; updater.dialog_ = nullptr; }
    return checks;
}

