#include "support-report.h"
#include "window.h"
#include "updater.h"
#include <algorithm>
#include <QtMath>

namespace {
QString symbol(const QJsonValue &value) {
    static const QRegularExpression valid("^[A-Za-z0-9_.:-]{1,128}$");
    const QString text = value.toString();
    if (!valid.match(text).hasMatch() || text.startsWith("sk-", Qt::CaseInsensitive)) return {};
    return text;
}

QString excerpt(QString text) {
    static const QRegularExpression sensitive(
        R"((?:Bearer\s+\S+|(?:sk-|eyJ)[\w.+/=-]{8,}|(?:password|authorization|token|api[_ -]?key|cookie|密码|密钥)\s*[:=：]\s*\S+|https?://\S+|[\w.+-]+@[\w.-]+\.[A-Za-z]{2,}|(?:[A-Z]:[\\/]|\\\\)[^\s，。]+))",
        QRegularExpression::CaseInsensitiveOption);
    return Access::publicText(text).replace(sensitive, QStringLiteral("[已隐去]")).left(600);
}

Object fields(const Object &source, std::initializer_list<const char *> keys) {
    Object result;
    for (auto key : keys) {
        const auto value = source.value(key);
        if (value.isBool() || value.isDouble()) result[key] = value;
        else if (const auto text = symbol(value); !text.isEmpty()) result[key] = text;
    }
    return result;
}

Object issue(const Object &item) {
    Object result = fields(item, {"category", "code", "http_status", "error_status", "resume_original_post", "request_id", "seq"});
    const auto error = item["error"].toString();
    if (error.isEmpty()) return result;
    static const QRegularExpression missing(QStringLiteral("镜头\\s+([\\w.-]+)\\s+的 asset_ids 引用不存在的资产\\s+([\\w.-]+)"));
    const auto match = missing.match(error);
    if (match.hasMatch()) {
        result["category"] = "missing_asset";
        result["shot"] = symbol(match.captured(1));
        result["asset"] = symbol(match.captured(2));
    } else if (error.contains("超时") || error.contains("timeout", Qt::CaseInsensitive)) result["category"] = "timeout";
    else if (error.contains("取消") || error.contains("停止")) result["category"] = "stopped";
    else result["category"] = "error";
    return result;
}

const QString legacyReportPrefix = "support-report-v1/";

QString reportOutboxPrefix(const QString &account) {
    return "support-report-outbox-v1/" + digest(Array{account}) + "/";
}

Object pendingReport(const Object &packet) {
    return {{"packet", packet}, {"report_id", packet["report_id"]}, {"captured", packet["captured"]},
            {"project_id", packet["project"].toObject()["id"].toString()}, {"state", "pending"}};
}

QString reportFailure(int http) {
    switch (http) {
    case 0: return "连接暂未建立";
    case 401: return "账号会话已过期";
    case 403: return "服务拒绝了本次请求";
    case 409: return "还无法核对原报告编号";
    case 413: return "这份报告超过上传大小限制";
    case 422: return "服务无法读取这份报告的格式";
    case 429: return "服务暂时繁忙";
    default: return QString("暂未收到有效云端回执（HTTP %1）").arg(http);
    }
}
}

void SupportReport::recordNetwork(Array &events, const QString &path, const QString &event, int status) {
    if (path.startsWith("/api/desktop/support/")) return;
    const auto area = path.section('?', 0, 0).split('/', Qt::SkipEmptyParts);
    const auto name = area.value(1) == "desktop" ? area.value(2) : area.value(1);
    static const QStringList known{"auth","account","identity","updates","director","agent","models","media","media-v2","projects","capabilities","license","billing","asr"};
    events.append(Object{{"at",nowSeconds()}, {"area",known.contains(name) ? name : "other"},
                         {"event",symbol(event)}, {"status",status}});
    while (events.size() > 80) events.removeFirst();
}

