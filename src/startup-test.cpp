#include "window.h"
#include "model-selection.h"
#include "license.h"
#include <algorithm>
#include <cmath>

namespace {
void waitFrames(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
Object frameStats(const QVector<double> &samples, double displayHz, const QString &renderer) {
    QVector<double> intervals;
    for (int index = 3; index < samples.size(); ++index) intervals.append(samples[index] - samples[index - 1]);
    double fps = 0, p95 = 0;
    if (!intervals.isEmpty()) {
        double sum = 0;
        for (auto interval : intervals) sum += interval;
        fps = intervals.size() * 1000. / sum;
        std::sort(intervals.begin(), intervals.end());
        p95 = intervals[qBound(0, int(intervals.size() * .95), int(intervals.size()) - 1)];
    }
    return {{"application_fps", fps}, {"p95_frame_ms", p95}, {"frames", samples.size()},
        {"warmup_frames", 3}, {"display_hz", displayHz}, {"renderer", renderer}};
}
}
void Window::runStartupTests(const QString &directory, const QString &issuer) {
    QDir().mkpath(directory);
    refreshTimer_.stop();
    Array checks;
    auto record = [&](const QString &name, bool passed, Object details = {}) {
        details["name"] = name;
        details["passed"] = passed;
        checks.append(details);
    };
    Object performance;
    try {
        QTcpServer accountServer;
        if (!accountServer.listen(QHostAddress::LocalHost)) throw Failure("启动绑定隔离账号服务失败");
        cloud_->origin_ = QUrl(QString("http://127.0.0.1:%1").arg(accountServer.serverPort()));
        const bool directorSurface = QCoreApplication::arguments().contains("--director-home-surface");
        const bool reopen = directorSurface && QCoreApplication::arguments().contains("--reopen-home");
        int transientRestoreResponses = 0, restoreLookups = 0, loginRequests = 0;
        bool signedIn = false, bound = false, rejectBinding = false;
        Object boundIdentity;
        int bindingRequests = 0;
        bool loseBindingReceipt = false;
        bool rejectRegistration = false, registrationUnavailable = false;
        int registrationRequests = 0;
        QList<Object> reportUploads;
        connect(&accountServer, &QTcpServer::newConnection, &accountServer, [&] {
            while (auto socket = accountServer.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
                    *buffer += socket->readAll();
                    const auto split = buffer->indexOf("\r\n\r\n");
                    if (split < 0) return;
                    const auto headers = buffer->left(split);
                    if (directorSurface && headers.toLower().contains("\r\ncookie: startup-fixture=session"))
                        signedIn = true;
                    const auto match = QRegularExpression("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption)
                        .match(QString::fromLatin1(headers));
                    const auto length = match.hasMatch() ? match.captured(1).toInt() : 0;
                    if (buffer->size() < split + 4 + length) return;
                    const auto path = headers.split(' ').value(1);
                    const auto input = QJsonDocument::fromJson(buffer->mid(split + 4, length)).object();
                    int status = 200;
                    Object body;
                    QByteArray extra;
                    if (path == "/api/desktop/support/reports") {
                        reportUploads.append(input);
                        status = reportUploads.size()==1 ? 503 : 200;
                        body={{"report_id",reportUploads.size()==2 ? QJsonValue("FBWR-invalid") : input.value("report_id")},
                              {"received",1770000000}};
                    } else if (path == "/api/auth/register") {
                        ++registrationRequests;
                        if (registrationUnavailable) {
                            status = 503;
                            body = {{"error", "隔离注册服务暂不可用"}};
                        } else if (rejectRegistration) {
                            status = 409;
                            body = {{"error", "该账号无法注册，请使用其他账号或登录"}};
                        } else {
                            signedIn = input["username"] == "startup-registration-fixture" &&
                                input["password"] == "startup-registration-password";
                            status = signedIn ? 200 : 400;
                            if (signedIn) extra = "Set-Cookie: startup-fixture=session; Path=/; HttpOnly\r\n";
                            body = {{"ok", signedIn}};
                        }
                    } else if (path == "/api/auth/login") {
                        ++loginRequests;
                        signedIn = input["username"] == "startup-fixture" && input["password"] == "startup-fixture-password";
                        status = signedIn ? 200 : 401;
                        if (signedIn) extra = "Set-Cookie: startup-fixture=session; Path=/; HttpOnly\r\n";
                        body = {{"ok", signedIn}};
                    } else if (path == "/api/account") {
                        status = signedIn ? 200 : 401;
                        if (reopen && signedIn && ++restoreLookups <= 2) {
                            ++transientRestoreResponses;
                            status = 503;
                            body = {{"error", "隔离账号会话读取暂不可用"}};
                        } else if (signedIn) body = {{"display_name", "启动绑定核验"},
                            {"draft_scope", "0123456789abcdef0123456789abcdef"}, {"migrated_canvases", 0}};
                    } else if (path == "/api/desktop/capabilities") {
                        body = {{"authenticated", signedIn}, {"capabilities", Array{}}};
                    } else if (path == "/api/desktop/media/catalog") {
                        body = {{"models", Array{}}};
                    } else if (path == "/api/desktop/director/config" && signedIn) {
                        body = {{"schema", "desktop-director-config/1"}, {"configured", true},
                            {"model_label", "Claude"}, {"currency", "USD"}};
                    } else if (path == "/api/desktop/license" && signedIn) {
                        body = {{"bound", bound}, {"account_id", "startup-account"},
                            {"draft_scope", "0123456789abcdef0123456789abcdef"},
                            {"license", bound ? QJsonValue(boundIdentity) : QJsonValue(QJsonValue::Null)}};
                    } else if (path == "/api/desktop/license/bind" && signedIn) {
                        ++bindingRequests;
                        try {
                            const auto identity = DirectorLicense::verify(input["code"].toString());
                            if (rejectBinding) { status = 409; body = {{"error", "隔离授权绑定暂不可用"}}; }
                            else {
                                bound = true;
                                boundIdentity = identity;
                                body = {{"bound", true}, {"account_id", "startup-account"},
                                    {"draft_scope", "0123456789abcdef0123456789abcdef"}, {"license", identity}};
                                if (loseBindingReceipt) {
                                    status = 503;
                                    body = {{"error", "隔离绑定响应不可用"}};
                                }
                            }
                        } catch (const Failure &) { status = 400; body = {{"error", "隔离授权码验签失败"}}; }
                    } else { status = 401; body = {{"error", "请登录隔离账号"}}; }
                    const auto bytes = json(body);
                    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Test\r\nContent-Type: application/json\r\n" + extra +
                        "Content-Length: " + QByteArray::number(bytes.size()) + "\r\nConnection: close\r\n\r\n" + bytes);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        if (directorSurface) {
            const auto projectsBefore = store_.projects();
            const auto homeProject = QStringLiteral("导演台首页验收");
            const bool savedSession = !store_.setting("canvas-session")["cookies"].toString().isEmpty();
            QElapsedTimer timer;
            timer.start();
            startStartup();
            record("首次显示登录界面", startupLocked_ && startupLogin_->isVisible() && !agentWorkbench_);
            record("初始化使用本次进程预期的会话及项目数据",
                   reopen ? savedSession && projectsBefore.size() == 1 : !savedSession && projectsBefore.isEmpty());
            if (!reopen) {
                startupLogin_->findChild<QPushButton *>("startupAccountTab")->click();
                startupLogin_->findChild<QLineEdit *>("startupAccount")->setText("startup-fixture");
                startupLogin_->findChild<QLineEdit *>("startupPassword")->setText("startup-fixture-password");
                startupLogin_->findChild<QPushButton *>("startupSubmit")->click();
            }
            while (startupLocked_ && timer.elapsed() < 15000) waitFrames(25);
            record("普通账号从登录流程直接进入导演档案首页", cloud_->signedIn() && !startupLocked_ &&
                   !startupLogin_->isVisible() && root_->currentWidget() == archive_ && archive_->tools_->isVisible());
            if (reopen) record("连续两次账号服务出错后自动恢复原会话且无需再次登录", transientRestoreResponses == 2 &&
                restoreLookups >= 3 && loginRequests == 0 && cloud_->signedIn() && !startupLocked_);
            record("导演首页和项目侧栏都没有通用工作区入口", !agentWorkbench_ &&
                   !findChild<QWidget *>("archiveAgentEntry") && !findChild<QWidget *>("directorAgentEntry"));
            auto open = archive_->findChild<QPushButton *>("directorProjectEntry");
            if (open && open->isVisible() && open->isEnabled()) {
                if (!reopen && project_.isEmpty()) QTimer::singleShot(0, this, [homeProject] {
                    if (auto dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                        dialog->setTextValue(homeProject);
                        dialog->accept();
                    }
                });
                open->click();
            }
            record("从首页创建或打开项目后显示导演对话", root_->currentWidget() == workspace_ && stage_ == 0 &&
                   composer_->isVisible() && project_["title"].toString() == homeProject && !agentWorkbench_);
            const auto opened = project_["id"].toString();
            record("只创建一个项目，重启使用同一项目", !opened.isEmpty() && store_.projects().size() == 1 &&
                   (!reopen || projectsBefore.first().toObject()["id"].toString() == opened));
            const auto legacyName = QStringLiteral("上一版的订单.txt");
            const QByteArray legacyBytes("item,quantity\npen,7\n");
            if (!reopen && !opened.isEmpty()) {
                auto accountFolder = [&](const QString &account) {
                    const auto hash = QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex();
                    return QDir(store_.root()).filePath("agent/" + QString::fromLatin1(hash) + "/workspace");
                };
                auto attach = findChild<QToolButton *>("directorAttachments");
                auto legacy = findChild<QAction *>("directorWorkspaceFiles");
                const auto menuOffersLegacy = [&] {
                    if (!attach || !attach->menu() || !legacy) return false;
                    attach->menu()->popup(attach->mapToGlobal(QPoint(0,attach->height())));
                    QApplication::processEvents();
                    const bool available = legacy->isVisible();
                    attach->menu()->hide();
                    return available;
                };
                const auto foreign = accountFolder("other-account");
                QDir().mkpath(foreign);
                writeBytes(QDir(foreign).filePath("其他账号.txt"), "not this account");
                record("只有其他账号旧文件时不显示迁移入口", legacy && !menuOffersLegacy());
                const auto owned = accountFolder(cloud_->accountScope());
                QDir().mkpath(owned);
                writeBytes(QDir(owned).filePath(legacyName),legacyBytes);
                const bool offered = menuOffersLegacy();
                record("导演对话附件菜单可导入本账号旧工作区",offered);
                bool listed = false, foreignListed = false;
                if (offered) {
                    QTimer::singleShot(0,this,[&] {
                        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog) return;
                        auto tree = dialog->findChild<QTreeView *>("legacyWorkspaceTree");
                        auto submit = dialog->findChild<QPushButton *>("legacyWorkspaceImport");
                        QElapsedTimer listTimer; listTimer.start();
                        while (tree && tree->model() && submit && !listed && listTimer.elapsed() < 5000) {
                            waitFrames(30);
                            const auto root = tree->rootIndex();
                            for (int row=0;row<tree->model()->rowCount(root);++row) {
                                const auto ix = tree->model()->index(row,0,root);
                                if (ix.data().toString() == "其他账号.txt") foreignListed = true;
                                if (ix.data().toString() == legacyName) {
                                    tree->setCurrentIndex(ix);
                                    tree->selectionModel()->select(ix,QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                                    listed = true;
                                }
                            }
                        }
                        if (listed && submit->isEnabled()) submit->click(); else dialog->reject();
                    });
                    legacy->trigger();
                }
                QElapsedTimer importTimer; importTimer.start();
                while (listed && attachments_.isEmpty() && importTimer.elapsed() < 10000) waitFrames(50);
                record("选择的旧文件进入当前导演对话，字节与原件一致", listed && !foreignListed && attachments_.size() == 1 &&
                       readBytes(store_.mediaPath(attachments_.first().toString(),opened)) == legacyBytes);
            } else if (reopen) {
                bool recovered = false;
                for (const auto &entry : store_.media(opened)) {
                    const auto file = entry.toObject();
                    if (file["name"] == legacyName && readBytes(store_.mediaPath(file["id"].toString(),opened)) == legacyBytes)
                        recovered = true;
                }
                record("重启后原项目仍可读取已导入的文件",recovered);
            }
            auto support=workspace_->findChild<QPushButton *>("workspaceSupportEntry");
            const auto legacyFixture = reopen ? store_.setting("support-restart-fixture") : Object{};
            if (!legacyFixture.isEmpty()) {
                const auto oldPacket = legacyFixture["packet"].toObject();
                const auto restoredKey = "support-report-outbox-v1/" + digest(Array{cloud_->accountScope()}) + "/" +
                    oldPacket["report_id"].toString();
                QElapsedTimer recovery;
                recovery.start();
                while (reportUploads.size() < 3 && recovery.elapsed() < 14000) waitFrames(30);
                waitFrames(80);
                record("升级或重启后自动接回原账号旧版待上传报告",
                       store_.setting(restoredKey)["state"] == "received" && reportUploads.size() == 3 &&
                       std::all_of(reportUploads.constBegin(), reportUploads.constEnd(),
                                   [&](const Object &packet) { return packet == oldPacket; }));
                record("恢复报告时保留其他账号的本机报告",
                       store_.setting(legacyFixture["foreign_key"].toString())["report_id"] == legacyFixture["foreign_id"]);
            } else {
                bool reviewed=false,retained=false,received=false,fresh=false;
                Object reviewedPacket;
                if (support) {
                    QTimer::singleShot(0,this,[&] {
                        auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog) return;
                        auto preview=dialog->findChild<QPlainTextEdit *>("supportReportPreview");
                        auto upload=dialog->findChild<QPushButton *>("supportUpload");
                        reviewedPacket=preview ? QJsonDocument::fromJson(preview->toPlainText().toUtf8()).object() : Object{};
                        reviewed=reviewedPacket["project"].toObject()["id"]==opened &&
                            !reviewedPacket["conversation_included"].toBool() && reportUploads.isEmpty();
                        if (upload) {
                            upload->click();
                            const auto prefix="support-report-outbox-v1/"+digest(Array{cloud_->accountScope()})+"/";
                            retained=store_.setting(prefix+reviewedPacket["report_id"].toString())["packet"]==reviewedPacket;
                        }
                        dialog->reject();
                    });
                    support->click();
                    QElapsedTimer timeout;
                    timeout.start();
                    while (retained && reportUploads.size()<3 && timeout.elapsed()<13500) waitFrames(30);
                    waitFrames(80);
                    QTimer::singleShot(0,this,[&] {
                        auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        if (!dialog) return;
                        auto preview=dialog->findChild<QPlainTextEdit *>("supportReportPreview");
                        auto status=dialog->findChild<QLabel *>("supportReportStatus");
                        const auto reopened=preview ? QJsonDocument::fromJson(preview->toPlainText().toUtf8()).object() : Object{};
                        const auto id=reviewedPacket["report_id"].toString();
                        fresh=reopened["project"].toObject()["id"]==opened && reopened["report_id"]!=id;
                        received=status && status->text().contains("云端已收到") && status->text().contains(id) &&
                            reportUploads.size()==3 && std::all_of(reportUploads.constBegin(), reportUploads.constEnd(),
                                                                  [&](const Object &packet) { return packet == reviewedPacket; });
                        dialog->reject();
                    });
                    support->click();
                }
                record("问题报告预览当前项目且点击前无上传",reviewed);
                record("点击上传先保存原报告，关闭报告窗口也能继续发送",retained);
                record("上传失败和错误回执均自动重试同一报告，重新打开能查看有效云端回执",received);
                record("重新打开问题报告时预览新的当前状态并保留旧回执",fresh);
                if (!reopen && received) {
                    auto oldPacket = reviewedPacket;
                    oldPacket["report_id"] = "FBWR-" + QUuid::createUuid().toString(QUuid::Id128);
                    const auto legacyPrefix = QStringLiteral("support-report-v1/");
                    const auto account = cloud_->accountScope();
                    const auto view = oldPacket["view"];
                    store_.setSetting(legacyPrefix + digest(Array{account, opened, view}), oldPacket);
                    auto foreign = oldPacket;
                    foreign["report_id"] = "FBWR-" + QUuid::createUuid().toString(QUuid::Id128);
                    const auto foreignKey = legacyPrefix + digest(Array{"other-account", opened, view});
                    store_.setSetting(foreignKey, foreign);
                    store_.setSetting("support-restart-fixture", {{"packet", oldPacket}, {"foreign_key", foreignKey},
                                                                 {"foreign_id", foreign["report_id"]}});
                }
            }
            auto back = workspace_->findChild<QPushButton *>("directorArchiveHome");
            if (back && back->isVisible() && back->isEnabled()) back->click();
            record("从项目返回同一个导演首页", root_->currentWidget() == archive_ && archive_->tools_->isVisible() && !agentWorkbench_);
            record("档案首页实际像素可保存", grab().save(directory + "/director-home.png"));
            const bool passed = std::all_of(checks.begin(), checks.end(), [](const QJsonValue &row) {return row.toObject()["passed"].toBool();});
            writeBytes(directory + "/director-home-surface.json", json(Object{{"passed",passed},{"checks",checks},
                       {"reopened",reopen},{"project_id",opened},{"startup_ms",timer.elapsed()},
                       {"external_requests",Access::testNetworkAudit()["external_factory_starts"]}},true));
            QApplication::exit(passed ? 0 : 1);
            return;
        }
        if (QCoreApplication::arguments().contains("--agent-surface")) {
            bool returned = false;
            QString loginError;
            QEventLoop login;
            cloud_->login("startup-fixture","startup-fixture-password",&login,
                [&](QJsonValue, QString error, int) { returned = true; loginError = error; login.quit(); });
            QTimer::singleShot(15000,&login,&QEventLoop::quit);
            if (!returned) login.exec();
            if (!returned || !loginError.isEmpty() || cloud_->accountScope().isEmpty())
                throw Failure("隔离账号登录失败 " + loginError);
            startupLocked_ = false;
            openAgentWorkbench();
            QElapsedTimer timer; timer.start();
            bool ready = false;
            while (timer.elapsed() < 45000 && !ready) {
                waitFrames(100);
                for (auto *child : agentWorkbench_->findChildren<QWidget *>())
                    if (child->property("surfaceVerified").toBool()) { ready = true; break; }
            }
            record("独立账号打开通用工作区",root_->currentWidget() == agentWorkbench_);
            record("原生 WebView2 显示 FBW-X 工作区和可编辑对话输入框",ready);
            QStringList notices;
            for (auto *label : agentWorkbench_->findChildren<QLabel *>())
                if (label->isVisible()) notices.append(label->text());
            agentWorkbench_->findChild<QPushButton *>("agentDirectorEntry")->click();
            record("进入导演模块",root_->currentWidget() == archive_);
            openAgentWorkbench();
            record("返回同一运行中的工作区",root_->currentWidget() == agentWorkbench_ && agentWorkbench_->hostRunning());
            const bool passed = std::all_of(checks.begin(),checks.end(),[](QJsonValue v){ return v.toObject()["passed"].toBool(); });
            writeBytes(directory + "/agent-surface.json",json(Object{{"passed",passed},{"checks",checks},
                       {"startup_ms",timer.elapsed()},{"visible_labels",QJsonArray::fromStringList(notices)}},true));
            QApplication::exit(passed ? 0 : 1);
            return;
        }
        auto project = store_.create("档案首页动画验证", "角色来到档案室。\n");
        project = ModelSelection::choose(store_, project["id"].toString(), project["revision"].toInt(),
            "wan3", {}, {{"actor", "user_interface"}});
        Array shots;
        for (int index = 0; index < 18; ++index) shots.append(Object{{"id", QString("S%1").arg(index + 1)},
            {"title", QString("镜头 %1 · 林间相遇").arg(index + 1)}, {"duration", 3}});
        project = store_.save(project["id"].toString(), project["revision"].toInt(), {{"shots", shots}}, "隔离动画资料");
        loadProject(project["id"].toString());
        resize(1440, 940);
        startStartup();
        archive_->entranceMotion_.stop();
        auto seek = [&](double progress, const QString &name) {
            archive_->applyEntranceProgress(progress);
            waitFrames(45);
            grab().save(directory + "/" + name + ".png");
        };
        waitFrames(60);
        grab().save(directory + "/01-login.png");
        const auto background = archive_->grabFramebuffer();
        record("启动直接显示纯色背景与静态登录窗口", archive_->plates_.isEmpty() && archive_->vertices_.size() == 6 &&
            archive_->entranceMotion_.state() == QAbstractAnimation::Stopped && startupLocked_ && startupLogin_->isVisible());
        record("登录背景实际像素为同一色面", !background.isNull() &&
            background.pixelColor(10,10) == background.pixelColor(background.width()-11,background.height()-11));
        record("登录窗口居中且输入区域完整", startupLogin_->isVisible() && startupLogin_->isEnabled() &&
            archive_->rect().contains(startupLogin_->geometry()) && startupLogin_->geometry() == archive_->loginPanelRect());
        record("登录提示和账号密码与授权码入口可见", startupLogin_->findChild<QLabel *>("startupPrompt")->text() == "使用授权码或账号进入导演台" &&
            startupLogin_->findChild<QPushButton *>("startupAccountTab") && startupLogin_->findChild<QLineEdit *>("startupLicenseCode")->echoMode() == QLineEdit::Password);
        record("普通版隐藏开发身份入口", Access::developmentBuild() || !startupLogin_->findChild<QPushButton *>("startupDeveloper"));
        startupLogin_->findChild<QLineEdit *>("startupLicenseCode")->setText("invalid-code");
        startupLogin_->findChild<QPushButton *>("startupSubmit")->click();
        record("无效授权保留登录状态并显示真实错误", startupLocked_ && archive_->entranceStage_ == Archive::EntranceStage::Login &&
            !startupLogin_->findChild<QLabel *>("startupStatus")->text().isEmpty());
        showStage(7);
        QKeyEvent navigate(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
        const auto category = archive_->category_;
        QApplication::sendEvent(archive_, &navigate);
        record("认证完成前工作区与档案交互入口保持登录流程", root_->currentWidget() == archive_ && category == archive_->category_ && !archive_->tools_->isVisible());
        bool actualLicense = false;
        QString testCode;
#if FBWX_DEVELOPER_BUILD
        if (!issuer.isEmpty()) testCode = DirectorLicense::issue(issuer, "启动联动隔离核验", 1);
#else
        if (!issuer.isEmpty()) testCode = QString::fromUtf8(Access::unprotect(readBytes(issuer)));
#endif
        if (!testCode.isEmpty()) {
            {
                QTemporaryDir registrationDirectory;
                Store registrationStore(registrationDirectory.path());
                CloudSession registrationCloud(registrationStore);
                registrationCloud.origin_ = cloud_->origin_;
                StartupLogin registration(registrationStore, registrationCloud, archive_);
                registration.setGeometry(archive_->loginPanelRect());
                int registeredCount = 0;
                connect(&registration, &StartupLogin::authenticated, &registration, [&] { ++registeredCount; });
                registration.setReveal(1);
                waitFrames(10);
                registration.findChild<QLineEdit *>("startupLicenseCode")->setText(testCode);
                registration.findChild<QPushButton *>("startupSubmit")->click();
                auto registrationToggle = registration.findChild<QPushButton *>("startupRegistrationToggle");
                record("有效授权后的账号页提供可操作注册入口", registrationToggle && registrationToggle->isVisible() && registrationToggle->isEnabled());
                registrationToggle->click();
                auto registrationUser = registration.findChild<QLineEdit *>("startupAccount");
                auto registrationPassword = registration.findChild<QLineEdit *>("startupPassword");
                auto registrationConfirmation = registration.findChild<QLineEdit *>("startupPasswordConfirmation");
                auto registrationSubmit = registration.findChild<QPushButton *>("startupSubmit");
                auto registrationStatus = registration.findChild<QLabel *>("startupStatus");
                record("注册表单显示密码确认与注册绑定动作", registrationConfirmation->isVisible() &&
                    registrationConfirmation->echoMode() == QLineEdit::Password && registrationSubmit->text().contains("注册并绑定"));
                auto submitRegistration = [&](const QString &user, const QString &password, const QString &confirmation) {
                    registrationUser->setText(user);
                    registrationPassword->setText(password);
                    registrationConfirmation->setText(confirmation);
                    registrationSubmit->click();
                    QElapsedTimer timer;
                    timer.start();
                    while (!registration.isEnabled() && timer.elapsed() < 5000) waitFrames(10);
                };
                submitRegistration("startup-registration-fixture", "startup-registration-password", "different-password");
                record("密码确认不一致时注册请求未派发", registrationRequests == 0 &&
                    registrationStatus->text().contains("两次输入的密码不一致") && registeredCount == 0);
                submitRegistration("不支持中文", "startup-registration-password", "startup-registration-password");
                record("注册账号格式错误在客户端显示且保留授权", registrationRequests == 0 &&
                    registrationStatus->text().contains("3–64") && registrationStore.setting("desktop-license")["code"] == testCode);
                submitRegistration("startup-registration-fixture", "short", "short");
                record("注册密码不足服务端长度要求时未派发", registrationRequests == 0 && registrationStatus->text().contains("12–256"));
                rejectRegistration = true;
                submitRegistration("startup-registration-fixture", "startup-registration-password", "startup-registration-password");
                record("重复账号错误保留注册表单与返回登录入口", registrationRequests == 1 &&
                    registrationStatus->text().contains("该账号无法注册") && registrationToggle->text().contains("返回登录") &&
                    registrationConfirmation->isVisible() && registration.isEnabled() && registeredCount == 0);
                registrationToggle->click();
                registrationToggle->click();
                record("登录注册切换保留待绑定授权和账号", registrationSubmit->text().contains("注册并绑定") &&
                    registrationUser->text() == "startup-registration-fixture" && registrationStore.setting("desktop-license")["code"] == testCode);
                rejectRegistration = false;
                registrationUnavailable = true;
                submitRegistration("startup-registration-fixture", "startup-registration-password", "startup-registration-password");
                record("注册服务失败保留真实错误且不自动重发", registrationRequests == 2 &&
                    registrationStatus->text().contains("隔离注册服务暂不可用") && registeredCount == 0 && !registrationCloud.signedIn());
                registrationUnavailable = false;
                submitRegistration("startup-registration-fixture", "startup-registration-password", "startup-registration-password");
                waitFrames(30);
                record("注册成功自动刷新账号绑定授权并仅进入一次", registrationRequests == 3 && registeredCount == 1 &&
                    registrationCloud.signedIn() && bound && registrationStore.setting("desktop-license")["binding"].toObject()["license_id"] == DirectorLicense::verify(testCode)["id"]);
                record("注册用户授权保持普通权限且密码未明文落盘", (Access::developmentBuild() || !Access::developerTools()) &&
                    !readBytes(registrationStore.root() + "/production.sqlite3").contains("startup-registration-password") &&
                    registrationPassword->text().isEmpty() && registrationConfirmation->text().isEmpty());
                registration.hide();
            }
            signedIn = false;
            bound = false;
            startupLogin_->findChild<QLineEdit *>("startupLicenseCode")->setText(testCode);
            startupLogin_->findChild<QPushButton *>("startupSubmit")->click();
            record("首次有效授权码引导账号绑定且保留登录状态", startupLocked_ &&
                startupLogin_->findChild<QStackedWidget *>("startupLoginPages")->currentIndex() == 1 && !bound);
            startupLogin_->findChild<QLineEdit *>("startupAccount")->setText("startup-fixture");
            startupLogin_->findChild<QLineEdit *>("startupPassword")->setText("startup-fixture-password");
            startupLogin_->findChild<QPushButton *>("startupSubmit")->click();
            QElapsedTimer bindingTimer;
            bindingTimer.start();
            while (archive_->entranceStage_ == Archive::EntranceStage::Login && bindingTimer.elapsed() < 5000) waitFrames(10);
            actualLicense = archive_->entranceStage_ == Archive::EntranceStage::Entering;
            record("真实签发授权码登录并绑定后触发进入档案动画", actualLicense && bound &&
                store_.setting("desktop-license")["binding"].toObject()["account_id"] == "startup-account" &&
                store_.setting("desktop-license")["binding"].toObject()["owner_scope"] == "0123456789abcdef0123456789abcdef");
            record("授权码以系统加密形式保存", !readBytes(store_.root() + "/production.sqlite3").contains(testCode.toUtf8()) &&
                store_.setting("desktop-license")["code"] == testCode);
            record("普通授权保持开发权限由实际身份控制", Access::developmentBuild() || !Access::developerTools());
        }
        if (!actualLicense) archive_->enterHome();
        archive_->entranceMotion_.stop();
        seek(.2, "06-login-fade");
        record("认证后直接淡出登录层并显现首页", archive_->entranceVertices_.size() == 6 && archive_->entranceLoginOpacity_ < 1 && archive_->entranceLoginOpacity_ > 0 && !archive_->tools_->isVisible());
        const auto originalSize = size();
        resize(1280,800);
        waitFrames(60);
        record("淡出中改变窗口大小仍保持背景与登录层对齐", !archive_->entranceVertices_.isEmpty() &&
            std::abs(archive_->entranceVertices_[2].x - archive_->width()) < .1 && startupLogin_->geometry() == archive_->loginPanelRect());
        resize(originalSize);
        waitFrames(60);
        seek(.42, "07-menus-first");
        const bool firstVisible = archive_->inspector_->isVisible();
        const bool laterHidden = !archive_->connection_->isVisible();
        record("菜单按独立延迟依次出现", firstVisible && laterHidden);
        seek(.8, "08-menus-later");
        record("菜单文字淡入与位置弹性过渡同步", archive_->tools_->isVisible() &&
            qobject_cast<QGraphicsOpacityEffect *>(archive_->tools_->graphicsEffect()) != nullptr);
        seek(1, "09-home");
        record("登录完成后进入导演档案首页", !startupLocked_ && !startupLogin_->isVisible() &&
            root_->currentWidget() == archive_ && !agentWorkbench_);
        record("导演档案可直接操作且无通用工作区入口",
            !findChild<QWidget *>("archiveAgentEntry") && !findChild<QWidget *>("directorAgentEntry") &&
            archive_->tools_->isVisible() && archive_->tools_->isEnabled());
        record("动画完成后移除淡入合成效果", archive_->tools_->graphicsEffect() == nullptr && archive_->entranceMotion_.state() == QAbstractAnimation::Stopped);
        if (QApplication::arguments().contains("--record-startup")) {
            const auto frames = directory + "/preview-frames";
            QDir().mkpath(frames);
            int frame = 0;
            auto capture = [&] {
                QApplication::processEvents();
                grab().toImage().scaled(960, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                    .save(frames + QString("/%1.jpg").arg(frame++, 4, 10, QChar('0')), "JPEG", 91);
            };
            startupLogin_->findChild<QLineEdit *>("startupLicenseCode")->clear();
            startupLogin_->findChild<QLabel *>("startupStatus")->clear();
            startStartup();
            archive_->entranceMotion_.stop();
            for (int index = 0; index < 24; ++index) capture();
            bool replayAuthenticated = false;
            if (actualLicense) {
                startupLogin_->findChild<QLineEdit *>("startupLicenseCode")->setText(testCode);
                startupLogin_->findChild<QPushButton *>("startupSubmit")->click();
                replayAuthenticated = archive_->entranceStage_ == Archive::EntranceStage::Entering;
            }
            if (!replayAuthenticated) archive_->enterHome();
            archive_->entranceMotion_.stop();
            for (int index = 0; index <= 22; ++index) { archive_->applyEntranceProgress(index / 22.); capture(); }
            for (int index = 0; index < 24; ++index) capture();
            record("预览逐帧取自同一原生模型与界面时间线", frame == 71, {{"frames", frame}, {"fps", 30}, {"source", "native rendered deterministic timeline"}});
        }
        for (const auto &size : QList<QSize>{{1024,700},{1440,940},{1920,1080}}) {
            resize(size);
            startStartup();
            archive_->entranceMotion_.stop();
            archive_->applyEntranceProgress(1);
            waitFrames(60);
            startupLogin_->findChild<QPushButton *>("startupAccountTab")->click();
            QApplication::processEvents();
            bool contained = archive_->rect().contains(startupLogin_->geometry());
            for (auto field : startupLogin_->findChildren<QLineEdit *>()) {
                if (!field->isVisible()) continue;
                contained = contained && startupLogin_->rect().contains(QRect(field->mapTo(startupLogin_, QPoint()), field->size())) &&
                    field->height() >= field->sizeHint().height();
            }
            for (auto button : startupLogin_->findChildren<QPushButton *>()) {
                if (button->isVisible()) contained = contained && startupLogin_->rect().contains(QRect(button->mapTo(startupLogin_, QPoint()), button->size()));
            }
            record(QString("登录窗口与输入文字完整 %1×%2").arg(size.width()).arg(size.height()), contained);
            grab().save(directory + QString("/login-%1x%2.png").arg(size.width()).arg(size.height()));
            {
                startupLogin_->hide();
                QWidget backgroundProbe(archive_);
                auto probePalette = backgroundProbe.palette();
                probePalette.setColor(QPalette::Window, Qt::magenta);
                backgroundProbe.setPalette(probePalette);
                backgroundProbe.setAutoFillBackground(true);
                const auto panel = archive_->loginPanelRect();
                backgroundProbe.setGeometry(panel.x() + 10, panel.y() + 10, 8, panel.height() - 20);
                backgroundProbe.show();
                QTemporaryDir formDirectory;
                Store formStore(formDirectory.path());
                CloudSession formCloud(formStore);
                formCloud.origin_ = cloud_->origin_;
                StartupLogin form(formStore, formCloud, archive_);
                form.setGeometry(archive_->loginPanelRect());
                form.setReveal(1);
                form.findChild<QPushButton *>("startupAccountTab")->click();
                form.findChild<QPushButton *>("startupRegistrationToggle")->click();
                waitFrames(20);
                for (auto field : form.findChildren<QLineEdit *>()) field->clearFocus();
                const auto beforeModeSwitch = form.grab().toImage();
                form.findChild<QPushButton *>("startupRegistrationToggle")->click();
                form.findChild<QPushButton *>("startupRegistrationToggle")->click();
                waitFrames(20);
                for (auto field : form.findChildren<QLineEdit *>()) field->clearFocus();
                const auto afterModeSwitch = form.grab().toImage();
                const auto wholeWindow = grab().toImage();
                const auto probePosition = form.mapTo(this, QPoint(14, 14));
                const auto ratio = wholeWindow.devicePixelRatio();
                const bool opaqueCard = wholeWindow.pixelColor(qRound(probePosition.x() * ratio),
                    qRound(probePosition.y() * ratio)) == QColor("#f8f5ec");
                record(QString("注册卡片背景覆盖下层像素 %1×%2").arg(size.width()).arg(size.height()), opaqueCard);
                record(QString("登录注册切换后整张卡片重绘一致 %1×%2").arg(size.width()).arg(size.height()),
                    !beforeModeSwitch.isNull() && beforeModeSwitch == afterModeSwitch);
                beforeModeSwitch.save(directory + QString("/registration-redraw-before-%1x%2.png").arg(size.width()).arg(size.height()));
                afterModeSwitch.save(directory + QString("/registration-redraw-after-%1x%2.png").arg(size.width()).arg(size.height()));
                bool registrationContained = archive_->rect().contains(form.geometry());
                for (auto field : form.findChildren<QLineEdit *>()) {
                    if (field->isVisible()) registrationContained &= form.rect().contains(QRect(field->mapTo(&form, QPoint()), field->size())) &&
                        field->height() >= field->sizeHint().height();
                }
                for (auto button : form.findChildren<QPushButton *>()) {
                    if (button->isVisible()) registrationContained &= form.rect().contains(QRect(button->mapTo(&form, QPoint()), button->size()));
                }
                record(QString("注册窗口确认密码和入口完整 %1×%2").arg(size.width()).arg(size.height()), registrationContained &&
                    form.findChild<QLineEdit *>("startupPasswordConfirmation")->isVisible());
                grab().save(directory + QString("/registration-%1x%2.png").arg(size.width()).arg(size.height()));
                form.hide();
            }
            startupLogin_->findChild<QPushButton *>("startupCodeTab")->click();
        }
        resize(1440,940);
        archive_->profiling = true;
        archive_->profilePaintTimes.clear();
        archive_->profileBuildMs.clear();
        archive_->profileClock.restart();
        startStartup();
        waitFrames(200);
        record("静态登录期间模型动画驱动保持空闲", archive_->entranceMotion_.state() == QAbstractAnimation::Stopped &&
            archive_->profilePaintTimes.isEmpty() && archive_->entranceStage_ == Archive::EntranceStage::Login);
        archive_->enterHome();
        waitFrames(1050);
        performance = frameStats(archive_->profilePaintTimes, screen()->refreshRate(), archive_->renderer_);
        performance["measured_phase"] = "login_fade";
        performance["static_login"] = true;
        record("登录后淡出及菜单依次出现保持刷新节奏", performance["application_fps"].toDouble() >= qMin(90., screen()->refreshRate() * .8), performance);
        record("真实时间线完成后停止持续重绘", !archive_->entranceLocked() &&
            archive_->entranceMotion_.state() == QAbstractAnimation::Stopped && !startupLocked_);
        archive_->profiling = false;
        if (actualLicense) {
            StartupLogin restored(store_, *cloud_, this);
            int restoredCount = 0;
            connect(&restored, &StartupLogin::authenticated, &restored, [&] { ++restoredCount; });
            restored.setReveal(1);
            QElapsedTimer restoreTimer;
            restoreTimer.start();
            while (!restoredCount && restoreTimer.elapsed() < 5000) waitFrames(10);
            restored.setReveal(.5);
            restored.setReveal(1);
            waitFrames(60);
            record("绑定后的加密会话自动登录且仅触发一次进入", restoredCount == 1 && cloud_->signedIn() &&
                store_.setting("desktop-license")["binding"].toObject()["account_id"] == "startup-account");
            restored.hide();
            signedIn = false;
            StartupLogin expired(store_, *cloud_, this);
            int expiredCount = 0;
            connect(&expired, &StartupLogin::authenticated, &expired, [&] { ++expiredCount; });
            expired.setReveal(1);
            restoreTimer.restart();
            auto expiredStatus = expired.findChild<QLabel *>("startupStatus");
            do { waitFrames(10); }
            while (!expiredStatus->text().contains("重新登录") && restoreTimer.elapsed() < 5000);
            record("过期会话保留登录窗口并清理失效凭据", expiredCount == 0 && expired.isEnabled() &&
                expiredStatus->text().contains("重新登录") && !cloud_->signedIn() &&
                store_.setting("canvas-session")["cookies"].toString().isEmpty());
            expired.hide();
            QTemporaryDir retryDirectory;
            Store retryStore(retryDirectory.path());
            CloudSession retryCloud(retryStore);
            retryCloud.origin_ = cloud_->origin_;
            StartupLogin retry(retryStore, retryCloud, this);
            int retryCount = 0;
            connect(&retry, &StartupLogin::authenticated, &retry, [&] { ++retryCount; });
            retry.setReveal(1);
            waitFrames(10);
            bound = false;
            rejectBinding = true;
            retry.findChild<QLineEdit *>("startupLicenseCode")->setText(testCode);
            retry.findChild<QPushButton *>("startupSubmit")->click();
            retry.findChild<QLineEdit *>("startupAccount")->setText("startup-fixture");
            retry.findChild<QLineEdit *>("startupPassword")->setText("startup-fixture-password");
            retry.findChild<QPushButton *>("startupSubmit")->click();
            restoreTimer.restart();
            const auto retryStatus = retry.findChild<QLabel *>("startupStatus");
            do { waitFrames(10); }
            while (!retryStatus->text().contains("绑定暂不可用") && restoreTimer.elapsed() < 5000);
            record("授权绑定失败仍保留有效账号与登录表单", retryCount == 0 && retryCloud.signedIn() && retry.isEnabled() &&
                retryStatus->text().contains("绑定暂不可用"));
            retry.findChild<QPushButton *>("startupAccountTab")->click();
            retry.findChild<QPushButton *>("startupRegistrationToggle")->click();
            retry.findChild<QPushButton *>("startupRegistrationToggle")->click();
            retry.findChild<QLineEdit *>("startupAccount")->clear();
            record("绑定失败后切换登录注册仍保留待绑定授权", retry.findChild<QPushButton *>("startupSubmit")->text().contains("登录并绑定"));
            rejectBinding = false;
            retry.findChild<QPushButton *>("startupSubmit")->click();
            restoreTimer.restart();
            while (!retryCount && restoreTimer.elapsed() < 5000) waitFrames(10);
            record("绑定恢复后沿原授权重试成功进入", retryCount == 1 &&
                retryStore.setting("desktop-license")["binding"].toObject()["account_id"] == "startup-account");
            retry.hide();
            const auto testBindingReadback = [&](bool prebound) {
                bound = prebound;
                loseBindingReceipt = !prebound;
                const int before = bindingRequests;
                QTemporaryDir directory;
                Store localStore(directory.path());
                CloudSession localCloud(localStore);
                localCloud.origin_ = cloud_->origin_;
                StartupLogin login(localStore, localCloud, this);
                int entered = 0;
                connect(&login, &StartupLogin::authenticated, &login, [&] { ++entered; });
                login.setReveal(1);
                waitFrames(10);
                auto submit = login.findChild<QPushButton *>("startupSubmit");
                login.findChild<QLineEdit *>("startupLicenseCode")->setText(testCode);
                submit->click();
                login.findChild<QLineEdit *>("startupAccount")->setText("startup-fixture");
                login.findChild<QLineEdit *>("startupPassword")->setText("startup-fixture-password");
                submit->click();
                restoreTimer.restart();
                while (!entered && restoreTimer.elapsed() < 5000) waitFrames(10);
                const auto saved = localStore.setting("desktop-license")["binding"].toObject();
                const auto expected = DirectorLicense::verify(testCode);
                record(prebound ? "已绑定授权从账号读取并进入，无重复绑定请求" : "绑定提交后回执异常，以原结果核对进入，仅一次提交",
                    entered == 1 && saved["account_id"] == "startup-account" && saved["license_id"] == expected["id"] &&
                    bindingRequests - before == (prebound ? 0 : 1));
                loseBindingReceipt = false;
            };
            testBindingReadback(true);
            testBindingReadback(false);
        }
    } catch (const std::exception &error) {
        record("启动联动异常", false, {{"error", QString::fromUtf8(error.what())}});
    }
    const auto failures = std::count_if(checks.begin(), checks.end(), [](const QJsonValue &value) { return !value.toObject()["passed"].toBool(); });
    writeBytes(directory + "/startup-tests.json", json(Object{{"version", QCoreApplication::applicationVersion()}, {"checks", checks}, {"failures", int(failures)},
        {"performance", performance}, {"scope", "isolated native startup animation, account registration, authorization and layout regression"}}, true));
    QApplication::exit(failures ? 1 : 0);
}
