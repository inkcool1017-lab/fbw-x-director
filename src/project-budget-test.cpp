#include "project-budget.h"
#include "window.h"
#include "model-selection.h"
#include "production-overview.h"
#include "workspace-permissions.h"
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <cmath>
#include <windows.h>

namespace {
void need(bool valid, const QString &message) { if (!valid) throw Failure(message); }
void until(const std::function<bool()> &ready, int timeout = 4000) {
    QElapsedTimer timer; timer.start();
    while (!ready() && timer.elapsed() < timeout) { QCoreApplication::processEvents(QEventLoop::AllEvents, 20); QThread::msleep(2); }
    need(ready(), "本地预算测试等待超时");
}
Object budget(const QString &currency, QJsonValue limit = QJsonValue(QJsonValue::Null), int revision = 0, bool enabled = false, qint64 used = 0, qint64 reserved = 0) {
    const qint64 remaining = limit.isNull() ? -used - reserved : qint64(limit.toDouble()) - used - reserved;
    return {{"currency", currency}, {"configured", !limit.isNull()}, {"limit_amount_micros", limit}, {"enabled", enabled}, {"revision", revision},
        {"metered_amount_micros", double(used)}, {"committed_amount_micros", double(used)}, {"reserved_amount_micros", double(reserved)},
        {"remaining_amount_micros", double(remaining)}, {"available_amount_micros", double(enabled ? qMax<qint64>(remaining, 0) : 0)}};
}
class BudgetServer {
  public:
    QTcpServer server;
    Object rows{{"CNY", budget("CNY")}, {"USD", budget("USD")}};
    Object directorConfig{{"schema", "desktop-director-config/1"}, {"configured", true},
        {"model_label", "测试导演"}, {"currency", "CNY"}};
    QMap<QString, Object> receipts;
    Array requests;
    int gets = 0, posts = 0, applies = 0;
    int configGets = 0, configStatus = 200;
    QList<int> configStatuses;
    int configBodyBytes = 0;
    bool delayNextConfig = false;
    QList<std::function<void()>> delayedConfigs;
    bool authenticated = false, disconnectAfterApply = false, badProject = false;
    explicit BudgetServer() {
        need(server.listen(QHostAddress::LocalHost), "本地预算服务无法启动");
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (auto socket = server.nextPendingConnection()) {
                auto bytes = std::make_shared<QByteArray>();
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, bytes] {
                    *bytes += socket->readAll(); const int split = bytes->indexOf("\r\n\r\n"); if (split < 0) return;
                    const auto headers = bytes->left(split); const auto lengthMatch = QRegularExpression("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption).match(QString::fromLatin1(headers));
                    const int length = lengthMatch.hasMatch() ? lengthMatch.captured(1).toInt() : 0; if (bytes->size() < split + 4 + length) return;
                    const auto path = headers.split(' ').value(1), method = headers.split(' ').value(0);
                    const auto input = QJsonDocument::fromJson(bytes->mid(split + 4, length)).object();
                    int status = 200; Object response; QByteArray extra; bool delayResponse = false;
                    if (path == "/api/auth/login") { authenticated = input["password"] == "synthetic-password"; extra = "Set-Cookie: synthetic-budget=owner; Path=/; HttpOnly\r\n"; response["ok"] = true; }
                    else if (!authenticated || !headers.contains("synthetic-budget=owner")) { status = 401; response["error"] = "请登录"; }
                    else if (path == "/api/account") response = {{"draft_scope", "synthetic-budget-owner"}, {"display_name", "隔离预算账号"}};
                    else if (path == "/api/desktop/capabilities") response = {{"authenticated", true}, {"capabilities", Array{}}};
                    else if (path == "/api/desktop/media/catalog") response = {{"models", Array{}}};
                    else if (path == "/api/desktop/director/config") {
                        ++configGets; status = configStatuses.isEmpty() ? configStatus : configStatuses.takeFirst();
                        configBodyBytes += length;
                        response = status == 200 ? directorConfig : Object{{"error", "导演引擎暂不可用，请稍后重试"}};
                        delayResponse = delayNextConfig; delayNextConfig = false;
                    }
                    else if (path.startsWith("/api/desktop/projects/") && path.endsWith("/budget")) {
                        const auto project = QString::fromLatin1(path).split('/').value(4);
                        if (method == "GET") { ++gets; response = {{"schema", "desktop-project-budgets/1"}, {"project_id", badProject ? QString("wrong-project") : project}, {"budgets", Array{rows["CNY"], rows["USD"]}}}; }
                        else {
                            ++posts; requests.append(input); const auto currency = input["currency"].toString(); auto current = rows[currency].toObject(); const auto key = input["request_id"].toString();
                            if (receipts.contains(key)) {
                                response = receipts[key];
                                if (response["request"] != input) { status = 409; response = {{"error", "原请求内容不一致"}, {"code", "API_BUDGET_REQUEST_CONFLICT"}}; }
                                else { response.remove("request"); response["budget"] = current; response["replayed"] = true; }
                            } else if (input["expected_revision"] != current["revision"] || input["expected_limit_amount_micros"] != current["limit_amount_micros"]) {
                                status = 409; response = {{"error", "预算已在另一处更新"}, {"code", "API_BUDGET_CONFLICT"}, {"current", current}};
                            } else {
                                current = budget(currency, input["limit_amount_micros"], current["revision"].toInt() + 1, input["enabled"].toBool(), qint64(current["metered_amount_micros"].toDouble()), qint64(current["reserved_amount_micros"].toDouble()));
                                rows[currency] = current; ++applies;
                                const Object applied{{"limit_amount_micros", input["limit_amount_micros"]}, {"enabled", input["enabled"]}, {"revision", current["revision"]}};
                                response = {{"project_id", project}, {"request_id", key}, {"currency", currency}, {"budget", current}, {"applied", applied}, {"replayed", false}};
                                auto saved = response; saved["request"] = input; receipts[key] = saved;
                                if (disconnectAfterApply) { disconnectAfterApply = false; status = 503; response = {{"error", "保存结果待核对"}}; }
                            }
                        }
                    } else { status = 404; response["error"] = "未知测试路径"; }
                    auto sendResponse = [target = QPointer<QTcpSocket>(socket), response, status, extra] {
                        if (!target) return;
                        const auto body = json(response);
                        target->write("HTTP/1.1 " + QByteArray::number(status) + " Test\r\nContent-Type: application/json\r\n" + extra + "Content-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                        target->disconnectFromHost();
                    };
                    if (delayResponse) delayedConfigs.append(sendResponse);
                    else sendResponse();
                });
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    QUrl origin() const { return QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort())); }
};
Object await(const std::function<void(CloudSession::Done)> &invoke, int timeout = 4000) {
    auto response = std::make_shared<Object>(); auto done = std::make_shared<bool>(false);
    invoke([response, done](QJsonValue value, QString error, int status) { *response = {{"value", value}, {"error", error}, {"status", status}}; *done = true; });
    until([&] { return *done; }, timeout); return *response;
}
}