Object SupportReport::snapshot(const Object &project, const Array &jobs, const Array &network, const QString &view,
                               bool includeChat, const QString &id) {
    Object context = fields(project, {"id","revision"});
    for (auto key : {"scenes","shots","assets","reviews"}) context[key] = project.value(key).toArray().size();
    Array tasks;
    for (const auto entry : jobs) {
        const auto job = entry.toObject();
        if (project["id"].toString().isEmpty() || job["project"] != project["id"]) continue;
        Object task = fields(job, {"id","kind","status","created","started","finished","stop_source","submitted","origin_agent_job","external_id","protected_seq","resume_after_close"});
        task["failure"] = issue(job);
        task["service"] = issue(job["service_diagnostic"].toObject());
        task["pending"] = fields(job["protected_pending_request"].toObject(), {"request_id","seq","role"});
        task["media_receipt"] = fields(job["protected_media_receipt"].toObject(), {"request_id","status"});
        const auto actions = job["actions"].toArray();
        Array trace;
        const auto runner = job["workspace_runner_diagnostic"].toObject();
        const int remaining = runner.isEmpty() ? 12 : 11;
        for (qsizetype i = std::max<qsizetype>(0, actions.size()-remaining); i < actions.size(); ++i) {
            const auto action = actions[i].toObject();
            auto line = fields(action, {"tool","status","request_id","activity_turn"});
            line["failure"] = issue(action);
            trace.append(line);
        }
        if (!runner.isEmpty())
            trace.append(Object{{"tool","project_runner"},{"status","failed"},{"failure",issue(runner)}});
        task["actions"] = trace;
        task["action_count"] = actions.size();
        if (includeChat && job["kind"] == "agent") {
            task["user_text"] = excerpt(job["payload"].toObject()["text"].toString());
            task["reply"] = excerpt(job["result"].toObject()["summary"].toString());
        }
        tasks.append(task);
        if (tasks.size() == 24) break;
    }
    Object packet{{"schema",1},{"report_id",id},{"captured",nowSeconds()},
                  {"client",QCoreApplication::applicationVersion()},{"os",QSysInfo::productType()+" "+QSysInfo::productVersion()},
                  {"arch",QSysInfo::currentCpuArchitecture()},{"qt",qVersion()},{"view",view},
                  {"conversation_included",includeChat},{"project",context},{"jobs",tasks},{"network",network}};
    // Match the report endpoint's byte limit, keeping the most recent task records.
    while (!tasks.isEmpty() && json(packet).size() > 255 * 1024) {
        tasks.removeLast();
        packet["jobs"] = tasks;
    }
    return packet;
}

void Window::sendPendingSupportReports() {
    if (!sendingSupportReport_.isEmpty()) return;
    const auto account = cloud_->accountScope();
    const auto prefix = reportOutboxPrefix(account);
    Object record;
    QString storage;
    const auto now = nowSeconds();
    double nextAttempt = 0;
    try {
        // At startup an existing signed-in session may still be loading its account.
        if (account.isEmpty() && !store_.setting("canvas-session")["account_id"].toString().isEmpty()) return;
        if (!restoredSupportScopes_.contains(account)) {
            const auto legacy = store_.settingsWithPrefix(legacyReportPrefix);
            for (auto it = legacy.constBegin(); it != legacy.constEnd(); ++it) {
                const auto packet = it.value();
                const auto projectId = packet["project"].toObject().value("id");
                const auto id = packet["report_id"].toString();
                if (id.isEmpty() || it.key() != legacyReportPrefix + digest(Array{account, projectId, packet["view"]})) continue;
                const auto key = prefix + id;
                if (store_.setting(key).isEmpty()) store_.setSetting(key, pendingReport(packet));
                store_.setSetting(it.key(), {});
            }
            restoredSupportScopes_.insert(account);
        }
        const auto reports = store_.settingsWithPrefix(prefix);
        for (auto it = reports.constBegin(); it != reports.constEnd(); ++it) {
            if (it.value()["state"] != "pending") continue;
            const double due = it.value()["next_attempt"].toDouble();
            if (due > now) {
                if (nextAttempt == 0 || due < nextAttempt) nextAttempt = due;
                continue;
            }
            record = it.value();
            storage = it.key();
            break;
        }
    } catch (const std::exception &) {
        supportReportRetry_.start(30000);
        return;
    }
    if (storage.isEmpty()) {
        if (nextAttempt > now) supportReportRetry_.start(qMax(1, qCeil((nextAttempt - now) * 1000)));
        emit supportReportsChanged();
        return;
    }

    sendingSupportReport_ = storage;
    emit supportReportsChanged();
    cloud_->request("POST", "/api/desktop/support/reports", record["packet"], this,
                    [this, storage, record](QJsonValue result, QString error, int http) mutable {
        const auto receipt = result.toObject();
        const bool confirmed = error.isEmpty() && (http == 200 || http == 201) &&
            receipt["report_id"] == record["report_id"] && receipt["received"].toDouble() > 0;
        if (confirmed) {
            record["state"] = "received";
            record["received"] = receipt["received"];
            record.remove("packet");
        } else {
            const int attempts = record["attempts"].toInt() + 1;
            const bool retry = http == 0 || http == 200 || http == 201 || http == 408 ||
                http == 425 || http == 429 || (http >= 500 && http < 600);
            const int delay = http == 429 ? 900 : qMin(300, 1 << qMin(attempts, 9));
            record["state"] = retry ? "pending" : "failed";
            record["attempts"] = attempts;
            record["next_attempt"] = nowSeconds() + delay;
        }
        record["http"] = http;
        sendingSupportReport_.clear();
        int wake = 0;
        try { store_.setSetting(storage, record); }
        catch (const std::exception &) { wake = 30000; }
        emit supportReportsChanged();
        supportReportRetry_.start(wake);
    });
}

