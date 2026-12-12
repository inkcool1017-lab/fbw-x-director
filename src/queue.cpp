#include "window.h"
#include "access.h"
#include <algorithm>

namespace {
QString jobStatus(const QString &status) {
    return QMap<QString, QString>{{"queued", "等待执行"}, {"running", "执行中"},
        {"succeeded", "已完成"}, {"failed", "失败"}, {"unknown", "结果待核对"},
        {"cancelled", "已停止"}}.value(status, status);
}
QString jobCategory(const Object &job) {
    if (job["kind"] == "generation")
        return isVideoGeneration(job) ? "video" : "image";
    return "other";
}
QLabel *queueText(const QString &text, const QString &name = {}) {
    auto label = new QLabel(Access::publicText(text));
    label->setWordWrap(true);
    label->setObjectName(name);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}
}

void Window::renderJobs() {
    const auto pid = project_["id"].toString();
    const auto jobs = store_.jobs(pid);
    const auto canvas = store_.canvas(pid), document = canvas["document"].toObject();
    QMap<QString, Object> latestByNode;
    QMap<QString, QString> nodeNames;
    QSet<QString> retried;
    for (const auto &value : jobs) {
        const auto previous = value.toObject()["retry_of"].toString();
        if (!previous.isEmpty()) retried.insert(previous);
    }
    for (const auto &value : document["nodes"].toArray()) {
        const auto node = value.toObject();
        nodeNames[node["id"].toString()] = node["data"].toObject()["name"].toString(node["id"].toString());
    }
    for (const auto &value : jobs) {
        const auto job = value.toObject(), plan = job["payload"].toObject()["plan"].toObject();
        const auto target = plan["target_id"].toString();
        if (!isVideoGeneration(job) || !plan["canvas"].toBool())
            continue;
        if (!latestByNode.contains(target) || job["created"].toDouble() > latestByNode[target]["created"].toDouble())
            latestByNode[target] = job;
    }
    auto toolbar = new QHBoxLayout;
    for (const auto &filter : QList<QPair<QString, QString>>{{"video", "视频生成"}, {"image", "图片生成"},
             {"other", "其他任务"}, {"all", "全部记录"}}) {
        auto control = button(filter.second, [this, key = filter.first] {
            queueFilter_ = key;
            refresh(true);
        });
        control->setObjectName("queueFilter_" + filter.first);
        control->setCheckable(true);
        control->setChecked(queueFilter_ == filter.first);
        toolbar->addWidget(control);
    }
    toolbar->addStretch();
    toolbar->addWidget(button("刷新", [this] { refresh(true); }));
    contentLayout_->addLayout(toolbar);

    if (queueFilter_ == "video") {
        int queued = 0, running = 0, succeeded = 0, attention = 0;
        for (const auto &value : jobs) {
            const auto job = value.toObject();
            if (!isVideoGeneration(job))
                continue;
            const auto status = job["status"].toString();
            queued += status == "queued";
            running += status == "running";
            succeeded += status == "succeeded";
            attention += status == "unknown" || (status == "failed" && !retried.contains(job["id"].toString()));
        }
        auto totals = queueText(QString("排队 %1    执行 %2    完成 %3    待处理 %4")
            .arg(queued).arg(running).arg(succeeded).arg(attention), "queueTotals");
        contentLayout_->addWidget(totals);
        auto panel = section("镜头排产");
        auto layout = qobject_cast<QVBoxLayout *>(panel->layout());
        layout->setSizeConstraint(QLayout::SetMinimumSize);
        auto table = new QTableWidget(0, 4, panel);
        table->setObjectName("videoQueueDrafts");
        table->setHorizontalHeaderLabels({"镜头", "生成参数", "当前状态", "请求"});
        table->setColumnWidth(0, 215);
        table->setColumnWidth(2, 160);
        table->setColumnWidth(3, 95);
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(54);
        table->setShowGrid(false);
        table->setFrameShape(QFrame::NoFrame);
        table->setSelectionMode(QAbstractItemView::NoSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setStyleSheet("QTableWidget{background:transparent;border:0;} QHeaderView::section{background:transparent;border:0;padding:8px;color:#536048;}");
        QStringList available;
        auto submit = button("将所选加入视频队列", [this, pid] {
            QStringList ids;
            const auto current = store_.canvas(pid)["document"].toObject();
            for (const auto &value : current["nodes"].toArray()) {
                const auto node = value.toObject();
                if (videoQueueSelection_[pid].contains(node["id"].toString()))
                    ids.append(node["id"].toString());
            }
            const auto result = engine_.enqueueCanvasBatch(store_, pid, ids);
            QStringList lines;
            for (const auto &value : result["items"].toArray()) {
                const auto item = value.toObject();
                if (item["status"] == "rejected")
                    lines.append(item["node_id"].toString() + " · " + item["error"].toString());
                else
                    videoQueueSelection_[pid].remove(item["node_id"].toString());
            }
            refresh(true);
            statusBar()->showMessage(QString("已排队 %1 项 · 已有任务 %2 项 · 未入队 %3 项")
                .arg(result["queued"].toInt()).arg(result["reused"].toInt()).arg(result["rejected"].toInt()), 6000);
            if (!lines.isEmpty())
                error(lines.join('\n'));
        }, true);
        submit->setObjectName("queueSubmitSelected");
        for (const auto &value : document["nodes"].toArray()) {
            const auto node = value.toObject(), data = node["data"].toObject();
            if (node["type"] != "video")
                continue;
            const auto id = node["id"].toString();
            const auto previous = latestByNode.value(id);
            const bool active = QStringList{"queued", "running", "unknown"}.contains(previous["status"].toString());
            QString details, state;
            bool ready = false;
            try {
                const auto plan = engine_.prepareCanvas(store_, pid, id);
                details = QString("%1 · %2 秒 · %3 · %4 张参考")
                    .arg(plan["model_label"].toString()).arg(plan["duration"].toInt())
                    .arg(plan["preset"].toString()).arg(plan["references"].toArray().size());
                ready = true;
            } catch (const std::exception &failure) {
                details = Access::publicText(QString::fromUtf8(failure.what()));
            }
            state = previous.isEmpty() ? (ready ? "待排队" : "输入待修正") : jobStatus(previous["status"].toString());
            const int index = table->rowCount();
            table->insertRow(index);
            auto selected = new QCheckBox(data["name"].toString(id));
            selected->setAccessibleName("排产 " + data["name"].toString(id));
            selected->setProperty("node_id", id);
            selected->setEnabled(ready && !active);
            selected->setChecked(selected->isEnabled() && videoQueueSelection_[pid].contains(id));
            connect(selected, &QCheckBox::toggled, submit, [this, pid, id, submit](bool checked) {
                if (checked) videoQueueSelection_[pid].insert(id);
                else videoQueueSelection_[pid].remove(id);
                submit->setEnabled(!videoQueueSelection_[pid].isEmpty());
            });
            if (ready && !active)
                available.append(id);
            table->setCellWidget(index, 0, selected);
            auto parameters = new QTableWidgetItem(details);
            parameters->setToolTip(details);
            table->setItem(index, 1, parameters);
            table->setItem(index, 2, new QTableWidgetItem(state));
            table->setCellWidget(index, 3, button("查看", [this, data] {
                QDialog dialog(this);
                dialog.setWindowTitle(data["name"].toString() + " · 生成请求");
                dialog.resize(860, 720);
                auto contents = new QVBoxLayout(&dialog);
                auto editor = new QPlainTextEdit(Access::publicText(data["text"].toString()));
                editor->setReadOnly(true);
                contents->addWidget(editor);
                auto close = button("关闭", [&dialog] { dialog.accept(); });
                contents->addWidget(close, 0, Qt::AlignRight);
                dialog.exec();
            }));
        }
        videoQueueSelection_[pid].intersect(QSet<QString>(available.cbegin(), available.cend()));
        submit->setEnabled(!videoQueueSelection_[pid].isEmpty());
        table->setFixedHeight(qMin(table->rowCount(), 6) * 54 + 40);
        if (table->rowCount()) {
            layout->addWidget(table);
        } else {
            table->deleteLater();
            layout->addWidget(queueText("在镜头画布添加视频节点并填写请求后，可在这里排产。", "muted"));
        }
        auto controls = new QHBoxLayout;
        auto selectAll = button("选择可排产镜头", [this, pid, available] {
            for (const auto &id : available) videoQueueSelection_[pid].insert(id);
            refresh(true);
        });
        selectAll->setObjectName("queueSelectAll");
        selectAll->setEnabled(!available.isEmpty());
        controls->addWidget(selectAll);
        controls->addWidget(button("清空选择", [this, pid] { videoQueueSelection_[pid].clear(); refresh(true); }));
        controls->addStretch();
        controls->addWidget(submit);
        layout->addLayout(controls);
        layout->addWidget(queueText("新视频按入队顺序提交，并发 1 项。已受理结果按原任务独立找回，结果自动归档到本机画布与素材库。", "muted"));
    }

    QList<Object> visible;
    for (const auto &value : jobs) {
        const auto job = value.toObject();
        if (queueFilter_ == "all" || jobCategory(job) == queueFilter_)
            visible.append(job);
    }
    std::stable_sort(visible.begin(), visible.end(), [](const Object &a, const Object &b) {
        const auto rank = [](const Object &job) { return QMap<QString, int>{{"running", 0}, {"queued", 1}, {"unknown", 2}}.value(job["status"].toString(), 3); };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return rank(a) == 1 ? a["queued_at"].toDouble(a["created"].toDouble()) < b["queued_at"].toDouble(b["created"].toDouble())
            : a["created"].toDouble() > b["created"].toDouble();
    });
    int position = 0;
    for (const auto &job : visible) {
        const auto plan = job["payload"].toObject()["plan"].toObject();
        const auto target = plan["target_id"].toString(), state = job["status"].toString(), id = job["id"].toString();
        const auto type = QMap<QString, QString>{{"agent", "导演对话"}, {"generation", isVideoGeneration(job) ? "视频生成" : "图片生成"},
            {"export", "视频导出"}, {"inspect", "完整解码"}, {"storyboard-review", "分镜自动审查"}, {"import-media", "媒体导入"}}.value(job["kind"].toString(), "制作任务");
        auto title = nodeNames.value(target, target);
        auto card = section((title.isEmpty() ? type : title) + "   /   " + jobStatus(state));
        card->setProperty("queue_job_id", id);
        auto layout = qobject_cast<QVBoxLayout *>(card->layout());
        layout->setSizeConstraint(QLayout::SetMinimumSize);
        if (job["kind"] == "storyboard-review") {
            const auto result = job["result"].toObject();
            const auto conclusion = QMap<QString, QString>{{"passed", "分镜审查通过"}, {"failed", "分镜需返修"},
                {"unverified", "分镜待核验"}}.value(result["status"].toString(), "等待逐张核验");
            layout->addWidget(queueText(conclusion, "overline"));
            layout->addWidget(queueText(result["repair"].toString().isEmpty() ? result["evidence"].toString() : result["repair"].toString(), "muted"));
        }
        if (job["kind"] == "generation")
            layout->addWidget(queueText(plan["model_label"].toString() +
                (isVideoGeneration(job) ? QString(" · %1 秒").arg(plan["duration"].toInt()) : QString()), "muted"));
        if (state == "queued")
            layout->addWidget(queueText(QString("等待执行 · 当前列表第 %1 项").arg(++position), "muted"));
        if (state == "running") {
            auto progress = new QProgressBar;
            progress->setRange(0, 0);
            progress->setFixedHeight(4);
            progress->setTextVisible(false);
            layout->addWidget(progress);
        }
        const auto events = job["events"].toArray();
        if (!events.isEmpty())
            layout->addWidget(queueText(events.last().toObject()["message"].toString(), "muted"));
        if (!job["error"].toString().isEmpty()) {
            const auto code = job["service_diagnostic"].toObject()["code"].toString();
            const auto message = (code == "quota_not_enough" || code == "insufficient_balance")
                ? QString("生成服务返回额度错误。任务记录已保留，可通过问题报告核对。") : job["error"].toString();
            layout->addWidget(queueText(message));
        }
        auto controls = new QHBoxLayout;
        if (state == "queued" || state == "running")
            controls->addWidget(button(state == "queued" ? "移出队列" : "停止本机任务", [this, id] { engine_.cancel(id); refresh(true); }));
        if (state == "unknown" && (!job["external_id"].toString().isEmpty() || !job["provider_result"].toObject().isEmpty()))
            controls->addWidget(button("找回已提交结果", [this, id] { engine_.resume(id); refresh(true); }));
        if (job["kind"] == "agent" && !job["protected_pending_request"].toObject().isEmpty() &&
            QStringList{"unknown", "cancelled", "failed"}.contains(state)) {
            const auto lookup = job["receipt_check"].toObject();
            const auto note = lookup["message"].toString();
            if (!note.isEmpty()) layout->addWidget(queueText(note, "muted"));
            if (lookup["status"] == "available" || job["budget_pause"].isObject())
                controls->addWidget(button("继续原导演会话", [this, id] { engine_.resume(id); refresh(true); }));
            else
                controls->addWidget(button("核对原导演回执", [this, id] { engine_.resume(id, true); refresh(true); }));
        }
        if (job["kind"] == "generation" && (state == "failed" || state == "cancelled") && !job["submitted"].toBool())
            controls->addWidget(button("按当前输入重试", [this, id] { engine_.retryGeneration(id); refresh(true); }));
        if (state == "unknown")
            controls->addWidget(button("记录核对结论", [this, id] {
                bool ok = false;
                const auto conclusion = QInputDialog::getMultiLineText(this, "服务商核对结果", "记录已核实的任务状态、结果与依据", {}, &ok);
                if (!ok || conclusion.trimmed().isEmpty()) return;
                auto original = store_.job(id);
                original["resolution"] = conclusion;
                original["status"] = "cancelled";
                store_.putJob(original);
                refresh(true);
            }));
        controls->addWidget(button("执行记录", [this, job] {
            QDialog dialog(this);
            dialog.setWindowTitle("任务输入与执行记录");
            dialog.resize(900, 680);
            auto contents = new QVBoxLayout(&dialog);
            auto editor = new QPlainTextEdit(QString::fromUtf8(json(Access::developerTools() ? Access::publicValue(job) : Access::publicJob(job), true)));
            editor->setReadOnly(true);
            contents->addWidget(editor);
            dialog.exec();
        }));
        controls->addStretch();
        layout->addLayout(controls);
        for (const auto &value : job["result"].toObject()["media"].toArray()) {
            const auto medium = value.toObject();
            layout->addWidget(button("查看结果 · " + medium["name"].toString(), [this, medium] { reviewMedia(medium["id"].toString()); }));
        }
        if (job["kind"] == "export" && state == "succeeded")
            layout->addWidget(button("打开导出文件夹 ↗", [this, job] {
                QDesktopServices::openUrl(QUrl::fromLocalFile(store_.root() + "/exports/" + job["result"].toObject()["directory"].toString()));
            }));
    }
    if (visible.isEmpty())
        contentLayout_->addWidget(queueText(queueFilter_ == "video" ? "视频任务入队后，会在这里显示执行进度与生成结果。" : "当前分类暂无任务。", "muted"));
}

void Window::runQueueTests(const QString &directory) {
    QDir().mkpath(directory);
    refreshTimer_.stop();
    Array checks;
    auto record = [&](const QString &name, bool passed) { checks.append(Object{{"name", name}, {"passed", passed}}); };
    auto control = [&](const QString &name) {
        for (auto button : findChildren<QPushButton *>(name))
            if (button->isVisible()) return button;
        throw Failure("缺少可见的队列操作入口 " + name);
    };
    try {
        QTcpServer server;
        if (!server.listen(QHostAddress::LocalHost)) throw Failure("本地协议测试服务启动失败");
        store_.setSetting("generation", {
            {"base_url", QString("http://127.0.0.1:%1").arg(server.serverPort())},
            {"workflow", Object{{"1", Object{{"class_type", "QueueFixture"}, {"inputs", Object{{"text", ""}}}}}}},
            {"bindings", Object{{"prompt", Array{"1", "text"}}, {"references", Array{}}}}});
        const auto project = store_.create("视频生成队列 · 隔离验证");
        const auto pid = project["id"].toString();
#if FBWX_DEVELOPER_BUILD
        const QString fixtureRoute = "comfy-video";
#else
        const QString fixtureRoute = "queue-fixture-video";
        const QString epoch = "queue-test-epoch";
        store_.setSetting("canvas-session", {{"account_id", "queue-fixture-owner"}, {"identity_epoch", epoch}});
        const Object model{{"id", fixtureRoute}, {"name", "隔离视频工具"}, {"output", "video"}, {"configured", true},
            {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}}};
        const Object catalog{{"identity_epoch", epoch}, {"models", Array{model}}};
        store_.setSetting("desktop-media-catalog", catalog);
#endif
        auto document = CanvasCore::fresh("视频队列验证");
        QStringList ids;
        for (int index = 1; index <= 5; ++index) {
            const auto id = QString("video_G0%1").arg(index);
            ids.append(id);
            document = CanvasCore::add(document, "video", {index * 340., 0},
                {{"name", QString("G0%1 · 本地测试视频").arg(index)}, {"text", id}, {"provider_model", fixtureRoute},
                 {"seconds", 1}, {"generation_mode", "text"}});
            auto nodes = document["nodes"].toArray();
            auto node = nodes.last().toObject();
            node["id"] = id;
            nodes[nodes.size() - 1] = node;
            document["nodes"] = nodes;
        }
        store_.saveCanvas(pid, 0, {{"document", document}});
        auto chat = store_.enqueue(pid, "agent", {{"text", "已完成聊天记录"}});
        chat["status"] = "succeeded";
        store_.putJob(chat);
        loadProject(pid);
        root_->setCurrentWidget(workspace_);
        queueFilter_ = "video";
        showStage(5);
        QApplication::processEvents();
        auto table = findChild<QTableWidget *>("videoQueueDrafts");
        record("视频排产列出五个实际节点", table && table->rowCount() == 5);
        bool chatVisible = false;
        for (auto widget : findChildren<QWidget *>())
            chatVisible = chatVisible || (widget->property("queue_job_id").toString() == chat["id"].toString() && widget->isVisible());
        record("视频队列默认隐藏聊天记录且使用完整工作区", findChild<QWidget *>("composerWrap")->isHidden() && !chatVisible);
        control("queueSelectAll")->click();
        QApplication::processEvents();
        record("选择排产镜头可启用批量提交", videoQueueSelection_[pid].size() == 5 && control("queueSubmitSelected")->isEnabled());
        refresh(true);
        QApplication::processEvents();
        record("自动刷新保留排产勾选", videoQueueSelection_[pid].size() == 5);
        grab().save(directory + "/video-queue-ready.png");
#if FBWX_DEVELOPER_BUILD
        const auto file = directory + "/queue-fixture.mp4";
        QProcess ffmpeg;
        ffmpeg.start(engine_.ffmpeg(), {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=0x71816b:s=96x160:r=24",
            "-t", "1", "-an", "-c:v", "mpeg4", "-pix_fmt", "yuv420p", "-y", file});
        if (!ffmpeg.waitForFinished(15000) || ffmpeg.exitCode() != 0)
            throw Failure("测试视频制作失败 " + QString::fromUtf8(ffmpeg.readAllStandardError()));
        const auto video = readBytes(file);
        QStringList submitted;
        QMap<QString, QString> targets;
        bool failedOnce = false;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (auto socket = server.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
                    *buffer += socket->readAll();
                    const int split = buffer->indexOf("\r\n\r\n");
                    if (split < 0) return;
                    const auto header = buffer->left(split);
                    const auto size = QRegularExpression("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption)
                        .match(QString::fromLatin1(header)).captured(1).toInt();
                    if (buffer->size() < split + 4 + size) return;
                    const auto path = header.split(' ').value(1);
                    QByteArray body = "{}", type = "application/json";
                    if (path == "/prompt") {
                        const auto request = QJsonDocument::fromJson(buffer->mid(split + 4, size)).object();
                        const auto remote = request["prompt_id"].toString();
                        const auto target = request["prompt"].toObject()["1"].toObject()["inputs"].toObject()["text"].toString();
                        submitted.append(target);
                        targets[remote] = target;
                        body = json(Object{{"prompt_id", remote}});
                    } else if (path.startsWith("/history/")) {
                        const auto remote = QString::fromUtf8(path.mid(9));
                        if (targets[remote] == "video_G03" && !failedOnce) {
                            failedOnce = true;
                            body = json(Object{{remote, Object{{"status", Object{{"status_str", "error"}}}}}});
                        } else {
                            body = json(Object{{remote, Object{{"status", Object{{"completed", true}}},
                                {"outputs", Object{{"9", Object{{"videos", Array{Object{{"filename", "fixture.mp4"}, {"type", "output"}}}}}}}}}}});
                        }
                    } else if (path.startsWith("/view")) {
                        body = video;
                        type = "video/mp4";
                    }
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) +
                        "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        control("queueSubmitSelected")->click();
        const auto duplicate = engine_.enqueueCanvasBatch(store_, pid, ids);
        record("界面批量提交真实入队且重复操作复用五项", duplicate["reused"] == 5 && duplicate["queued"] == 0);
        QString last;
        for (const auto &value : store_.jobs(pid)) {
            const auto job = value.toObject();
            if (job["payload"].toObject()["plan"].toObject()["target_id"] == "video_G05") last = job["id"].toString();
        }
        engine_.cancel(last);
        record("等待中的视频可以移出队列", store_.job(last)["status"] == "cancelled");
        engine_.retryGeneration(last);
        auto wait = [&] {
            QElapsedTimer deadline;
            deadline.start();
            bool active;
            do {
                QEventLoop loop;
                QTimer::singleShot(30, &loop, &QEventLoop::quit);
                loop.exec();
                active = engine_.active();
                for (const auto &value : store_.jobs(pid)) active = active || value.toObject()["status"] == "queued";
            } while (active && deadline.elapsed() < 20000);
            if (active) throw Failure("视频队列隔离验证超时");
        };
        wait();
        record("视频按五组顺序真实执行且失败后继续后续任务", submitted == ids && failedOnce);
        QString failed, successful;
        for (const auto &value : store_.jobs(pid)) {
            const auto job = value.toObject();
            if (job["status"] == "failed") failed = job["id"].toString();
            if (isVideoGeneration(job) && job["status"] == "succeeded") successful = job["id"].toString();
        }
        refresh(true);
        QApplication::processEvents();
        grab().save(directory + "/video-queue-failure.png");
        QPushButton *retry = nullptr;
        for (auto widget : findChildren<QWidget *>()) {
            if (widget->property("queue_job_id") != failed || !widget->isVisible()) continue;
            for (auto button : widget->findChildren<QPushButton *>()) if (button->text() == "按当前输入重试") retry = button;
        }
        if (!retry) throw Failure("失败任务缺少可用重试入口");
        retry->click();
        wait();
        int completed = 0;
        bool actualMedia = true;
        for (const auto &value : store_.jobs(pid)) {
            const auto job = value.toObject();
            if (!isVideoGeneration(job) || job["status"] != "succeeded") continue;
            ++completed;
            const auto media = job["result"].toObject()["media"].toArray();
            actualMedia = actualMedia && media.size() == 1 && media.first().toObject()["kind"] == "video";
        }
        record("失败任务从界面重试并归档五份视频任务结果", completed == 5 && actualMedia && submitted.size() == 6);
        auto legacy = store_.canvas(pid);
        auto legacyDocument = legacy["document"].toObject();
        auto legacyNodes = legacyDocument["nodes"].toArray();
        for (int index = 0; index < legacyNodes.size(); ++index) {
            auto node = legacyNodes[index].toObject(), data = node["data"].toObject();
            if (data["director_job"] != successful) continue;
            data["director_media"] = "video";
            node["data"] = data;
            legacyNodes[index] = node;
        }
        legacyDocument["nodes"] = legacyNodes;
        legacy["document"] = legacyDocument;
        store_.saveCanvas(pid, legacy["revision"].toInt(), legacy);
        auto recover = store_.job(successful);
        recover["status"] = "unknown";
        store_.putJob(recover);
        engine_.resume(successful);
        wait();
        record("按原任务号找回结果保持提交次数", store_.job(successful)["status"] == "succeeded" && submitted.size() == 6);
        int results = 0;
        for (const auto &value : store_.canvas(pid)["document"].toObject()["nodes"].toArray())
            if (value.toObject()["data"].toObject()["asset_role"] == "result") {
                ++results;
            }
        checks.append(Object{{"name", "结果回写五个画布候选且兼容旧版记录找回"}, {"passed", results == 5},
            {"result_nodes", results}, {"nodes", store_.canvas(pid)["document"].toObject()["nodes"].toArray().size()}});
#else
        store_.setSetting("desktop-media-catalog", {});
        refresh(true);
        QApplication::processEvents();
        record("模型失效后清理不可排产勾选并禁用提交", videoQueueSelection_[pid].isEmpty() &&
            !control("queueSelectAll")->isEnabled() && !control("queueSubmitSelected")->isEnabled());
        store_.setSetting("desktop-media-catalog", catalog);
        record("普通版保留排产界面并隔离本机私有执行器", !Access::developmentBuild());
#endif
        queueFilter_ = "other";
        refresh(true);
        QApplication::processEvents();
        bool other = false;
        for (auto widget : findChildren<QWidget *>())
            other = other || (widget->property("queue_job_id").toString() == chat["id"].toString() && widget->isVisible());
        record("其他任务分类保留原聊天执行记录", other);
        queueFilter_ = "video";
        refresh(true);
        QEventLoop settle;
        QTimer::singleShot(120, &settle, &QEventLoop::quit);
        settle.exec();
        record("重试成功后待处理计数排除已接续的失败记录", findChild<QLabel *>("queueTotals")->text().endsWith("待处理 0"));
        bool unclipped = true;
        for (auto widget : findChildren<QWidget *>())
            if (widget->property("queue_job_id").isValid() && widget->isVisible())
                unclipped = unclipped && widget->height() >= widget->layout()->minimumSize().height();
        for (auto drafts : findChildren<QTableWidget *>("videoQueueDrafts"))
            if (drafts->isVisible()) unclipped = unclipped && drafts->parentWidget()->height() > drafts->geometry().bottom();
        record("多个视频结果展示时卡片与排产表保持完整高度", unclipped);
        grab().save(directory + "/video-queue-complete.png");
    } catch (const std::exception &failure) {
        checks.append(Object{{"name", "视频队列验证运行"}, {"passed", false}, {"error", Access::publicText(QString::fromUtf8(failure.what()))}});
    }
    int failures = 0;
    for (const auto &value : checks) failures += !value.toObject()["passed"].toBool();
    writeBytes(directory + "/queue-tests.json", json(Object{{"checks", checks}, {"failures", failures},
        {"scope", "isolated local HTTP protocol server, synthetic one-second MP4, native queue UI and real media archival"},
        {"paid_generation", false}}, true));
    QCoreApplication::exit(failures ? 1 : 0);
}