Array projectBudgetTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &body) {
        writeBytes(appRoot + "/acceptance/project-budget-tests.json", json(Object{{"running", name}, {"checks", checks}}, true));
        try { body(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    QTemporaryDir temporary; Store store(temporary.path() + "/data"); BudgetServer server; CloudSession cloud(store); cloud.origin_ = server.origin();
    test("导演币种仅接受已就绪服务配置并安全显示名称", [&] {
        for (const auto &currency : {QString("CNY"), QString("USD")}) {
            auto config = server.directorConfig; config["currency"] = currency;
            need(ProjectBudget::validateDirectorConfig(config)["currency"] == currency, "导演原币种改变");
        }
        for (const auto &key : {"schema", "configured", "currency", "model_label"}) {
            auto invalid = server.directorConfig; invalid.remove(key);
            bool rejected = false;
            try { ProjectBudget::validateDirectorConfig(invalid); } catch (const Failure &) { rejected = true; }
            need(rejected, "不完整导演配置通过验证");
        }
        for (const auto &change : Array{Object{{"configured", false}}, Object{{"configured", "true"}}, Object{{"currency", "EUR"}}, Object{{"currency", "usd"}}}) {
            auto invalid = server.directorConfig;
            const auto fields = change.toObject();
            for (auto field = fields.begin(); field != fields.end(); ++field) invalid[field.key()] = field.value();
            bool rejected = false;
            try { ProjectBudget::validateDirectorConfig(invalid); } catch (const Failure &) { rejected = true; }
            need(rejected, "不可用导演或未知币种通过验证");
        }
        auto config = server.directorConfig; config["model_label"] = "<img src=fixture>";
        need(ProjectBudget::validateDirectorConfig(config)["model_label"] == "导演引擎", "导演名称可注入富文本");
        const auto fixtureOrigin = server.origin().toString();
        config["model_label"] = "Claude · " + fixtureOrigin + "/private";
        need(!ProjectBudget::validateDirectorConfig(config)["model_label"].toString().contains(fixtureOrigin), "服务地址通过模型名称外露");
        config["model_label"] = "Sonnet 5.5";
        config.remove("orchestration");
        config[WorkspacePermissions::capability] = WorkspacePermissions::capabilityVersion;
        need(!ProjectBudget::validateDirectorConfig(config).contains(WorkspacePermissions::capability), "旧编排错误启用文档能力");
        config["orchestration"] = "harness-v1";
        need(ProjectBudget::validateDirectorConfig(config).value(WorkspacePermissions::capability) ==
            WorkspacePermissions::capabilityVersion, "共享导演文档能力未传给聊天入口");
        config[WorkspacePermissions::capability] = "future-version";
        need(!ProjectBudget::validateDirectorConfig(config).contains(WorkspacePermissions::capability), "未识别的文档能力不应阻塞旧工具或启用新工具");
    });
    test("项目预算十进制金额微单位安全整数完整往返", [&] {
        for (const auto &text : {QString("0"), QString("0.000001"), QString("1.000001"), QString("9007199254.740991")})
            need(ProjectBudget::parseAmount(ProjectBudget::decimalAmount(ProjectBudget::parseAmount(text))) == ProjectBudget::parseAmount(text), "精确金额往返失真");
        for (const auto &text : {"-1", "1e3", "NaN", "1.0000001", "9007199254.740992", "99999999999"}) {
            bool rejected = false; try { ProjectBudget::parseAmount(text); } catch (const Failure &) { rejected = true; } need(rejected, "非法金额被接受");
        }
    });
    test("兼容GET读取服务器全量费用且旧零上限不成为权限", [&] {
        const auto login = await([&](auto done) { cloud.login("fixture", "synthetic-password", &cloud, done); }); need(login["error"].toString().isEmpty(), "隔离账号登录失败");
        server.rows["CNY"] = budget("CNY", 0, 8, false, 200, 50);
        auto usd = budget("USD", QJsonValue::Null, 9, false, 1390430, 0);
        usd["released_amount_micros"] = 230; usd["actual_charge_micros"] = QJsonValue::Null; server.rows["USD"] = usd;
        const auto response = await([&](auto done) { cloud.projectBudgets("project", &cloud, done); });
        need(response["error"].toString().isEmpty() && response["value"].toObject()["budgets"].toArray().size() == 2 && server.gets == 1, "原币费用读取失败");
        need(ProjectBudget::row(cloud.cachedProjectBudgets("project"), "USD") == usd && server.posts == 0, "真实计量/释放/null被改写或发起预算POST");
    });
    test("服务器分币种账目若携带错误project_id必须拒绝", [&] {
        auto wrong = cloud.cachedProjectBudgets("project"); auto rows = wrong.value("budgets").toArray();
        auto row = rows[0].toObject(); row["project_id"] = "another-project"; rows[0] = row; wrong["budgets"] = rows;
        bool denied = false; try { ProjectBudget::validateSnapshot(wrong, "project"); } catch (const Failure &) { denied = true; }
        need(denied, "跨项目币种账目被错误采用");
    });
    ProjectBudgetPanel panel(cloud, "project", nullptr, {}, true); panel.setAttribute(Qt::WA_ShowWithoutActivating); panel.setAttribute(Qt::WA_DontShowOnScreen); panel.show();
    test("只读费用面板无项目预算金额保存启停入口且unknown不伪造零", [&] {
        need(!panel.findChild<QLineEdit *>("budgetAmount") && !panel.findChild<QCheckBox *>("budgetEnabled") &&
             !panel.findChild<QPushButton *>("saveProjectBudget") && !panel.findChild<QPushButton *>("pauseProjectBudget"), "仍暴露项目预算配置入口");
        auto table = panel.findChild<QTableWidget *>("projectUsageTable");
        need(table && table->columnCount() == 7 && table->item(1, 1)->text() == "US$1.39043" && table->item(1, 4)->text() == "US$0.00023" &&
             table->item(1, 5)->text() == "待核对" && server.posts == 0, "服务器全项目账目缺失、实际扣费null显示为零或触发预算设置");
        auto actual = server.rows.value("USD").toObject(); actual["actual_charge_micros"] = 50000; actual["refund_amount_micros"] = 100;
        server.rows["USD"] = actual; panel.refresh();
        until([&] { return table->item(1, 5)->text() == "US$0.05"; });
        need(table->item(1, 6)->text() == "US$0.0001", "真实已确认扣费/退款微单位被忽略或换算失真");
        const auto status = panel.findChild<QLabel *>("projectUsageStatus");
        need(status && status->text().startsWith("按项目记录用量") && !status->text().contains("逐批"),
            "费用面板仍把费用记录描述为制作审批");
    });
    test("退休预算setter本地410且不恢复或删除旧pending与政策数据", [&] {
        const auto owner = store.setting("canvas-session")["account_id"].toString();
        const auto oldKey = "project-budget-pending/" + owner + "/project/CNY";
        const Object historical{{"account_id", owner}, {"project_id", "project"}, {"request", Object{{"limit_amount_micros", 0}, {"enabled", false}}}};
        store.setSetting(oldKey, historical); store.setSetting("production-budget-snapshot-project-CNY", {{"historical", true}});
        const int reads = server.gets, writes = server.posts;
        const auto response = await([&](auto done) { cloud.setProjectBudget("project", {{"limit_amount_micros", 6000000}, {"enabled", true}}, &cloud, done); });
        need(response["status"] == 410 && !response["error"].toString().isEmpty() && server.gets == reads && server.posts == writes &&
             cloud.pendingProjectBudget("project", "CNY").isEmpty() && store.setting(oldKey) == historical &&
             store.setting("production-budget-snapshot-project-CNY")["historical"] == true, "退休setter仍发网络、复活旧预算请求或删除历史数据");
    });
    test("费用缓存按账号与epoch隔离且离线错误不冒称全量零费用", [&] {
        need(!cloud.cachedProjectBudgets("project").isEmpty() && cloud.cachedProjectBudgets("other-project").isEmpty(), "费用缓存跨项目");
        const auto original = store.setting("canvas-session"); auto changed = original; changed["account_id"] = "different-owner";
        store.setSetting("canvas-session", changed); need(cloud.cachedProjectBudgets("project").isEmpty(), "费用缓存跨账号");
        changed["account_id"] = original["account_id"]; changed["identity_epoch"] = "other-epoch"; store.setSetting("canvas-session", changed);
        need(cloud.cachedProjectBudgets("project").isEmpty(), "费用缓存跨epoch"); store.setSetting("canvas-session", original);
        server.badProject = true; const auto bad = await([&](auto done) { cloud.projectBudgets("project", &cloud, done); }); server.badProject = false;
        need(!bad["error"].toString().isEmpty(), "错误项目回执仍采用");
        const auto origin = cloud.origin_; cloud.origin_ = QUrl("http://127.0.0.1:1"); const auto before = Access::testNetworkAudit();
        const auto offline = await([&](auto done) { cloud.projectBudgets("project", &cloud, done); }, 24000); cloud.origin_ = origin;
        need(!offline["error"].toString().isEmpty() && Access::testNetworkAudit()["external_factory_starts"] == before["external_factory_starts"], "离线费用查询调用真实出站");
    });
    panel.hide();
    test("未设上限直接发送且历史暂停额度不会拦住连续聊天", [&] {
        BudgetServer recordsServer;
        recordsServer.directorConfig["currency"] = "USD";
        recordsServer.directorConfig["model_label"] = "Claude 测试导演";
        QTemporaryDir windowRoot;
        { Store setup(windowRoot.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(windowRoot.path(), appRoot, skillRoot);
        window.cloud_->origin_ = recordsServer.origin(); window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login["error"].toString().isEmpty(), "正常发送入口登录失败");
        until([&] { return window.directorConfig_["currency"] == "USD"; });
        const auto project = window.store_.create("仅记录费用正常发送入口"); window.loadProject(project["id"].toString());
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.root_->setCurrentWidget(window.workspace_); window.show();
        QCoreApplication::processEvents();
        BOOL clientAnimations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &clientAnimations, 0);
        const bool animate = clientAnimations;
        window.composer_->setPlainText("保留我的原消息与附件");
        const auto file = windowRoot.path() + "/brief.txt"; writeBytes(file, "synthetic attachment");
        const auto medium = window.store_.ingest(project["id"].toString(), file, {{"kind", "document"}, {"name", "brief.txt"}});
        window.attachments_ = Array{medium["id"]}; window.renderAttachments();
        const int configCount = recordsServer.configGets;
        recordsServer.delayNextConfig = true;
        window.sendMessage(); window.sendMessage();
        until([&] { return recordsServer.delayedConfigs.size() == 1; });
        QLabel *activity = nullptr;
        QTimer *activityTimer = nullptr;
        auto findActivity = [&] {
            QCoreApplication::processEvents();
            auto panel = window.messages_->parentWidget();
            activity = panel->findChild<QLabel *>("directorActivity");
            activityTimer = panel->findChild<QTimer *>("directorActivityTimer");
            need(activity && activityTimer, "当前聊天面板缺少导演动态提示");
        };
        findActivity();
        auto captureActivity = [&](const QString &phase) {
            const auto output = qEnvironmentVariable("FBWX_ACTIVITY_QA_DIR");
            if (output.isEmpty()) return;
            need(QDir().mkpath(output), "动态提示截图目录无法创建");
            need(window.grab().save(output + "/" + phase + "-window.png"), "动态提示整窗截图无法保存");
            for (int frame = 0; frame < 3; ++frame) {
                need(activity->grab().save(output + "/" + phase + "-activity-" + QString::number(frame) + ".png"),
                    "动态提示帧截图无法保存");
                if (frame < 2) {
                    QEventLoop wait;
                    QTimer::singleShot(120, &wait, &QEventLoop::quit); wait.exec();
                }
            }
        };
        need(activity && activityTimer && activity->property("busy").toBool() &&
            activity->property("animationActive").toBool() == animate && activityTimer->isActive() == animate &&
            activity->text().contains("连接") && !window.send_->isEnabled(), "发送等待未显示动态连接状态");
        captureActivity("connecting");
        auto releaseConfig = recordsServer.delayedConfigs.takeFirst(); releaseConfig();
        until([&] { return !window.budgetCheck_; });
        auto jobs = window.store_.jobs(project["id"].toString());
        need(jobs.size() == 1 && recordsServer.configGets == configCount + 1 && recordsServer.gets == 0 && recordsServer.posts == 0,
            "未设上限阻断发送、重复入队或新增了预算读写");
        const auto payload = jobs.first().toObject()["payload"].toObject();
        need(payload["text"] == "保留我的原消息与附件" && payload["attachments"] == Array{medium["id"]} &&
            payload["model"] == "Claude 测试导演" && window.composer_->toPlainText().isEmpty() && window.attachments_.isEmpty(),
            "直接发送改变了消息、附件、实际导演或成功清理状态");
        auto running = jobs.first().toObject(); running["status"] = "running"; window.store_.putJob(running); window.refresh(true);
        findActivity();
        need(activity->property("busy").toBool() && activity->property("animationActive").toBool() == animate &&
            activityTimer->isActive() == animate && activity->text().contains("思考"), "运行任务未显示动态导演思考状态");
        captureActivity("thinking");
        running["status"] = "queued"; window.store_.putJob(running);
        for (const auto &value : jobs) window.engine_.cancel(value.toObject()["id"].toString());
        window.refresh(true);
        findActivity();
        need(!activity->property("busy").toBool() && !activityTimer->isActive(), "停止任务后动态提示仍在运行");
        recordsServer.rows["CNY"] = budget("CNY", 100, 1, false, 200, 50);
        recordsServer.rows["USD"] = budget("USD", 0, 1, false);
        const auto legacy = await([&](auto done) { window.cloud_->projectBudgets(project["id"].toString(), &window, done); });
        need(legacy["error"].toString().isEmpty(), "历史费用策略夹具未读入");
        const int reads = recordsServer.gets, posts = recordsServer.posts;
        window.composer_->setPlainText("继续下一条消息"); window.sendMessage();
        until([&] { return !window.budgetCheck_; });
        jobs = window.store_.jobs(project["id"].toString());
        need(jobs.size() == 2 && recordsServer.gets == reads && recordsServer.posts == posts,
            "历史零额或暂停策略仍拦截聊天、申请设置上限或重复读取");
        for (const auto &value : jobs) {
            auto completed = value.toObject(); completed["status"] = "succeeded"; window.store_.putJob(completed);
        }
        window.refresh(true);
        findActivity();
        need(!activity->property("busy").toBool() && !activityTimer->isActive(), "任务完成后动态提示仍在运行");
        bool inspected = false, budgetControls = true;
        QTimer close; close.setInterval(5);
        QObject::connect(&close, &QTimer::timeout, &window, [&] {
            for (auto widget : QApplication::topLevelWidgets()) if (widget->objectName() == "billingDialog") {
                inspected = true;
                budgetControls = widget->findChild<QWidget *>("projectBudgetPanel") ||
                    widget->findChild<QWidget *>("budgetAuthorizationNotice") || widget->findChild<QWidget *>("saveProjectBudget");
                close.stop(); qobject_cast<QDialog *>(widget)->reject();
            }
        });
        close.start(); const auto approved = window.billingDetails("USD"); close.stop();
        need(inspected && !budgetControls && !approved && recordsServer.posts == posts,
            "正式费用窗口仍提供上限授权控件或关闭时产生授权写请求");
    });
    test("制作总览由真实项目数据驱动，场次选择与阶段跳转保留上下文", [&] {
        QTemporaryDir root;
        Window window(root.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        auto project = window.store_.create("制作总览验收", "雨夜，一人到站，另一人等待。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(window.store_, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        project = window.store_.save(pid, project["revision"].toInt(), {
            {"scenes", Array{Object{{"id", "arrival"}, {"title", "雨夜到站"}, {"duration", 6}},
                Object{{"id", "wait"}, {"title", "站台等候"}, {"duration", 12}}}},
            {"shots", Array{Object{{"id", "first-shot"}, {"title", "车门打开"}, {"scene_id", "arrival"}, {"duration", 6}}}}
        }, "制作总览夹具");
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        window.showStage(8);
        auto matrix = window.findChild<QTreeWidget *>("productionOverviewMatrix");
        auto detail = window.findChild<QLabel *>("productionOverviewDetail");
        need(matrix && detail && matrix->topLevelItemCount() == 2 && matrix->topLevelItem(0)->text(0) == "雨夜到站" &&
            matrix->topLevelItem(0)->text(2) == "1 个文字镜头" && matrix->topLevelItem(1)->text(2) == "待拆镜" &&
            window.findChild<QWidget *>("composerWrap")->isHidden(), "真实场次、镜头计数或模式切换错误");
        matrix->setCurrentItem(matrix->topLevelItem(1), 2, QItemSelectionModel::ClearAndSelect);
        need(detail->text().contains("还没有摄影镜头"), "选择单元格未显示实际待办");
        bool opened = false;
        for (auto action : detail->parentWidget()->findChildren<QPushButton *>()) {
            if (!action->text().contains("文字分镜")) continue;
            action->click();
            opened = window.stage_ == 3;
            break;
        }
        need(opened, "工作区总览未跳转到对应阶段");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        window.showStage(8);
        matrix = window.findChild<QTreeWidget *>("productionOverviewMatrix");
        need(matrix && matrix->currentItem()->text(0) == "站台等候" && matrix->currentColumn() == 2,
            "阶段返回后丢失场次和列");
        const auto qa = qEnvironmentVariable("FBWX_OVERVIEW_QA_DIR");
        if (!qa.isEmpty()) {
            need(QDir().mkpath(qa), "制作总览截屏目录无法创建");
            window.setAttribute(Qt::WA_ShowWithoutActivating);
            window.resize(1280, 850);
            window.show();
            QCoreApplication::processEvents();
            need(window.grab().save(qa + "/native-overview.png"), "制作总览截图无法保存");
        }
    });
    test("继续中断的聊天走原回执，不刷新线路或新增会话", [&] {
        QTemporaryDir root;
        { Store setup(root.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(root.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        window.store_.setSetting("canvas-session", {{"account_id", "original-owner"}, {"identity_epoch", "test-identity"}});
        const auto project = window.store_.create("继续原会话");
        const auto pid = project["id"].toString();
        auto old = window.store_.enqueue(pid, "agent", {{"text", "原台词设计"}});
        const auto run = old["id"].toString();
        old["status"] = "failed";
        old["protected_account_id"] = "original-owner";
        old["protected_identity_epoch"] = "test-identity";
        old["protected_pending_request"] = Object{{"run_id", run}, {"request_id", run + "-0"}, {"role", "main"},
            {"seq", 0}, {"input", Object{{"current_project", project}}}};
        window.store_.putJob(old);
        window.loadProject(pid);
        window.composer_->setPlainText("继续。");
        const auto before = Access::testNetworkAudit();
        window.sendMessage();
        const auto queued = window.store_.job(run);
        need(window.store_.jobs(pid).size() == 1 && queued["protected_pending_request"] == old["protected_pending_request"],
             "聊天续作另开回合或丢失原请求");
        need(queued["receipt_lookup_from"] == "failed" && queued["continue_after_receipt_lookup"].toBool() &&
             window.composer_->toPlainText().isEmpty(),
             "聊天续作未进入核对队列 · " + window.statusBar()->currentMessage());
        need(Access::testNetworkAudit() == before && !window.budgetCheck_, "聊天续作触发联网预检");
        window.root_->setCurrentWidget(window.workspace_);
        window.refresh(true);
        window.send_->click();
        need(window.store_.job(run)["status"] == "failed" && !window.store_.job(run).contains("continue_after_receipt_lookup"),
             "取消查回执覆盖了真正的原任务状态或保留了自动续行");
        window.refresh(true);
        window.composer_->setPlainText("下一条创作修改");
        need(window.messages_->toHtml().contains("director-receipt:" + run), "中断消息没有可用的原回执入口");
        need(QMetaObject::invokeMethod(window.messages_, "anchorClicked", Qt::DirectConnection,
            Q_ARG(QUrl, QUrl("director-receipt:" + run))), "原回执链接没有连接处理器");
        need(window.store_.job(run)["status"] == "queued" && window.store_.jobs(pid).size() == 1 &&
            window.composer_->toPlainText() == "下一条创作修改", "直接核对原回执另建任务或覆盖了输入");
        window.engine_.cancel(run);
    });
    test("自然语言补资产、查进度和无原回执的续作均送往导演", [&] {
        BudgetServer service;
        QTemporaryDir root;
        { Store setup(root.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(root.path(), appRoot, skillRoot);
        window.cloud_->origin_ = service.origin();
        window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login.value("error").toString().isEmpty(), "隔离账号无法登录");
        until([&] { return !window.directorConfig_.isEmpty(); });
        const auto project = window.store_.create("自然语言应进入导演回合");
        const auto pid = project.value("id").toString();
        window.loadProject(pid);
        const auto previous = window.engine_.startAgent(pid, "继续现有导演设计", "Claude", {});
        auto running = previous;
        running["status"] = "running";
        window.store_.putJob(running);
        const QStringList messages{"我好想也忘了做资产，你顺便做一下吧，做完了给我看看",
            "已经在生成资产了吗？", "暂停，先不要生成", "继续刚刚中断的任务",
            "先别确认试片，把缺的资产做完"};
        qsizetype expectedJobs = 1;
        for (const auto &message : messages) {
            const auto configRequests = service.configGets;
            window.composer_->setPlainText(message);
            window.sendMessage();
            until([&] { return !window.budgetCheck_; });
            const auto jobs = window.store_.jobs(pid);
            need(jobs.size() == ++expectedJobs, "发送未产生恰好一条导演回合");
            const auto current = std::find_if(jobs.begin(), jobs.end(), [&](const QJsonValue &entry) {
                return entry.toObject().value("payload").toObject().value("text") == message;
            });
            need(current != jobs.end(), "未按原句保存导演回合");
            auto next = current->toObject();
            const auto payload = next.value("payload").toObject();
            need(service.configGets == configRequests + 1 && next["status"] == "queued" &&
                 payload["text"] == message && payload["followup_to"] == running["id"] &&
                 next["native_human_source"].toObject()["text"] == message && !payload.contains("local_answer") &&
                 window.composer_->toPlainText().isEmpty(), "原句未原样排入导演任务或仍由客户端代答 · " + message);
            next["status"] = "succeeded";
            window.store_.putJob(next);
        }
        need(window.store_.job(running["id"].toString()) == running && service.posts == 0, "普通聊天修改了旧任务或创建了费用设置");
    });
    test("聊天运行中可用回车提交带引用和附件的补充，撤回时保留在途任务", [&] {
        BudgetServer service;
        QTemporaryDir root;
        { Store setup(root.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(root.path(), appRoot, skillRoot);
        window.cloud_->origin_ = service.origin(); window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login.value("error").toString().isEmpty(), "补充测试无法登录");
        until([&] { return !window.directorConfig_.isEmpty(); });
        auto project = window.store_.create("先制作，再随时补充");
        const auto pid = project.value("id").toString();
        project = ModelSelection::choose(window.store_, pid, project.value("revision").toInt(), "wan3", {}, {{"actor", "user_interface"}});
        const Object shot{{"id", "S2"}, {"title", "雨夜站台"}, {"duration", 3}};
        project = window.store_.save(pid, project.value("revision").toInt(), {{"shots", Array{shot}}}, "镜头夹具");
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        auto original = window.engine_.startAgent(pid, "先做原来的方案", "回归导演", {});
        original["status"] = "running";
        window.store_.putJob(original);
        window.refresh(true);
        const auto file = root.path() + "/note.txt";
        writeBytes(file, "actual local attachment");
        const auto attachment = window.store_.ingest(pid, file, {{"kind", "document"}, {"name", "note.txt"}});
        window.referToDirector("shots", shot);
        window.composer_->setPlainText("把这一镜改成近景，其他照旧");
        window.attachments_ = Array{attachment["id"]}; window.renderAttachments();
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(window.composer_, &enter);
        until([&] { return !window.budgetCheck_ && window.store_.jobs(pid).size() == 2; });
        const auto followup = window.store_.jobs(pid).first().toObject();
        const auto payload = followup.value("payload").toObject();
        need(followup["status"] == "queued" && payload["followup_to"] == original["id"] &&
            payload["director_reference"].toObject()["id"] == "S2" &&
            payload["attachments"].toArray() == Array{attachment["id"]} && window.composer_->toPlainText().isEmpty(),
            "新意见、引用或附件未作为同一条补充保存");
        window.refresh(true);
        const auto link = "director-cancel-followup:" + followup.value("id").toString();
        need(window.messages_->toHtml().contains(link) && QMetaObject::invokeMethod(window.messages_, "anchorClicked",
            Qt::DirectConnection, Q_ARG(QUrl, QUrl(link))), "对话中缺少撤回补充入口");
        need(window.store_.job(followup.value("id").toString())["status"] == "cancelled" &&
            window.store_.job(original.value("id").toString())["status"] == "running", "撤回补充影响了原任务");
    });
    test("只发附件时按通用对话处理并保留原项目", [&] {
        BudgetServer service;
        QTemporaryDir root;
        { Store setup(root.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(root.path(), appRoot, skillRoot);
        window.cloud_->origin_ = service.origin();
        window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login.value("error").toString().isEmpty(), "无法登录附件验收账号");
        until([&] { return !window.directorConfig_.isEmpty(); });
        const auto project = window.store_.create("数据工作区");
        const auto pid = project.value("id").toString();
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        const auto file = root.filePath("stock.csv");
        writeBytes(file, "sku,stock\nA01,8\n");
        const auto item = window.store_.ingest(pid, file, probeMedia(file, {}));
        window.attachments_ = Array{item.value("id")};
        window.composer_->clear();
        window.sendMessage();
        until([&] { return !window.budgetCheck_ && window.store_.jobs(pid).size() == 1; });
        const auto job = window.store_.jobs(pid).first().toObject();
        const auto payload = job.value("payload").toObject();
        need(payload.value("text").toString().contains("已有明确任务") &&
             !payload.value("text").toString().contains("导演创作") &&
             payload.value("attachments") == Array{item.value("id")}, "通用附件或原对话未传给 Claude");
        need(job.value("production_task").toObject().isEmpty() &&
             window.store_.get(pid).value("source") == project.value("source"), "只发附件创建了制作任务或改写了剧本");
    });
    test("聊天权限菜单显示三档并记住当前项目设置", [&] {
        QTemporaryDir root;
        Window window(root.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        const auto pid = window.store_.create("权限菜单验收")["id"].toString();
        window.store_.setSetting("canvas-session", {{"account_id", "permission-menu-owner"}, {"identity_epoch", "permission-menu-epoch"}});
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.show();
        QCoreApplication::processEvents();
        auto control = window.findChild<QPushButton *>("agentWorkspacePermission");
        need(control && control->isVisible() && control->text().contains("帮我批准"), "权限入口或默认档位有误");
        QStringList modes;
        bool recorded = true;
        QTimer::singleShot(0, &window, [&] {
            const auto menu = window.findChild<QMenu *>("agentWorkspacePermissionMenu");
            if (!menu) return;
            QAction *selected = nullptr;
            for (const auto action : menu->actions()) if (action->isCheckable()) {
                modes.append(action->text());
                if (action->text() == "逐项批准") selected = action;
            }
            const auto qa = qEnvironmentVariable("FBWX_THINKING_QA_DIR");
            if (!qa.isEmpty()) recorded = QDir().mkpath(qa) && menu->grab().save(qa + "/permission-menu.png");
            menu->close();
            if (selected) selected->trigger();
        });
        control->click();
        need(recorded && modes == QStringList{"逐项批准", "帮我批准", "工作区完全访问"} &&
             control->text().contains("逐项批准") &&
             window.store_.setting("agent-workspace/" + pid).value("mode") == "ask",
             "权限菜单选择未持久化或缺少指定档位");
    });
    test("导演执行过程收起时实时显示工作与回执，完成后归入原消息", [&] {
        QTemporaryDir root;
        Window window(root.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        const auto pid = window.store_.create("回声之岸")["id"].toString();
        auto job = window.store_.enqueue(pid, "agent", {{"text", "确认这版角色设计，开始排产资产图。"}});
        job["status"] = "running";
        window.store_.putJob(job);
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.show();
        QCoreApplication::processEvents();
        auto box = window.findChild<QWidget *>("directorActivityPanel");
        auto toggle = box ? box->findChild<QToolButton *>("directorActivityToggle") : nullptr;
        auto summary = box ? box->findChild<QTextBrowser *>("directorActivitySummary") : nullptr;
        auto preview = box ? box->findChild<QLabel *>("directorActivityPreview") : nullptr;
        auto activity = box ? box->findChild<QLabel *>("directorActivity") : nullptr;
        need(toggle && summary && preview && activity && summary->isHidden() && toggle->isVisible(),
             "运行开始时摘要未默认折叠或入口不可见");
        const auto brand = window.findChild<QLabel *>("workspaceBrandDescription");
        const auto disclosure = window.findChild<QToolButton *>("workspaceStageDisclosure");
        const auto stageLinks = window.findChild<QWidget *>("workspaceStages");
        need(brand && brand->text() == "导演工作台" && disclosure && stageLinks && stageLinks->isHidden() &&
             window.nav_[2]->isVisible() && window.nav_[5]->isVisible() && !window.nav_[3]->isVisible() &&
             window.send_->width() == window.send_->height(), "品牌、阶段导航或圆形停止按钮布局错误");
        const auto screenshot = window.messages_->viewport()->grab().toImage();
        const QColor bubbleColor("#20232C");
        QRect bubble;
        for (int y = 0; y < screenshot.height() / 3; ++y)
            for (int x = screenshot.width() / 2; x < screenshot.width(); ++x)
                if (screenshot.pixelColor(x, y) == bubbleColor) bubble |= QRect(x, y, 1, 1);
        need(bubble.width() > 40 && bubble.height() > 20 &&
             screenshot.pixelColor(bubble.topLeft()) != bubbleColor && screenshot.pixelColor(bubble.topRight()) != bubbleColor &&
             screenshot.pixelColor(bubble.bottomLeft()) != bubbleColor && screenshot.pixelColor(bubble.bottomRight()) != bubbleColor,
             "用户消息的气泡未绘制真实圆角");
        QRect ink;
        for (int y = bubble.top(); y <= bubble.bottom(); ++y)
            for (int x = bubble.left(); x <= bubble.right(); ++x)
                if (qGray(screenshot.pixel(x, y)) < 120) ink |= QRect(x, y, 1, 1);
        const auto dpr = screenshot.devicePixelRatio();
        need(!ink.isEmpty() && qAbs(ink.center().y() - bubble.center().y()) <= qCeil(3 * dpr) &&
             qAbs(ink.center().x() - bubble.center().x()) <= qCeil(9 * dpr),
             QString("气泡文字留白失衡，横向偏移 %1、纵向偏移 %2")
                 .arg(ink.center().x() - bubble.center().x()).arg(ink.center().y() - bubble.center().y()));
        disclosure->click();
        need(stageLinks->isVisible(), "阶段成果入口无法展开");
        disclosure->click();
        const QString interim = "已核对角色造型与场景要求。";
        job["live_thinking_summary"] = interim;
        job["protected_seq"] = 1;
        job["partial_text"] = "按确认的角色设计安排资产图。取得生成回执后，状态会同步到制作队列。";
        job["live_director_tool"] = "enqueue_asset_batch";
        job["actions"] = Array{Object{{"tool","read_project"},{"status","executed"},{"activity_turn",0}}};
        window.store_.putJob(job);
        window.refresh();
        QCoreApplication::processEvents();
        need(summary->isHidden() && preview->isVisible() && preview->text().contains(interim) &&
             preview->text().contains("读取项目资料") && activity->text().contains("排产资产图"),
             "收起过程中没有显示实时摘要、最近回执和当前工具");
        const auto qa = qEnvironmentVariable("FBWX_THINKING_QA_DIR");
        if (!qa.isEmpty()) need(QDir().mkpath(qa) && window.grab().save(qa + "/live-collapsed.png"), "实时收起截图无法保存");
        toggle->click();
        need(summary->isVisible() && summary->toPlainText().contains("工具调用"), "工具正在执行时无法展开");
        job["actions"] = Array{Object{{"tool", "read_project"}, {"status", "executed"}, {"activity_turn", 0}},
            Object{{"tool", "inspect_image"}, {"status", "failed"}, {"activity_turn", 1},
                {"error", "参考图暂不可读 <b>原回执</b> bearer fixture-secret-with-length"}}};
        job["live_director_wait"] = "正在核对原资产任务";
        window.store_.putJob(job);
        window.refresh();
        QCoreApplication::processEvents();
        need(window.store_.job(job["id"].toString())["status"] == "running" && summary->toPlainText().contains(interim) &&
             summary->toPlainText().contains("等待回执") && activity->text().contains("正在核对原资产任务") &&
             summary->toPlainText().contains("›_") && summary->toPlainText().contains("○") &&
             summary->toHtml().toLower().contains("#e8e7e3") && summary->toHtml().toLower().contains("#a7aab5") &&
             summary->toHtml().contains("#8b493b") && summary->toPlainText().contains("<b>原回执</b>") &&
             !summary->toPlainText().contains("fixture-secret-with-length") &&
             toggle->isChecked() && summary->height() <= 118 && !window.messages_->toHtml().contains("thinking-slot:"),
             "未结束的摘要没有原位更新，或者发生了重复展开");
        if (!qa.isEmpty()) need(QDir().mkpath(qa) && window.grab().save(qa + "/live.png"), "实时摘要截图无法保存");
        job.remove("live_thinking_summary");
        job.remove("live_director_tool");
        job.remove("live_director_wait");
        job["thinking_summaries"] = Array{Object{{"seq",0},{"text",interim}}};
        job["status"] = "succeeded";
        window.store_.putJob(job);
        window.refresh();
        const auto finished = window.messages_->toPlainText();
        need(box->isHidden() && finished.count("执行过程") == 1 &&
             finished.contains("执行过程 · 2 项工具记录 · 工具失败 检查图片素材") &&
             !finished.contains("参考图暂不可读"), "完成后没有折为一行，或把详情留在了正文");
    });
    test("导演已发回复在后续结论和重新打开项目后按原顺序保留", [&] {
        QTemporaryDir root;
        const auto pid = Store(root.path()).create("聊天回复保留") ["id"].toString();
        {
            Window window(root.path(), appRoot, skillRoot);
            window.engine_.timer_.stop();
            window.loadProject(pid);
            auto job = window.store_.enqueue(pid, "agent", {{"text", "检查两张资产"}});
            job["status"] = "running";
            ProductionOverview::recordDirectorReply(job, 0, "第一张候选已核验。");
            job["partial_text"] = "第一张候选已核验。";
            window.store_.putJob(job);
            window.refresh(true);
            need(window.messages_->toPlainText().count("第一张候选已核验。") == 1, "已完成回复未展示或重复展示");
            ProductionOverview::recordDirectorReply(job, 0, "原回执重取");
            ProductionOverview::recordDirectorReply(job, 1, "第二张保留给你查看。");
            job["status"] = "succeeded";
            job["result"] = Object{{"summary", "第二张保留给你查看。"}, {"completion_state", "partial"}};
            window.store_.putJob(job);
            auto legacy = window.store_.enqueue(pid, "agent", {{"text", "接着核对上一版"}});
            legacy["status"] = "succeeded";
            legacy["result"] = Object{{"summary", "第三张仍待核对。\n\n收到你刚发来的补充。我会沿用已经做好的部分，接着处理新要求。"},
                {"completion_state", "continued_with_user_input"}};
            window.store_.putJob(legacy);
        }
        Window reopened(root.path(), appRoot, skillRoot);
        reopened.engine_.timer_.stop();
        reopened.loadProject(pid);
        reopened.refresh(true);
        const auto text = reopened.messages_->toPlainText();
        need(text.count("第一张候选已核验。") == 1 && text.count("第二张保留给你查看。") == 1 &&
            text.indexOf("第一张候选已核验。") < text.indexOf("第二张保留给你查看。") &&
            !text.contains("原回执重取") && text.contains("部分完成") && text.contains("第三张仍待核对。") &&
            text.contains("已转交补充请求") && !text.contains("我会沿用已经做好的部分"),
            "重开项目时回复顺序、回执去重或历史交接状态失真");
    });
    test("资产缩略图可点开完整原图，100%保留原始像素", [&] {
        QTemporaryDir root;
        Window window(root.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        auto project = window.store_.create("纵向资产原图查看");
        const auto pid = project.value("id").toString();
        const auto file = root.filePath("character.png");
        const QSize dimensions(900, 1400);
        QImage image(dimensions, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        need(image.save(file), "无法创建纵向原图");
        const auto medium = window.store_.ingest(pid, file, {{"kind", "image"}, {"name", "纵向角色"},
            {"width", dimensions.width()}, {"height", dimensions.height()}});
        const Object asset{{"id", "original-image-test"}, {"kind", "character"}, {"title", "纵向角色"},
            {"description", "核验照片替身"}, {"adopted", "v1"},
            {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}}}};
        window.store_.save(pid, project["revision"].toInt(), {{"assets", Array{asset}}}, "导入原图夹具");
        window.loadProject(pid);
        window.root_->setCurrentWidget(window.workspace_);
        window.showStage(2);
        const auto thumbnail = window.findChild<QPushButton *>("assetPreviewButton");
        need(thumbnail && !thumbnail->icon().isNull(), "资产缩略图缺少可用点击入口");
        bool fits = false, full = false;
        QTimer inspector;
        inspector.setSingleShot(true);
        QObject::connect(&inspector, &QTimer::timeout, &window, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            const auto view = dialog->findChild<QScrollArea *>("originalAssetImageView");
            const auto pixels = dialog->findChild<QLabel *>("originalAssetImage");
            const auto actual = dialog->findChild<QPushButton *>("originalAssetImageSize");
            if (view && pixels && actual) {
                const auto fitted = pixels->pixmap().size();
                fits = fitted.isValid() && fitted.height() <= view->viewport()->height() && fitted.height() < dimensions.height();
                actual->click();
                full = pixels->pixmap().size() == dimensions;
            }
            dialog->accept();
        });
        inspector.start(50);
        thumbnail->click();
        inspector.stop();
        need(fits && full, "点击资产后未能在适合窗口与原始像素之间切换");
    });
    test("导演思考摘要默认折叠且内嵌限高滚动并保持纯文本和刷新状态", [&] {
        QTemporaryDir windowRoot;
        Window window(windowRoot.path(), appRoot, skillRoot);
        window.engine_.timer_.stop();
        const auto projectId = window.store_.create("思考摘要")["id"].toString();
        auto first = window.store_.enqueue(projectId, "agent", {{"text", "请设计这场戏"}});
        first["status"] = "succeeded";
        first["result"] = Object{{"summary", "从人物任务出发，完成本场的摄影与表演设计。"}};
        const auto longText = QString("先核对人物知情与空间关系，再安排动作和切点。\n").repeated(45) +
            "<b>这是摘要里的纯文本</b> https://fixture.invalid/example";
        const auto visibleText = Access::publicText(longText);
        first["thinking_summaries"] = Array{Object{{"seq", 0}, {"text", longText}}};
        window.store_.putJob(first);
        auto second = window.store_.enqueue(projectId, "agent", {{"text", "继续声音设计"}});
        second["status"] = "succeeded";
        second["result"] = Object{{"summary", "声音与动作切点已经整理。"}};
        window.store_.putJob(second);
        window.loadProject(projectId);
        window.resize(1280, 900);
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.root_->setCurrentWidget(window.workspace_);
        window.show();
        QCoreApplication::processEvents();
        auto view = window.messages_;
        auto body = view->findChild<QTextBrowser *>("thinkingSummaryBody");
        need(body && body->isHidden() && !view->property("thinkingExpanded").toBool() &&
            view->toPlainText().count("执行过程") == 1 && view->toPlainText().contains("工作摘要 · "),
            "摘要未默认折叠或没有摘要的旧消息出现空入口");
        auto capture = [&](const QString &state) {
            const auto directory = qEnvironmentVariable("FBWX_THINKING_QA_DIR");
            if (directory.isEmpty()) return;
            need(QDir().mkpath(directory) && window.grab().save(directory + "/" + state + ".png"), "摘要截图无法写入");
        };
        capture("collapsed");
        auto click = [&](const QString &id) {
            need(QMetaObject::invokeMethod(view, "anchorClicked", Qt::DirectConnection,
                Q_ARG(QUrl, QUrl("thinking:" + id))), "摘要点击信号不可用");
            QCoreApplication::processEvents();
        };
        click(first["id"].toString());
        need(view->property("thinkingExpanded").toBool() && body->toPlainText().contains(visibleText) && body->height() <= 160 &&
            body->verticalScrollBar()->maximum() > 0 && body->toPlainText().contains("<b>这是摘要里的纯文本</b>"),
            "摘要未限高滚动、无法展开或把摘要作为富文本执行");
        view->verticalScrollBar()->setValue(0);
        QCoreApplication::processEvents();
        capture("expanded");
        need(body->isVisible() && body->width() <= view->viewport()->width() && body->geometry().top() >= 0,
            QString("展开摘要区域无效 visible=%1 y=%2 width=%3 viewport=%4").arg(body->isVisible())
                .arg(body->y()).arg(body->width()).arg(view->viewport()->width()));
        const auto beforeScroll = view->verticalScrollBar()->value();
        window.refresh();
        QCoreApplication::processEvents();
        need(window.messages_ == view && view->property("thinkingExpanded").toBool() &&
            view->verticalScrollBar()->value() == beforeScroll && body->toPlainText().contains(visibleText),
            "常规刷新折叠了用户打开的摘要或改变聊天位置");
        auto below = view->document()->find("从人物任务出发");
        need(!below.isNull() && body->geometry().bottom() < view->cursorRect(below).top(), "摘要覆盖了回复正文");
        window.resize(1040, 760);
        QCoreApplication::processEvents();
        need(body->width() <= view->viewport()->width() && body->height() <= 160, "缩小窗口后摘要越界");
        capture("narrow");
        second["thinking_summaries"] = Array{Object{{"seq", 0}, {"text", "沿现有节奏安排声音。"}}};
        window.store_.putJob(second);
        window.refresh();
        QCoreApplication::processEvents();
        click(second["id"].toString());
        need(view->property("thinkingJobId") == second["id"].toString() &&
            view->toHtml().count("thinking-slot:") == 1 && body->toPlainText().contains("沿现有节奏安排声音。"),
            "多个摘要同时占据聊天区域或点击了错误消息");
        click(second["id"].toString());
        need(body->isHidden() && !view->property("thinkingExpanded").toBool() &&
            !view->toHtml().contains("thinking-slot:"), "再次点击后摘要未完全收起");
        capture("closed");
    });
    test("导演配置首次超时自动重试，持续失败保留模型名称与消息", [&] {
        BudgetServer retryServer;
        retryServer.directorConfig["currency"] = "USD";
        retryServer.directorConfig["model_label"] = "Claude 新配置";
        QTemporaryDir windowRoot;
        { Store setup(windowRoot.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(windowRoot.path(), appRoot, skillRoot);
        window.cloud_->origin_ = retryServer.origin(); window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login["error"].toString().isEmpty(), "重试正常入口登录失败");
        until([&] { return window.directorConfig_["currency"] == "USD"; });
        const auto project = window.store_.create("临时失败恢复隔离"); window.loadProject(project["id"].toString());
        const auto file = windowRoot.path() + "/brief.txt"; writeBytes(file, "synthetic attachment");
        const auto medium = window.store_.ingest(project["id"].toString(), file, {{"kind", "document"}, {"name", "brief.txt"}});
        window.composer_->setPlainText("网络恢复后发送原消息"); window.attachments_ = Array{medium["id"]}; window.renderAttachments();
        retryServer.delayNextConfig = true;
        const auto firstCount = retryServer.configGets;
        window.sendMessage(); window.sendMessage(); until([&] { return !window.budgetCheck_; }, 12000);
        auto jobs = window.store_.jobs(project["id"].toString());
        need(jobs.size() == 1 && retryServer.configGets == firstCount + 2 && retryServer.configBodyBytes == 0 &&
            retryServer.gets == 0 && retryServer.posts == 0 && jobs.first().toObject()["payload"].toObject()["model"] == "Claude 新配置" &&
            jobs.first().toObject()["payload"].toObject()["attachments"].toArray() == Array{medium["id"]},
            "首次配置请求超时后未恢复、重复入队或改变附件");
        retryServer.delayedConfigs.takeFirst()();
        for (const auto &value : jobs) window.engine_.cancel(value.toObject()["id"].toString());
        window.refresh(true);
        for (const int status : {503, 403, 200}) {
            window.composer_->setPlainText("配置失败时保留消息"); window.attachments_ = Array{medium["id"]}; window.renderAttachments();
            retryServer.configStatuses = status == 503 ? QList<int>{503, 503} : QList<int>{status};
            retryServer.directorConfig["currency"] = status == 200 ? "INVALID" : "USD";
            const auto count = retryServer.configGets;
            window.sendMessage(); until([&] { return !window.budgetCheck_; });
            need(retryServer.configGets == count + (status == 503 ? 2 : 1) && window.store_.jobs(project["id"].toString()).size() == 1 &&
                window.composer_->toPlainText() == "配置失败时保留消息" && window.attachments_ == Array{medium["id"]} &&
                window.send_->isEnabled() && window.statusBar()->currentMessage().contains("消息尚未提交") && window.directorConfig_.isEmpty() &&
                window.modelPicker_->currentText() == "Claude 新配置" && window.connection_->text().contains("等待重新连接"),
                "配置持续失败、拒绝或无效时超限重试、丢稿、入队或发送按钮未恢复");
        }
        retryServer.directorConfig["currency"] = "CNY"; retryServer.directorConfig["model_label"] = "切换后的导演";
        window.sendMessage(); until([&] { return !window.budgetCheck_; });
        jobs = window.store_.jobs(project["id"].toString());
        need(jobs.size() == 2 && window.directorConfig_["currency"] == "CNY" &&
            window.connection_->text().contains("切换后的导演") && retryServer.gets == 0 && retryServer.posts == 0,
            "服务恢复后不能发送原消息或继续沿用旧导演币种");
        for (const auto &value : jobs) window.engine_.cancel(value.toObject()["id"].toString());
        window.refresh(true);
    });
    test("晚到导演配置不能覆盖新版标识或沿旧币种放行消息", [&] {
        BudgetServer raceServer;
        raceServer.rows["CNY"] = budget("CNY", 9000000, 1, true);
        raceServer.rows["USD"] = budget("USD", 1000000, 1, true);
        QTemporaryDir windowRoot;
        { Store setup(windowRoot.path()); setup.setSetting("native-llm", {{"provider", "managed"}}); }
        Window window(windowRoot.path(), appRoot, skillRoot);
        window.cloud_->origin_ = raceServer.origin(); window.engine_.timer_.stop();
        const auto login = await([&](auto done) { window.cloud_->login("fixture", "synthetic-password", window.cloud_, done); });
        need(login["error"].toString().isEmpty(), "并发导演配置测试登录失败");
        const auto initial = await([&](auto done) {
            window.refreshDirectorConfig([done](Object value, QString error) { done(value, error, error.isEmpty() ? 200 : 502); });
        });
        need(initial["error"].toString().isEmpty(), "初始导演配置读取失败");
        const auto project = window.store_.create("导演配置返回顺序隔离"); window.loadProject(project["id"].toString());
        window.composer_->setPlainText("保留原币待核的消息");
        const Object pending{{"project_id", project["id"]}, {"raw_input", window.composer_->toPlainText()},
            {"text", window.composer_->toPlainText()}, {"model", window.modelPicker_->currentText()}, {"attachments", Array{}}};
        raceServer.directorConfig["currency"] = "CNY"; raceServer.directorConfig["model_label"] = "旧导演";
        raceServer.delayNextConfig = true;
        window.authorizeMessage(pending);
        until([&] { return raceServer.delayedConfigs.size() == 1; });
        raceServer.directorConfig["currency"] = "USD"; raceServer.directorConfig["model_label"] = "新导演";
        const auto updated = await([&](auto done) {
            window.refreshDirectorConfig([done](Object value, QString error) { done(value, error, error.isEmpty() ? 200 : 502); });
        });
        need(updated["error"].toString().isEmpty() && window.directorConfig_["currency"] == "USD", "新导演配置未完成");
        auto release = raceServer.delayedConfigs.takeFirst(); release();
        until([&] { return !window.budgetCheck_; });
        need(window.directorConfig_["currency"] == "USD" && window.connection_->text().contains("新导演") && !window.connection_->text().contains("旧导演"),
            "较早请求晚到覆盖新版导演配置或标识");
        need(window.store_.jobs(project["id"].toString()).isEmpty() && window.composer_->toPlainText() == pending["raw_input"] && raceServer.gets == 0 &&
            window.statusBar()->currentMessage().contains("配置已更新"), "旧配置回执沿旧币种申请预算、入队或丢稿");
        window.authorizeMessage(pending);
        until([&] { return !window.budgetCheck_; });
        const auto jobs = window.store_.jobs(project["id"].toString());
        need(jobs.size() == 1 && window.directorConfig_["currency"] == "USD", "丢弃旧回执后无法按新币种重试");
        for (const auto &job : jobs) window.engine_.cancel(job.toObject()["id"].toString());
    });
    writeBytes(appRoot + "/acceptance/project-budget-tests.json", json(Object{{"checks", checks}}, true));
    return checks;
}