void Window::showSupportReport() {
    const bool inProject = !startupLocked_ && root_->currentWidget() == workspace_;
    const QString projectId = inProject ? project_["id"].toString() : QString{};
    const QString view = startupLocked_ ? "login" : inProject ? QString("stage-%1").arg(stage_) : "home";
    const auto session = cloud_->accountScope();
    const auto prefix = reportOutboxPrefix(session);
    QString displayed;
    Object packet;
    QDialog dialog(this);
    dialog.setWindowTitle("问题报告");
    dialog.resize(728,500);
    auto layout = new QVBoxLayout(&dialog);
    auto help = new QLabel("预览当前页面、网络和任务的诊断记录。点击上传后会在本机保存报告，并在连接恢复后继续发送。");
    help->setWordWrap(true);
    layout->addWidget(help);
    auto chat = new QCheckBox("附上当前项目最近对话的文字节选");
    chat->setVisible(inProject);
    layout->addWidget(chat);
    auto preview = new QPlainTextEdit;
    preview->setObjectName("supportReportPreview");
    preview->setReadOnly(true);
    layout->addWidget(preview);
    auto status = new QLabel;
    status->setObjectName("supportReportStatus");
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status);
    auto buttons = new QDialogButtonBox;
    auto upload = buttons->addButton("上传当前报告", QDialogButtonBox::AcceptRole);
    upload->setObjectName("supportUpload");
    auto save = buttons->addButton("保存到本机", QDialogButtonBox::ActionRole);
    auto recapture = buttons->addButton("采集当前状态", QDialogButtonBox::ActionRole);
    auto retry = buttons->addButton("重试该报告", QDialogButtonBox::ActionRole);
    auto inspect = buttons->addButton("查看已保存报告", QDialogButtonBox::ActionRole);
    auto copy = buttons->addButton("复制报告编号", QDialogButtonBox::ActionRole);
    auto close = buttons->addButton("关闭", QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    auto refresh = [&] {
        Object project = inProject ? project_ : Object{};
        Array jobs;
        bool captureError = false;
        try {
            if (inProject) project = store_.get(projectId);
            jobs = store_.recentReportJobs(projectId);
        } catch (const std::exception &) { captureError = true; }
        auto network = supportNetworkEvents_;
        const auto updates = updater_->diagnosticEvents();
        while (network.size() + updates.size() > 80) network.removeFirst();
        for (const auto entry : updates) network.append(entry);
        packet = SupportReport::snapshot(project, jobs, network, view, chat->isChecked(),
                                         "FBWR-" + QUuid::createUuid().toString(QUuid::Id128));
        if (captureError) packet["capture_error"] = "job_store_unavailable";
        preview->setPlainText(QString::fromUtf8(json(packet,true)));
        upload->setEnabled(true);
    };
    auto updateStatus = [&] {
        if (cloud_->accountScope() != session) return;
        Object record;
        try {
            if (displayed.isEmpty()) {
                const auto reports = store_.settingsWithPrefix(prefix);
                for (auto it = reports.constBegin(); it != reports.constEnd(); ++it) {
                    if (it.value()["project_id"] == projectId &&
                        (record.isEmpty() || it.value()["captured"].toDouble() > record["captured"].toDouble())) {
                        displayed = it.key();
                        record = it.value();
                    }
                }
            } else record = store_.setting(displayed);
        } catch (const std::exception &) {}
        const auto id = record["report_id"].toString();
        const bool sending = !displayed.isEmpty() && sendingSupportReport_ == displayed;
        const auto state = record["state"].toString();
        copy->setVisible(!id.isEmpty());
        retry->setVisible(!id.isEmpty() && !sending && state != "received");
        inspect->setVisible(record["packet"].isObject());
        if (id.isEmpty()) {
            status->clear();
        } else if (sending) {
            status->setText("正在发送已保存在本机的报告。编号 " + id);
        } else if (state == "received") {
            const auto when = QDateTime::fromSecsSinceEpoch(qint64(record["received"].toDouble())).toLocalTime();
            status->setText(QString("云端已收到报告 %1（%2）").arg(id, when.toString("M月d日 HH:mm")));
        } else if (state == "failed") {
            status->setText(QString("%1。原报告已保存在本机。编号 %2").arg(reportFailure(record["http"].toInt()), id));
        } else if (record["attempts"].toInt() > 0) {
            status->setText(QString("%1。报告已保存在本机，会自动重试。编号 %2").arg(reportFailure(record["http"].toInt()), id));
        } else {
            status->setText("报告已保存在本机，等待发送。编号 " + id);
        }
    };
    refresh();
    updateStatus();
    connect(this, &Window::supportReportsChanged, &dialog, updateStatus);
    connect(chat, &QCheckBox::toggled, &dialog, refresh);
    connect(recapture, &QPushButton::clicked, &dialog, refresh);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(cloud_, &CloudSession::identityChanged, &dialog, [&] { if (cloud_->accountScope() != session) dialog.reject(); });
    connect(copy, &QPushButton::clicked, &dialog, [&] { QGuiApplication::clipboard()->setText(displayed.section('/', -1)); });
    connect(inspect, &QPushButton::clicked, &dialog, [&] {
        try {
            const auto saved = store_.setting(displayed).value("packet").toObject();
            if (saved.isEmpty()) return;
            packet = saved;
            const QSignalBlocker blocked(chat);
            chat->setChecked(packet["conversation_included"].toBool());
            preview->setPlainText(QString::fromUtf8(json(packet, true)));
            upload->setEnabled(false);
        } catch (const std::exception &) {
            status->setText("暂时无法读取保存在本机的报告。");
        }
    });
    connect(save, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog,"保存问题报告",packet["report_id"].toString()+".json","JSON (*.json)");
        if (path.isEmpty()) return;
        const auto bytes = json(packet,true);
        QSaveFile file(path);
        status->setText(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit() ? "报告已保存到本机。" : "保存失败，请选择可写入的目录。");
    });
    connect(upload, &QPushButton::clicked, &dialog, [&] {
        const auto storage = prefix + packet["report_id"].toString();
        try { store_.setSetting(storage, pendingReport(packet)); }
        catch (const std::exception &) {
            status->setText("无法在当前目录保存报告。可以点击「保存到本机」并选择其他目录。");
            return;
        }
        displayed = storage;
        upload->setEnabled(false);
        updateStatus();
        supportReportRetry_.start(0);
    });
    connect(retry, &QPushButton::clicked, &dialog, [&] {
        try {
            auto record = store_.setting(displayed);
            if (!record["packet"].isObject() || sendingSupportReport_ == displayed) return;
            record["state"] = "pending";
            record.remove("next_attempt");
            store_.setSetting(displayed, record);
            supportReportRetry_.start(0);
        } catch (const std::exception &) {
            status->setText("暂时无法读取保存在本机的报告。");
        }
    });
    dialog.exec();
}

