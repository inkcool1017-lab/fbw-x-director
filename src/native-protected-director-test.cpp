#include "native-protected-director.h"
#include "local-director-turn.h"
#include "production-task.h"
#include "model-selection.h"
#include "direction-review.h"
#include "asset-inspection.h"
#include "access.h"
#include "harness-director-turn.h"
#include "harness-director-runtime.h"
#include "harness-sdk.h"
#include "production-overview.h"
#include "documents.h"
#include "workspace-permissions.h"
#include "local-provider.h"
#include <QScopeGuard>
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object completed(const Object &request, const QString &text, const Array &calls = {}) {
    Object result{{"status", "completed"}, {"run_id", request["run_id"]}, {"seq", request["seq"]},
        {"content", text}, {"tool_calls", calls}, {"continue_required", false},
        {"finish_reason", calls.isEmpty() ? "stop" : "tool_calls"}};
    if (request["role"] == "direction_review") { result["evidence_verified"] = true; result["verification_required"] = false; result["review_stage"] = "verified"; }
    return result;
}
Object call(const QString &id, const QString &name, const Object &args) {
    return {{"id", id}, {"type", "function"}, {"function", Object{{"name", name}, {"arguments", QString::fromUtf8(json(args))}}}};
}
Object proof(const Object &request, const QString &skillRoot) {
    Object sources;
#if FBWX_DEVELOPER_BUILD
    for (const auto &value : Rules(skillRoot).read("P1", 0, {}, "wan3")["documents"].toArray()) {
        const auto document = value.toObject();
        if (QStringList{"references/wan3-execution.md", "references/wan3-official.md"}.contains(document["name"].toString()))
            sources[document["name"].toString()] = document["sha256"];
    }
#else
    Q_UNUSED(skillRoot);
    sources = {{"references/wan3-execution.md", QString(64, 'a')}, {"references/wan3-official.md", QString(64, 'b')}};
#endif
    const auto selection = ModelSelection::state(request["input"].toObject()["current_project"].toObject());
    const auto basis = digest(sources);
    return {{"run_id", request["run_id"]}, {"role", "main"}, {"scope", "model_rules"},
        {"coverage", true}, {"family", "wan3"}, {"selection_id", selection["selection_id"]},
        {"rules_basis", basis}, {"source_hashes", sources}, {"wan_skill_hash", sources["references/wan3-official.md"]}};
}
Object selectionFixture(Store &store, const QString &directory) {
    auto project = store.create("多候选与人工交接隔离样例"); const auto pid = project["id"].toString();
    Array versions, media;
    const QList<QColor> colors{Qt::gray, Qt::blue, Qt::green};
    for (int index = 0; index < colors.size(); ++index) {
        QImage pixels(32, 32, QImage::Format_RGB32); pixels.fill(colors[index]);
        const auto path = directory + "/v" + QString::number(index + 1) + ".png";
        need(pixels.save(path), "隔离候选图片写入失败");
        const auto item = store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
        media.append(item); versions.append(Object{{"id", "v" + QString::number(index + 1)}, {"media_id", item["id"]}});
    }
    project = store.save(pid, project["revision"].toInt(), {{"assets", Array{Object{{"id", "A"}, {"kind", "prop"},
        {"title", "灰色道具"}, {"description", "合成方块道具"}, {"versions", versions}, {"adopted", ""}}}}}, "隔离候选归档");
    store.setSetting("canvas-session", {{"identity_epoch", "handoff-fixture"}, {"account_id", "handoff-owner"}});
    return {{"project", project}, {"media", media}};
}
QString selectionObservation() {
    Object checks;
    for (const auto &key : {"identity", "state", "geometry", "material", "framing", "requirements"})
        checks[key] = Object{{"status", "passed"}, {"observed", "实际合成道具像素"}, {"expected", "当前合成资产设定"},
            {"evidence", "仅作正常工具链的合成像素夹具"}, {"repair", ""}};
    return QString::fromUtf8(json(Object{{"checks", checks}, {"evidence", "合成原件观察回执"}}));
}
}

Array protectedDirectorTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        if (QCoreApplication::arguments().contains("--only-bridge-recovery") && !name.startsWith("Harness 工具已回执后连续断开")) return;
        if (QCoreApplication::arguments().contains("--only-video-continuation") && !name.startsWith("十二镜SD2.5原会话续接")) return;
        qInfo().noquote() << "[protected-director-test] BEGIN" << name;
        try {
            run(); checks.append(Object{{"name", name}, {"passed", true}});
            qInfo().noquote() << "[protected-director-test] PASS" << name;
        } catch (const std::exception &error) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
            qInfo().noquote() << "[protected-director-test] FAIL" << name << QString::fromUtf8(error.what());
        }
    };
    QTemporaryDir temporary;
    Store store(temporary.path());
    store.setSetting("canvas-session", {{"identity_epoch", "director-fixture"}, {"account_id", "director-owner"}});
    Engine engine(store.root(), appRoot, skillRoot);
    engine.timer_.stop();
    auto project = store.create("受保护导演原生工具协议", "甲听见敲门后抬眼。");
    const auto pid = project["id"].toString();
    auto captureInitialRequest = [&](Store &archive, Object &current) {
        archive.setSetting("canvas-session", {{"identity_epoch", "history-order-fixture"}, {"account_id", "history-owner"}});
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        Object captured; int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; captured = request;
            return completed(request, "已按当前合成任务范围结束。");
        };
        executor.runProtectedAgent(archive, current, {}, [](const QString &) {});
        need(calls == 1 && captured.value("seq") == 0 && captured.value("input").toObject().value("current_user_job_id") == current.value("id"), "当前任务身份或回合被历史替代");
        need(captured.value("input").toObject().value("request") == current.value("payload").toObject().value("text"), "当前用户原文未精确投影");
        return captured;
    };
    auto historyJob = [](Store &archive, const QString &projectId, double created, const QString &request, const QString &answer, const QString &status) {
        auto previous = archive.enqueue(projectId, "agent", {{"text", request}, {"actor", "user"}});
        previous["created"] = created; previous["status"] = status; previous["result"] = Object{{"summary", answer}};
        archive.putJob(previous); return previous;
    };
    const auto harnessDirectory = qEnvironmentVariable("FBWX_OFFLINE_HARNESS_RUNTIME");
    const auto harnessFixture = qEnvironmentVariable("FBWX_OFFLINE_HARNESS_PROVIDER");
    if (Access::offlineTest() && !harnessDirectory.isEmpty()) test("本机加密导演资料和直连回合按原账号保存并复用", [&] {
        QTemporaryDir temporary;
        need(temporary.isValid(), "无法建立本机部署验收目录");
        Store data(temporary.path());
        const QString owner = "local-director-fixture-owner";
        const QString model = "claude-sonnet-5-5";
        data.setSetting("canvas-session", {{"account_id", owner}, {"identity_epoch", "local-fixture-epoch"}});
        data.setSetting("local-director", {{"enabled", true}, {"account_id", owner},
            {"base_url", "https://fixture.invalid/v1"}, {"model", model}, {"api_key", "fixture-local-key"}});
        const QString privateRule = "本机资料页测试内容";
        Object documents{{"SKILL.md", privateRule},
            {"references/story_bible.md", "故事理解"}, {"references/emotion_curve.md", "情绪变化"},
            {"references/local-integration-policy.md", "制作流程"}};
        const Object pack{{"format", "fbwx-local-director/1"}, {"owner", owner}, {"version", "fixture-1"}, {"documents", documents}};
        const auto packPath = QDir(temporary.path()).filePath("local-config/director.pack");
        writeBytes(packPath, json(pack));
        bool plaintextRefused = false;
        try { LocalDirectorTurn::configuration(data); } catch (const Failure &) { plaintextRefused = true; }
        need(plaintextRefused, "发布客户端接受未加密的导演资料");
        writeBytes(packPath, Access::protect(json(pack)));
        const auto config = LocalDirectorTurn::configuration(data);
        need(config["orchestration"] == "harness-local-v1" && config["rules_version"] == "fixture-1" &&
             !json(config).contains("fixture-local-key") && !json(config).contains("fixture.invalid") &&
             !readBytes(packPath).contains(privateRule.toUtf8()), "公开配置泄露本机设置或资料");
        const auto project = data.create("本机导演验收");
        Engine engine(temporary.path(), appRoot, skillRoot);
        engine.timer_.stop();
        auto job = engine.startAgent(project["id"].toString(), "只读取当前项目", "Sonnet 5.5", {}, "harness-local-v1");
        const auto id = job["id"].toString();
        const Object input{{"current_project", project}, {"request", "只读取当前项目"}};
        Object request{{"run_id", id}, {"request_id", id + "-0"}, {"seq", 0}, {"role", "main"}, {"input", input},
            {"tool_results", Array{}}, {"tools", engine.toolDefinitions()["tools"]}};
        job["protected_pending_request"] = request;
        data.putJob(job);
        int dispatches = 0;
        const auto provider = [&](const QUrl &endpoint, const QByteArray &body) {
            const auto sent = QJsonDocument::fromJson(body).object();
            need(endpoint.toString() == "https://fixture.invalid/v1/chat/completions" && sent["model"] == model &&
                 !body.contains("fixture-local-key") && !body.contains(owner.toUtf8()), "本机模型线路混入了账号或凭据");
            ++dispatches;
            if (dispatches == 1) {
                need(body.contains(privateRule.toUtf8()), "当前阶段未加载本机导演资料");
                const Object toolFragment{{"index", 0}, {"id", "project-once"},
                    {"function", Object{{"name", "read_project"}}}};
                const Object delta{{"tool_calls", Array{toolFragment}}};
                return "data: " + json(Object{{"choices", Array{Object{{"finish_reason", "tool_calls"}, {"delta", delta}}}}}) +
                    "\n\ndata: [DONE]\n\n";
            }
            need(body.contains("project-once") && body.contains("role\":\"tool"), "原生工具回执未接回本机模型");
            const Object delta{{"content", "已读回项目。"}, {"reasoning_summary", "已核对当前项目"},
                {"reasoning_content", "raw-reasoning-fixture"}};
            return "data: " + json(Object{{"choices", Array{Object{{"finish_reason", "stop"}, {"delta", delta}}}}}) +
                "\n\ndata: [DONE]\n\n";
        };
        const auto first = LocalDirectorTurn::run(data, request, {}, provider);
        need(first["tool_calls"].toArray().size() == 1 &&
             first["tool_calls"].toArray().first().toObject()["function"].toObject()["arguments"] == "{}" &&
             dispatches == 1 && LocalDirectorTurn::receipt(data, request) == first &&
             LocalDirectorTurn::run(data, request, {}, provider) == first, "本机模型原回执无法复用");
        request["request_id"] = id + "-1";
        request["seq"] = 1;
        request.remove("tools");
        request["tool_results"] = Array{Object{{"tool_call_id", "project-once"}, {"content", Object{{"revision", 1}}}}};
        job["protected_pending_request"] = request;
        data.putJob(job);
        QString liveSummary;
        const auto streamed = LocalDirectorTurn::run(data, request, {}, provider, [&](const QString &text) { liveSummary = text; });
        need(streamed["content"] == "已读回项目。" && liveSummary == "已核对当前项目" &&
             streamed["thinking_summary"] == liveSummary && !json(streamed).contains("raw-reasoning-fixture") && dispatches == 2,
             "本机导演未完成读取、流式摘要和续行");
        job["status"] = "succeeded";
        job.remove("protected_pending_request");
        data.putJob(job);
        const auto autonomous = engine.startAgent(project["id"].toString(), "只读取项目再回复", "Sonnet 5.5", {}, "harness-local-v1");
        int harnessRequests = 0, safelyRejected = 0;
        engine.protectedTransport_ = [&](const Object &wire) {
            if (safelyRejected++ == 0)
                throw ServiceFailure("fixture rate limit", 429, false, {{"code", "rate_limit_exceeded"}});
            ++harnessRequests;
            need(wire["_fixture_endpoint"] == "https://fixture.invalid/v1/chat/completions" &&
                 wire["model"] == model && wire["stream"].toBool(), "真实原生入口没有选用本机导演线路");
            const Object tool{{"id", "read-native"}, {"type", "function"},
                {"function", Object{{"name", "read_project"}, {"arguments", Object{}}}}};
            const auto assistantMessage = harnessRequests == 1 ?
                Object{{"content", ""}, {"tool_calls", Array{tool}}} :
                Object{{"content", "通过本机工具读回当前项目。"}};
            if (harnessRequests == 2) {
                const auto messages = wire["messages"].toArray();
                bool sawNativeReply = false;
                for (const auto &value : messages) {
                    const auto message = value.toObject();
                    sawNativeReply |= message["role"] == "tool" && message["tool_call_id"] == "read-native" &&
                        message["content"].toString().contains("本机导演验收");
                }
                need(sawNativeReply, "Claude 未收到实际原生工具回执");
            }
            return Object{{"choices", Array{Object{{"finish_reason", harnessRequests == 1 ? "tool_calls" : "stop"},
                                                    {"message", assistantMessage}}}}};
        };
        engine.execute(autonomous["id"].toString(), std::make_shared<std::atomic_bool>(false));
        const auto completedJob = data.job(autonomous["id"].toString());
        const auto result = completedJob["result"].toObject();
        need(safelyRejected == 3 && harnessRequests == 2 && completedJob["status"] == "succeeded" && result["harness_tools"] == 1 &&
            result["summary"] == "通过本机工具读回当前项目。", "本机导演真实入口未完成工具循环");
        const auto pid = project["id"].toString();
        auto documentJob = engine.startAgent(pid, "整理商品卖点并交付 Markdown 文件", "Sonnet 5.5", {}, "harness-local-v1");
        const Object document{{"filename", "商品海报文案.md"}, {"content", "# 商品海报\n\n原料与尺寸按原资料填写。"}};
        int documentTurns = 0;
        QString documentId;
        engine.protectedTransport_ = [&](const Object &wire) {
            ++documentTurns;
            bool offered = false;
            for (const auto &value : wire["tools"].toArray())
                offered |= value.toObject()["function"].toObject()["name"] == "save_workspace_document";
            need(offered, "本机 Claude 回合未获得文档交付工具");
            Object message;
            if (documentTurns == 1) {
                message["tool_calls"] = Array{Object{{"id", "save-document"}, {"type", "function"},
                    {"function", Object{{"name", "save_workspace_document"}, {"arguments", document}}}}};
            } else {
                for (const auto &value : wire["messages"].toArray()) {
                    const auto item = value.toObject();
                    if (item["role"] == "tool" && item["tool_call_id"] == "save-document") {
                        const auto receipt = QJsonDocument::fromJson(item["content"].toString().toUtf8()).object();
                        if (receipt["status"] == "saved") documentId = receipt["media_id"].toString();
                    }
                }
                need(!documentId.isEmpty(), "模型未收到可查看的文档回执");
                message["content"] = "商品海报文案已保存。";
            }
            return Object{{"choices", Array{Object{{"finish_reason", documentTurns == 1 ? "tool_calls" : "stop"}, {"message", message}}}}};
        };
        engine.execute(documentJob["id"].toString(), std::make_shared<std::atomic_bool>(false));
        documentJob = data.job(documentJob["id"].toString());
        need(!documentId.isEmpty(), "文档工具没有保存可回读文件");
        const auto text = Documents::excerpt(data, pid, documentId).value("text");
        const auto actions = documentJob["result"].toObject()["actions"].toArray();
        need(documentTurns == 2 && documentJob["status"] == "succeeded" && text == document["content"] &&
             actions.size() == 1 && actions.first().toObject()["document_id"] == documentId,
             "真实工具入口未保存文档或未给聊天留成果链接");
        const auto replay = engine.callTool(data, pid, "save_workspace_document", document, documentJob);
        need(replay["reused"].toBool() && replay["media_id"] == documentId && data.media(pid).size() == 1,
             "重取文档产生重复成果");
        for (const auto &filename : {QString("../out.md"), QString("NUL.txt"), QString("payload.ps1")}) {
            bool refused = false;
            auto invalid = document; invalid["filename"] = filename;
            try { engine.callTool(data, pid, "save_workspace_document", invalid, documentJob); }
            catch (const Failure &) { refused = true; }
            need(refused && data.media(pid).size() == 1, "错误文件名没有被拒绝");
        }
        auto revised = document; revised["content"] = "# 更新后的商品海报";
        const auto revision = engine.callTool(data, pid, "save_workspace_document", revised, documentJob);
        need(!revision["reused"].toBool() && revision["media_id"] != documentId && data.media(pid).size() == 2 &&
             Documents::excerpt(data, pid, documentId)["text"] == document["content"],
             "改稿覆盖了原先保存的文件");
        QTemporaryDir output;
        need(output.isValid(), "无法准备输出权限验收目录");
        WorkspacePermissions::configure(data, pid, "ask", output.path());
        for (const bool allow : {true, false}) {
            const auto filename = QString(allow ? "批准的商品文案.md" : "拒绝的商品文案.md");
            const auto destination = output.filePath(filename);
            int fileTurns = 0;
            engine.protectedTransport_ = [&](const Object &wire) {
                ++fileTurns;
                Object message;
                if (fileTurns == 1)
                    message["tool_calls"] = Array{Object{{"id", "copy-document"}, {"type", "function"}, {"function",
                        Object{{"name", WorkspacePermissions::exportTool},
                               {"arguments", Object{{"media_id", documentId}, {"filename", filename}}}}}}};
                else {
                    bool sawReceipt = false;
                    for (const auto &value : wire["messages"].toArray()) {
                        const auto item = value.toObject();
                        if (item["role"] != "tool" || item["tool_call_id"] != "copy-document") continue;
                        const auto receipt = QJsonDocument::fromJson(item["content"].toString().toUtf8()).object();
                        sawReceipt = receipt["status"] == (allow ? "saved" : "denied") && !item["content"].toString().contains(output.path());
                    }
                    need(sawReceipt, "文件权限结果没有准确返回给 Claude，或传出了本机绝对路径");
                    message["content"] = "已处理文档权限回执。";
                }
                return Object{{"choices", Array{Object{{"finish_reason", fileTurns == 1 ? "tool_calls" : "stop"}, {"message", message}}}}};
            };
            const auto fileJob = engine.startAgent(pid, "把文案文件保存到输出文件夹", "Sonnet 5.5", {}, "harness-local-v1");
            const auto fileId = fileJob["id"].toString();
            engine.execute(fileId, std::make_shared<std::atomic_bool>(false));
            const auto waiting = data.job(fileId);
            const auto approval = waiting["workspace_approval"].toObject();
            need(waiting["status"] == "unknown" && approval["state"] == "waiting" && approval["filename"] == filename &&
                 ProductionOverview::hasVerifiedOriginal(waiting) && fileTurns == 1 && !QFileInfo::exists(destination),
                 "逐项批准没有暂停在写入前，或丢失原模型回执");
            bool rawResumeRefused = false;
            try { engine.resume(fileId); } catch (const Failure &) { rawResumeRefused = true; }
            need(rawResumeRefused, "普通恢复操作绕开了明确的文件批准");
            engine.resolveWorkspacePermission(pid, fileId, approval["id"].toString(), allow);
            engine.execute(fileId, std::make_shared<std::atomic_bool>(false));
            need(data.job(fileId).value("status") == "succeeded" && fileTurns == 2 &&
                 QFileInfo::exists(destination) == allow &&
                 (!allow || readBytes(destination) == document["content"].toString().toUtf8()),
                 "批准或拒绝没有正确续行，或原回合重复扣用了模型请求");
        }
        const Object copyArgs{{"media_id", documentId}, {"filename", "待发布.md"}};
        const auto destination = output.filePath("待发布.md");
        WorkspacePermissions::configure(data, pid, "assisted", output.path());
        const auto newFile = WorkspacePermissions::prepare(data, pid, copyArgs);
        need(!newFile["permission_required"].toBool(), "帮助批准模式错误拦截新文档");
        WorkspacePermissions::copy(data, pid, copyArgs, newFile);
        writeBytes(destination, "旧文档");
        const auto offered = WorkspacePermissions::prepare(data, pid, copyArgs);
        need(offered["permission_required"].toBool(), "帮助批准模式未确认覆盖已有文档");
        WorkspacePermissions::configure(data, pid, "full", output.path());
        const auto unrestricted = WorkspacePermissions::prepare(data, pid, copyArgs);
        need(!unrestricted["permission_required"].toBool(), "工作区完全访问模式仍请求确认");
        writeBytes(destination, "用户刚修改的文档");
        bool stale = false;
        try { WorkspacePermissions::copy(data, pid, copyArgs, unrestricted); } catch (const Failure &) { stale = true; }
        need(stale && readBytes(destination) == QByteArray("用户刚修改的文档"), "目标文件变化后覆盖了用户编辑");
        const auto replacement = WorkspacePermissions::copy(data, pid, copyArgs, WorkspacePermissions::prepare(data, pid, copyArgs));
        need(QFileInfo::exists(output.filePath(replacement["backup_filename"].toString())) &&
             readBytes(output.filePath(replacement["backup_filename"].toString())) == QByteArray("用户刚修改的文档") &&
             readBytes(destination) == document["content"].toString().toUtf8(), "自动替换没有保留可核对的备份");
        auto breakout = copyArgs; breakout["filename"] = "../越界.md";
        bool outside = false;
        try { WorkspacePermissions::prepare(data, pid, breakout); } catch (const Failure &) { outside = true; }
        need(outside, "工作区完全访问绕开了输出目录");
        data.setSetting("canvas-session", {{"account_id", "other-owner"}, {"identity_epoch", "another-session"}});
        need(WorkspacePermissions::settings(data, pid).isEmpty(), "输出授权泄露至其他账号");
        bool crossAccountRefused = false;
        try { LocalDirectorTurn::configuration(data); } catch (const Failure &) { crossAccountRefused = true; }
        need(crossAccountRefused && dispatches == 2, "本机导演资料被其他账号访问");
    });
    if (Access::offlineTest() && !harnessDirectory.isEmpty())
        test("普通账号的通用附件任务沿原回合读取资料、生成报告并审批导出", [&] {
            QTemporaryDir directory, output;
            need(directory.isValid() && output.isValid(), "无法准备隔离工作区");
            Store data(directory.path());
            const auto pid = data.create("共享文档交付验收").value("id").toString();
            data.setSetting("canvas-session", {{"account_id", "ordinary-document-fixture"}, {"identity_epoch", "shared-document-fixture"}});
            WorkspacePermissions::configure(data, pid, "ask", output.path());
            Engine engine(data.root(), appRoot, skillRoot); engine.timer_.stop();
            const auto cancel = std::make_shared<std::atomic_bool>(false);
            const QString filename = "采购核对报告.md";
            const QString content = "# 采购核对报告\nA01 库存为 8，低于阈值 10，差 2。";
            const auto path = output.filePath(filename);
            const auto inventoryPath = directory.filePath("inventory.csv");
            const auto criteriaPath = directory.filePath("criteria.json");
            const QByteArray inventory = "sku,stock\nA01,8\n";
            const QByteArray criteria = R"({"threshold":10})";
            writeBytes(inventoryPath, inventory);
            writeBytes(criteriaPath, criteria);
            const auto inventoryId = data.ingest(pid, inventoryPath, probeMedia(inventoryPath, {})).value("id");
            const auto criteriaId = data.ingest(pid, criteriaPath, probeMedia(criteriaPath, {})).value("id");
            const Array attachments{inventoryId, criteriaId};

            for (const bool enabled : {false, true}) {
                const auto job = engine.startAgent(pid, "把库存和采购条件核对一下，写成 Markdown 报告并保存副本", "Sonnet 5.5",
                    attachments, "harness-v1", false, {}, enabled);
                need(job.value("production_task").toObject().isEmpty(), "通用资料核对被登记为影视制作");
                const auto jobId = job.value("id").toString();
                QSet<QString> requests;
                QString documentId;
                engine.protectedTransport_ = [&](const Object &request) {
                    const auto requestId = request.value("request_id").toString();
                    need(!requests.contains(requestId), "恢复文件审批时重复请求模型");
                    requests.insert(requestId);
                    const auto seq = request.value("seq").toInt(-1);
                    if (seq == 0) {
                        const auto tools = request.value("tools").toArray();
                        QSet<QString> offered;
                        for (const auto &entry : tools)
                            offered.insert(entry.toObject().value("function").toObject().value("name").toString());
                        need(offered.contains(WorkspacePermissions::saveTool) == enabled &&
                            offered.contains(WorkspacePermissions::exportTool) == enabled && offered.contains("read_project"),
                            "新旧服务的工具清单不正确");
                        const auto evidence = qEnvironmentVariable("FBWX_THINKING_QA_DIR");
                        if (enabled && !evidence.isEmpty()) {
                            need(QDir().mkpath(evidence), "无法写入工具清单验收证据");
                            writeBytes(QDir(evidence).filePath("shared-director-tools.json"), json(tools));
                        }
                        const auto brief = request.value("input").toObject();
                        need(brief.value("attachments") == attachments && !brief.contains("native_completion_guard") &&
                             brief.value("document_excerpts").toArray().size() == 2, "原始附件未进入通用任务或被影视条件拦截");
                        if (!enabled)
                            return completed(request, {}, {call("save-report", WorkspacePermissions::saveTool,
                                {{"filename", filename}, {"content", content}})});
                        return completed(request, {}, {
                            call("read-stock", "read_document", {{"media_id", inventoryId}}),
                            call("read-criteria", "read_document", {{"media_id", criteriaId}})});
                    }
                    const auto receipts = request.value("tool_results").toArray();
                    const auto result = receipts.first().toObject().value("content").toObject();
                    if (!enabled) {
                        need(seq == 1 && result.value("error").isString(), "旧服务的未协商工具被执行");
                        return completed(request, "当前服务可继续对话。");
                    }
                    if (seq == 1) {
                        need(receipts.size() == 2 && result.value("text").toString().toUtf8() == inventory &&
                             receipts.last().toObject().value("content").toObject().value("text").toString().toUtf8() == criteria,
                             "通用任务未取得 CSV 和 JSON 实际正文");
                        return completed(request, {}, {call("save-report", WorkspacePermissions::saveTool,
                            {{"filename", filename}, {"content", content}})});
                    }
                    if (seq == 2) {
                        documentId = result.value("media_id").toString();
                        need(result.value("status") == "saved" && !documentId.isEmpty(), "未返回真实项目文档");
                        return completed(request, {}, {call("export-report", WorkspacePermissions::exportTool, {{"media_id", documentId}})});
                    }
                    need(seq == 3 && result.value("status") == "saved" &&
                        !QString::fromUtf8(json(result)).contains(output.path()), "保存回执不正确或外发了本机路径");
                    return completed(request, "核对报告已保存并另存副本。");
                };
                engine.execute(jobId, cancel);
                const auto first = data.job(jobId);
                if (!enabled) {
                    need(first.value("status") == "succeeded" && requests.size() == 2 && data.media(pid).size() == 2,
                         "旧服务的聊天或文件隔离回归");
                    continue;
                }
                const auto approval = first.value("workspace_approval").toObject();
                need(approval.value("state") == "waiting" && ProductionOverview::hasVerifiedOriginal(first) &&
                    requests.size() == 3 && !QFileInfo::exists(path) && readBytes(data.mediaPath(documentId, pid)) == content.toUtf8(),
                    "普通账号未等待文件决定或文档原件不一致");
                engine.resolveWorkspacePermission(pid, jobId, approval.value("id").toString(), true);
                engine.execute(jobId, cancel);
                need(data.job(jobId).value("status") == "succeeded" && requests.size() == 4 && readBytes(path) == content.toUtf8(),
                    "批准后未从同一回合完成文档导出");
            }
        });
    if (Access::offlineTest() && !harnessDirectory.isEmpty()) for (const bool restart : {false, true})
        test(restart ? "Harness 正式入口在入队前中断，核对并继续原回合，无重复模型调用" :
            "正常聊天入口由 Harness 发起每次请求及原生工具，资产只入队一次", [&] {
            QTemporaryDir directory;
            need(directory.isValid(), "隔离项目目录无法创建");
            Store data(directory.path());
            const auto projectId = data.create("Harness 聊天入口验证")["id"].toString();
            const QString epoch = "harness-chat-epoch";
            data.setSetting("canvas-session", {{"account_id", "harness-chat-owner"}, {"identity_epoch", epoch}});
            const Object route{{"id", "fixture-image"}, {"name", "隔离图像线路"}, {"output", "image"}, {"configured", true},
                {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 0}, {"default_for", Array{"asset"}},
                {"formats", Array{"provider"}}, {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
                {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
            data.setSetting("desktop-media-catalog", {{"models", Array{route}}, {"identity_epoch", epoch}});
            auto engine = std::make_unique<Engine>(data.root(), appRoot, skillRoot); engine->timer_.stop();
            const auto started = engine->startAgent(projectId, "确认生成两项角色资产，不要生成分镜图", "Sonnet 5.5", {}, "harness-v1");
            const auto jobId = started["id"].toString();
            QSet<QString> modelRequests;
            const auto cancel = std::make_shared<std::atomic_bool>(false);
            const auto transport = [&](const Object &request) {
                const auto id = request["request_id"].toString();
                need(!modelRequests.contains(id), "原模型请求重复发出");
                modelRequests.insert(id);
                switch (request["seq"].toInt()) {
                case 0: return completed(request, {}, Array{call("read-old", "read_project", {})});
                case 1: return completed(request, {}, Array{
                    call("actor-a", "define_asset", {{"asset_id", "ACTOR"}, {"title", "女主"}, {"kind", "character"}, {"description", "女主全身定妆照"}}),
                    call("actor-b", "define_asset", {{"asset_id", "COMPANION"}, {"title", "同行人"}, {"kind", "character"}, {"description", "同行人全身定妆照"}})});
                case 2:
                    if (restart) cancel->store(true);
                    return completed(request, {}, Array{call("asset-batch", "enqueue_asset_batch", {{"asset_ids", Array{"ACTOR", "COMPANION"}}})});
                case 3: return completed(request, {}, Array{call("check-same-batch", "enqueue_asset_batch", {{"asset_ids", Array{"ACTOR", "COMPANION"}}})});
                default: return completed(request, "两项资产已取得原生入队回执。");
                }
            };
            engine->protectedTransport_ = transport;
            engine->execute(jobId, cancel);
            if (restart) {
                const auto interrupted = data.job(jobId);
                need(ProductionOverview::hasVerifiedOriginal(interrupted) && modelRequests.size() == 3 &&
                    ProductionTask::state(data, interrupted)["enqueued_count"] == 0, "中断时未保留原生成回执或提前提交");
                engine.reset();
                cancel->store(false);
                engine = std::make_unique<Engine>(data.root(), appRoot, skillRoot); engine->timer_.stop();
                engine->protectedTransport_ = transport;
                engine->resume(jobId, true);
                engine->execute(jobId, cancel);
                need(ProductionOverview::hasVerifiedOriginal(data.job(jobId)) && modelRequests.size() == 3 &&
                    ProductionTask::state(data, data.job(jobId))["enqueued_count"] == 0, "核对回执意外重发模型或执行了制作");
                engine->resume(jobId);
                engine->execute(jobId, cancel);
            }
            const auto saved = data.job(jobId);
            const auto task = ProductionTask::state(data, saved);
            need(saved["status"] == "succeeded", "Harness 入口未完成 · " + saved["error"].toString() +
                " · " + QString::fromUtf8(json(saved["service_diagnostic"])));
            const auto result = saved["result"].toObject();
            const auto runtimeSummary = Object{{"actual_tools", result["harness_tools"]}, {"runtime_completion", result["harness_completion"]},
                {"runtime_error", result["harness_completion_error"]}, {"request_count", modelRequests.size()},
                {"defined_count", task["defined_count"]}, {"enqueued_count", task["enqueued_count"]}};
            need(result["harness_tools"] == (restart ? 2 : 5) && !result.contains("harness_completion") && modelRequests.size() == 5 &&
                task["defined_count"] == 2 && task["enqueued_count"] == 2 && task["candidate_count"] == 0,
                "原生执行未收到对应的 Harness 调用，或重复制作任务 · " + QString::fromUtf8(json(runtimeSummary)));
        });
    if (Access::offlineTest() && (!harnessDirectory.isEmpty() || !harnessFixture.isEmpty()))
        test("正式对话经真实 Harness 取回原回合，重启只执行一次资产排产", [&] {
            QTemporaryDir directory;
            need(directory.isValid(), "Harness 隔离目录无法创建");
            const auto home = directory.path() + "/harness";
            need(QDir().mkpath(home), "Harness 临时配置目录无法创建");
            const auto profile = home + "/provider.json";
            const Object provider{{"api", "anthropic-messages"}, {"baseURL", "https://fbwx-fixture.invalid"},
                {"apiKeyEnv", "FBWX_FIXTURE_API_KEY"}, {"models", Array{Object{{"id", "claude-sonnet-5-5"},
                    {"contextWindow", 64000}, {"maxTokens", 2048}, {"input", Array{"text"}}}}}};
            writeBytes(profile, json(Array{Object{{"id", "llm-pi-ai"}, {"config", Object{
                {"providers", Object{{"fbwx-sonnet", provider}}}}}}}));
            Store data(directory.path() + "/project");
            const auto projectId = data.create("原生聊天与 Harness 续接隔离验证")["id"].toString();
            const QString epoch = "harness-engine-epoch";
            data.setSetting("canvas-session", {{"account_id", "harness-engine-owner"}, {"identity_epoch", epoch}});
            const Object model{{"id", "fixture-image"}, {"name", "隔离图像线路"}, {"output", "image"}, {"configured", true},
                {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 0}, {"default_for", Array{"asset"}},
                {"formats", Array{"provider"}}, {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
                {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
            data.setSetting("desktop-media-catalog", {{"models", Array{model}}, {"identity_epoch", epoch}});
            const auto cancel = std::make_shared<std::atomic_bool>(false);
            QString jobId, sessionId, interruptedRequest;
            {
                Engine engine(data.root(), appRoot, skillRoot); engine.timer_.stop();
                HarnessSdk sdk(harnessDirectory, home, profile, harnessFixture);
                sdk.initialize(home);
                engine.protectedTransport_ = [&](const Object &request) {
                    auto reply = runHarnessDirectorTurn(data, sdk, request, cancel);
                    if (request["seq"] == 2) {
                        interruptedRequest = request["request_id"].toString();
                        throw ServiceFailure("模拟收件后退出，原回执已落盘", 202, true);
                    }
                    return reply;
                };
                jobId = engine.startAgent(projectId, "确认生成一项角色资产，不要生成分镜图", "Claude", {})["id"].toString();
                engine.execute(jobId, cancel);
                const auto original = data.job(jobId);
                const auto state = ProductionTask::state(data, original);
                need(original["status"] == "unknown" && state["defined_count"] == 1 && state["enqueued_count"] == 0 &&
                    !interruptedRequest.isEmpty(), "中断点未保留资产定义或落在工具已执行之后 · " + original["error"].toString() +
                    " · " + original["service_diagnostic"].toObject()["harness_diagnostic"].toString());
                const auto receipt = data.setting("harness-director-receipt/" + interruptedRequest);
                sessionId = receipt["basis"].toObject()["session_id"].toString();
                need(receipt["state"] == "completed" && !receipt["message_id"].toString().isEmpty() && !sessionId.isEmpty(),
                     "Harness 未持久化原消息与回合回执");
                sdk.shutdown();
            }
            {
                Engine engine(data.root(), appRoot, skillRoot); engine.timer_.stop();
                HarnessSdk sdk(harnessDirectory, home, profile, harnessFixture);
                sdk.initialize(home);
                sdk.resume(sessionId);
                engine.protectedTransport_ = [&](const Object &request) { return runHarnessDirectorTurn(data, sdk, request, cancel); };
                engine.resume(jobId, true);
                engine.execute(jobId, cancel);
                const auto verified = data.job(jobId);
                need(ProductionOverview::hasVerifiedOriginal(verified) && ProductionTask::state(data, verified)["enqueued_count"] == 0,
                    "核对原回执时意外执行了制作工具，或未取得可继续的原回执");
                engine.resume(jobId);
                engine.execute(jobId, cancel);
                const auto original = data.job(jobId);
                const auto state = ProductionTask::state(data, original);
                need(original["status"] == "succeeded" && state["enqueued_count"] == 1 && state["candidate_count"] == 0,
                    "原会话恢复后未取得一项真实队列回执 · " + original["error"].toString());
                const auto queued = data.job(state["enqueued_job_ids"].toArray().first().toString());
                need(queued["origin_agent_job"] == jobId && queued["status"] == "queued", "排产来源与原始对话不匹配");
                sdk.shutdown();
            }
            QSet<QString> seen;
            int count = 0;
            for (const auto &line : readBytes(home + "/native-turns.ndjson").split('\n')) {
                if (line.isEmpty()) continue;
                const auto logged = QJsonDocument::fromJson(line).object();
                const auto id = logged["request"].toString();
                need(!id.isEmpty() && !seen.contains(id) && logged["model"] == "claude-sonnet-5-5", "已完成回合被重发或线路被替换");
                seen.insert(id);
                ++count;
            }
            need(count == 4 && seen.contains(interruptedRequest), "首轮及恢复产生的模型调用和原回执不匹配");
            HarnessSdk cancellation(harnessDirectory, home, profile, harnessFixture);
            cancellation.initialize(home);
            QString stoppedMessage;
            bool stoppedAfterAck = false;
            try {
                cancellation.run(QUuid::createUuid().toString(QUuid::WithoutBraces), "Offline cancellation fixture.",
                    [&](const QString &id) { stoppedMessage = id; }, {}, [&] { return !stoppedMessage.isEmpty(); });
            } catch (const std::exception &) { stoppedAfterAck = !stoppedMessage.isEmpty(); }
            bool processStopped = false;
            try { cancellation.shutdown(); }
            catch (const std::exception &) { processStopped = true; }
            need(stoppedAfterAck && processStopped, "收到消息回执后取消，SDK 处理进程仍在执行");
        });
    test("主导演摘要逐回合保存并按原序列去重且正文独立", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "summary-fixture"}, {"account_id", "summary-owner"}});
        const auto projectId = data.create("思考摘要隔离样例")["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot);
        executor.timer_.stop();
        auto current = data.enqueue(projectId, "agent", {{"text", "读取项目后给出结论"}, {"actor", "user"}});
        current["thinking_summaries"] = Array{Object{{"seq", 0}, {"text", "待替换的原回合摘要"}}};
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            auto result = request["seq"] == 0
                ? completed(request, "", Array{call("summary_read", "read_project", {})})
                : completed(request, "项目已读取，接下来可以继续导演设计。");
            result["thinking_summary"] = request["seq"] == 0 ? "先核对当前项目与用户要求。" : "已读回项目，依据实际内容给出下一步。";
            result["signature"] = "synthetic-private-signature";
            return result;
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        const auto saved = data.job(current["id"].toString());
        const auto summaries = saved["thinking_summaries"].toArray();
        need(calls == 2 && summaries.size() == 2 && summaries[0].toObject()["seq"] == 0 &&
            summaries[0].toObject()["text"] == "先核对当前项目与用户要求。" && summaries[1].toObject()["seq"] == 1,
            "真实主回合摘要丢失、重复或未按原序列替换");
        need(result["summary"] == "项目已读取，接下来可以继续导演设计。" &&
            !json(summaries).contains("signature") && !json(summaries).contains("synthetic-private"),
            "思考摘要覆盖正文或混入签名和协议内容");
    });
#if FBWX_DEVELOPER_BUILD
    test("开发版managed按新任务冻结线路并复用受保护主导演工具续接", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("native-llm", {{"provider", "managed"}, {"model", "old-direct-model"}});
        data.setSetting("canvas-session", {{"identity_epoch", "managed-fixture"}, {"account_id", "managed-owner"}});
        const auto projectId = data.create("开发版云端导演冻结线路")["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "读取实际项目后结束", "Claude", {});
        need(current["director_provider"] == "managed" && current["protected_account_id"] == "managed-owner",
             "新managed任务未冻结线路和账号");
        data.setSetting("native-llm", {{"provider", "direct"}});
        int protectedCalls = 0, directCalls = 0;
        executor.agentTransport_ = [&](const Object &) { ++directCalls; return QByteArray{}; };
        executor.protectedTransport_ = [&](const Object &request) {
            ++protectedCalls;
            need(request["role"] == "main", "开发版主导演角色未保持");
            if (request["seq"] == 0) return completed(request, "", Array{call("managed_read", "read_project", {})});
            need(request["tool_results"].toArray().first().toObject()["tool_call_id"] == "managed_read", "真实原生工具回执未续接");
            return completed(request, "已核对实际项目。");
        };
        const auto result = executor.runAgent(data, current, {}, [](const QString &) {});
        need(protectedCalls == 2 && directCalls == 0 && result["summary"] == "已核对实际项目。", "开发版managed调用了本机模型或未完成正常主循环");
        auto legacy = data.enqueue(projectId, "agent", {{"text", "旧直连未知任务"}});
        legacy["status"] = "unknown"; data.putJob(legacy);
        data.setSetting("native-llm", {{"provider", "managed"}});
        need(!Engine::managedDirector(data, legacy), "旧直连任务因全局配置切换而改用新收费线路");
        bool refused = false;
        try { executor.resume(legacy["id"].toString()); } catch (const Failure &) { refused = true; }
        need(refused && data.job(legacy["id"].toString()) == legacy && protectedCalls == 2 && directCalls == 0,
             "原直连未知任务经恢复入口被静默改线或重新收费");
        Object directImage{{"kind", "storyboard-review"}, {"storyboard_review_pending", Object{{"direct_unknown", true}}}};
        need(!Engine::managedDirector(data, directImage) && Engine::managedDirector(data, current), "原图审未知状态或原Cloud任务丢失冻结线路");
    });
#endif
    test("核对原导演回执只读原编号，不派发模型或执行已返回工具", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        const auto project = data.create("核对回执");
        const auto pid = project["id"].toString();
        const Object session{{"account_id", "receipt-owner"}, {"identity_epoch", "current-epoch"}};
        data.setSetting("canvas-session", session);
        auto job = data.enqueue(pid, "agent", {{"text", "原创作请求"}});
        const auto run = job["id"].toString(), requestId = run + "-3";
        const Object request{{"role", "main"}, {"run_id", run}, {"request_id", requestId}, {"seq", 3},
            {"input", Object{{"current_project", project}}}};
        job["status"] = "failed";
        job["protected_account_id"] = "receipt-owner";
        job["protected_identity_epoch"] = "older-epoch";
        job["protected_seq"] = 3;
        job["protected_pending_request"] = request;
        job["error"] = "原失败记录";
        data.putJob(job);
        Engine engine(directory.path(), appRoot, skillRoot);
        const auto cancel = std::make_shared<std::atomic_bool>(false);
        int getCalls = 0;
        bool validLookup = false;
        engine.protectedTransport_ = [&](Object lookup) {
            ++getCalls;
            const auto method = lookup.take("_http_method"), path = lookup.take("_http_path");
            validLookup = method == "GET" && path == "/api/desktop/director/turn/" + requestId && lookup == request;
            return Object{{"status", "completed"}, {"run_id", run}, {"request_id", requestId}, {"seq", 3}, {"finish_reason", "tool_calls"},
                {"tool_calls", Array{Object{{"id", "frozen-tool"}, {"function", Object{{"name", "enqueue_canvas_generation"}}}}}}};
        };
        data.setSetting("canvas-session", {{"account_id", "other"}, {"identity_epoch", "wrong"}});
        bool rejected = false;
        try { engine.resume(run, true); } catch (const Failure &) { rejected = true; }
        need(rejected && data.job(run) == job, "跨账号查询更改了原任务");
        data.setSetting("canvas-session", session);
        engine.resume(run, true);
        engine.execute(run, cancel);
        const auto recovered = data.job(run);
        need(getCalls == 1 && validLookup && recovered["receipt_check"].toObject()["status"] == "available",
             "原回执查询方法或读回有误 · " + recovered["receipt_check"].toObject()["message"].toString());
        need(recovered["status"] == "failed" && recovered["error"] == "原失败记录" &&
             recovered["protected_pending_request"] == request && !recovered.contains("receipt_lookup_from") &&
             data.jobs(pid).size() == 1 && data.get(pid) == project, "读回执执行了工具或覆盖了原任务结果");
        engine.resume(run, true);
        engine.execute(run, cancel);
        need(getCalls == 1 && data.jobs(pid).size() == 1, "完整本地回执再次请求服务端");
        auto textOnly = data.job(run);
        textOnly.remove("protected_native_receipts"); data.putJob(textOnly);
        engine.protectedTransport_ = [&](Object lookup) {
            ++getCalls;
            const auto method = lookup.take("_http_method"), path = lookup.take("_http_path");
            need(method == "GET" && path == "/api/desktop/director/turn/" + requestId && lookup == request,
                 "正文恢复没有使用原请求 GET");
            return completed(request, "已保存的原回复。");
        };
        engine.resume(run, true);
        engine.execute(run, cancel);
        const auto restored = data.job(run);
        need(getCalls == 2 && restored["status"] == "succeeded" && restored["protected_seq"] == 4 &&
             restored["result"].toObject()["summary"] == "已保存的原回复。" &&
             restored["receipt_check"].toObject()["status"] == "restored" && !restored.contains("protected_pending_request") &&
             data.get(pid) == project && data.jobs(pid).size() == 1, "纯正文回执没有一次恢复或修改了项目");
        auto interrupted = job;
        interrupted["protected_identity_epoch"] = "current-epoch";
        data.putJob(interrupted);
        int lookups = 0, newTurns = 0;
        engine.protectedTransport_ = [&](Object lookup) {
            if (lookup["_http_method"] == "GET") {
                ++lookups;
                need(lookup["_http_path"] == "/api/desktop/director/turn/" + requestId, "继续时核对了其他回合");
                return completed(request, {}, Array{call("read-once", "read_project", {})});
            }
            ++newTurns;
            need(lookup["seq"] == 4 && lookup["tool_results"].toArray().size() == 1, "继续时重跑原回合或未处理原工具");
            return completed(lookup, "已沿原任务继续。");
        };
        engine.resume(run, true, true);
        engine.execute(run, cancel);
        const auto continued = data.job(run);
        need(lookups == 1 && newTurns == 1 && continued["status"] == "succeeded" &&
             continued["result"].toObject()["summary"] == "已沿原任务继续。" &&
             data.jobs(pid).size() == 1 && data.get(pid) == project, "一次聊天继续未完成原任务");
    });
    test("Main瞬断已受理回合只用 GET 等待，保留身份、终态和原请求", [&] {
        int cases = 0;
        for (const auto mode : {"completed", "budget", "missing", "verified_missing", "ledger_unverified", "untyped", "incomplete", "pending",
                               "pending_then_done", "accepted_post", "always_pending", "get_transient", "rate_limited",
                               "mismatch", "identity", "identity_after_get", "unbound", "already_looked_up"}) {
            QTemporaryDir directory; Store data(directory.path());
            const auto project = data.create("Main原回合GET恢复隔离");
            const auto projectId = project["id"].toString();
            const auto owner=QString::fromLatin1(QCryptographicHash::hash("FBW:edgeone:main-fixture",QCryptographicHash::Sha256).toHex().left(32));
            const Object session{{"identity_epoch", "main-lookup-fixture"}, {"account_id", owner}};
            data.setSetting("canvas-session", session);
            auto current = data.enqueue(projectId, "agent", {{"text", "只恢复已持久原回合"}});
            const auto run = current["id"].toString(), requestId = run + "-0";
            const auto stateKey = "protected-turn-poll-" + requestId;
            if (QString(mode) == "already_looked_up" || QString(mode) == "unbound") {
                auto source = project;
                if (QString(mode) == "unbound") source["id"] = "foreign-project";
                const Object original{{"run_id", run}, {"request_id", requestId}, {"seq", 0}, {"role", "main"},
                    {"input", Object{{"current_project", source}}}, {"tool_results", Array{}}};
                current["protected_pending_request"] = original;
                current["protected_identity_epoch"] = session["identity_epoch"];
                current["protected_account_id"] = session["account_id"]; data.putJob(current);
                if (QString(mode) == "already_looked_up") data.setSetting(stateKey,
                    {{"request_hash", digest(original)}, {"account_id", session["account_id"]}, {"request", original},
                     {"main_lookup_attempted", true}, {"poll_path", "/api/desktop/director/turn/" + requestId}});
            }
            Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
            int posts = 0, gets = 0;
            Object captured = current["protected_pending_request"].toObject();
            bool finished = false, uncertain = false, budget = false;
            const auto pollPath = "/api/desktop/director/turn/" + requestId;
            const auto pending = [&] { return Object{{"status", "pending"}, {"run_id", run}, {"request_id", requestId},
                {"seq", 0}, {"poll_path", pollPath}, {"poll_after_ms", 900000}}; };
            executor.protectedTransport_ = [&](const Object &operation) -> Object {
                if (operation["_http_method"] != "GET") {
                    ++posts;
                    if (QString(mode)=="verified_missing" && posts==2) {
                        need(operation==captured,"重发改变了已经核对的请求正文或编号");
                        return completed(operation,"原请求已完成");
                    }
                    captured = operation;
                    if (QString(mode) == "accepted_post") return pending();
                    if (QString(mode) == "identity") data.setSetting("canvas-session", {{"identity_epoch", "changed"}, {"account_id", "another-owner"}});
                    throw ServiceFailure("Qt2/http0原POST瞬断", 0, true,
                        {{"network_error_code", 2}, {"http_status", 0}, {"method", "POST"}, {"request_phase", "director_submit"}});
                }
                ++gets;
                auto original = operation; original.remove("_http_method"); original.remove("_http_path");
                need(original == captured && operation["_http_path"] == "/api/desktop/director/turn/" + requestId &&
                    data.job(run)["protected_pending_request"] == captured, "Main GET换了原key、run、seq或input");
                if (QString(mode) == "budget") return ProtectedDirector::turnResponse(original,
                    {503, json(Object{{"status", "unverified"}, {"code", "API_BUDGET_EXCEEDED"}, {"error_status", 402}, {"billing", QJsonValue()}}), {}, {}, {}});
                if (QString(mode) == "missing") return ProtectedDirector::turnResponse(original,
                    {404, json(Object{{"code", "NO_ORIGINAL_TURN"}, {"request_id", requestId}, {"resume_original_post", true}}), {}, {}, {}});
                if (QString(mode)=="verified_missing") return ProtectedDirector::turnResponse(original,
                    {404,json(Object{{"code","NO_ORIGINAL_TURN"},{"request_id",requestId},{"account_id","main-fixture"},
                        {"owner_scope",owner},{"resume_original_post",true}}),{},{},{}});
                if (QString(mode) == "ledger_unverified") return ProtectedDirector::turnResponse(original,
                    {409, json(Object{{"status", "unverified"}, {"code", "ORIGINAL_TURN_UNVERIFIED"}, {"resume_original_post", false}}), {}, {}, {}});
                if (QString(mode) == "untyped") return {};
                if (QString(mode) == "get_transient" && gets <= 2)
                    throw ServiceFailure("临时读取中断", 0, true, {{"network_error_code", 2}, {"method", "GET"}});
                if (QString(mode) == "rate_limited" && gets == 1)
                    throw ServiceFailure("读状态限流", 429, true);
                if ((QString(mode) == "pending_then_done" && gets <= 3) || QString(mode) == "always_pending") return pending();
                if (QString(mode) == "identity_after_get") {
                    data.setSetting("canvas-session", {{"identity_epoch", "new-login"}, {"account_id", "main-owner"}});
                    return pending();
                }
                auto value = completed(original, "原回合已找回");
                if (QString(mode) == "incomplete") { value.remove("finish_reason"); value["continue_required"] = false; }
                if (QString(mode) == "pending") value["status"] = "pending";
                if (QString(mode) == "mismatch") value["run_id"] = "another-run";
                return value;
            };
            try { executor.runProtectedAgent(data, current, {}, [](const QString &) {}); finished = true; }
            catch (const ServiceFailure &error) {
                uncertain = error.uncertain;
                budget = !error.uncertain && error.diagnostic["code"] == "API_BUDGET_EXCEEDED" &&
                    QString::fromUtf8(error.what()).contains("费用明细");
            }
            const bool denied = QStringList{"identity", "unbound"}.contains(mode);
            const auto expectedGets = denied ? 0 : QString(mode) == "pending_then_done" ? 4 : QString(mode) == "always_pending" ? 45
                : QString(mode) == "get_transient" ? 3 : QString(mode) == "rate_limited" ? 2 : 1;
            need(posts == (QString(mode) == "already_looked_up" ? 0 : QString(mode)=="verified_missing" ? 2 : 1) && gets == expectedGets && data.jobs(projectId).size() == 1,
                "Main原回合请求计数错误 · " + QString(mode));
            const bool complete = QStringList{"completed", "verified_missing", "pending_then_done", "accepted_post", "get_transient", "rate_limited", "already_looked_up"}.contains(mode);
            need(complete ? finished : QString(mode) == "budget" ? budget : uncertain,
                "Main原回合completed、预算终态或unknown分类改变");
            if (!finished) need(data.job(run)["protected_pending_request"] == captured, "未知或已知终态丢失原pending请求");
            if (!denied) {
                const auto state = data.setting(stateKey);
                need(state["main_lookup_attempted"].toBool() && state["request_hash"] == digest(captured) &&
                    state["account_id"] == session["account_id"], "Main一次查询标记或账号请求绑定未持久");
            }
            ++cases;
        }
        writeBytes(appRoot + "/acceptance/main-original-get-verification.json", json(Object{{"passed", true}, {"cases", cases},
            {"maximum_post_calls_per_case", 2}, {"maximum_get_calls_per_case", 45}, {"new_jobs", 0}, {"known_budget_terminal", true},
            {"missing_or_untyped_remains_unknown", true}, {"identity_and_pending_bindings_checked", true},
            {"persisted_once_marker_checked", true}}, true));
    });
    test("已知API预算不足保持终态并显示费用明细操作且不重放", [&] {
        QTemporaryDir directory; Store data(directory.path());
        const auto projectId = data.create("预算终态原因隔离回归")["id"].toString();
        data.setSetting("canvas-session", {{"identity_epoch", "budget-terminal-fixture"}, {"account_id", "budget-owner"}});
        auto current = data.enqueue(projectId, "agent", {{"text", "仅核对原预算终态原因"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto fixturePath = appRoot + "/acceptance/actual-budget-terminal-fixture.json";
        const auto fixture = QFileInfo::exists(fixturePath) ? readJson(fixturePath) : Object{};
        const int httpStatus = fixture["http_status"].toInt(503);
        auto body = fixture["body"].toObject();
        if (body.isEmpty()) body = Object{{"status", "unverified"}, {"code", "API_BUDGET_EXCEEDED"}, {"error_status", 402}, {"billing", QJsonValue()}};
        int calls = 0; Object captured; bool terminal = false; QString message;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; captured = request;
            return ProtectedDirector::turnResponse(request, {httpStatus, json(body), {}, {}, {}});
        };
        try { executor.runProtectedAgent(data, current, {}, [](const QString &) {}); }
        catch (const ServiceFailure &error) {
            terminal = !error.uncertain && error.status == httpStatus && error.diagnostic["code"] == "API_BUDGET_EXCEEDED";
            message = QString::fromUtf8(error.what());
        }
        const auto persisted = data.job(current["id"].toString());
        need(terminal && calls == 1 && message.contains("历史费用限制") && message.contains("费用明细") &&
            persisted["protected_pending_request"] == captured && data.jobs(projectId).size() == 1 &&
            persisted["service_usage"].toArray().isEmpty(), "已知预算终态丢失原因、原key或发生重放/伪计费");
        Object evidence{{"passed", true}, {"terminal", terminal}, {"transport_calls", calls},
            {"original_request_preserved", true}, {"message", message}, {"actual_fixture_loaded", !fixture.isEmpty()}};
        if (!fixture.isEmpty()) evidence["fixture_sha256"] = QString::fromLatin1(QCryptographicHash::hash(readBytes(fixturePath), QCryptographicHash::Sha256).toHex());
        writeBytes(appRoot + "/acceptance/budget-terminal-verification.json", json(evidence, true));
    });
    test("普通Main按created选最近十二条历史且更新旧任务不使75秒旧范围抢占", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto projectId = archive.create("近期任务顺序隔离").value("id").toString();
        QList<Object> previous;
        for (int i = 0; i < 30; ++i)
            previous.append(historyJob(archive, projectId, 100 + i, i < 18 ? "旧75秒设计" : "当前30秒且只按本轮授权执行",
                "对应合成回执", i % 3 == 0 ? "failed" : i % 3 == 1 ? "cancelled" : "succeeded"));
        QThread::msleep(2); archive.putJob(previous.first());
        need(archive.jobs(projectId).first().toObject().value("id") == previous.first().value("id"), "未构造updated倒序与created相反的真实Store入口");
        auto current = archive.enqueue(projectId, "agent", {{"text", "当前只入队A12，不排B/C，不恢复75秒旧任务"}});
        archive.enqueue(projectId, "generation", {});
        const auto captured = captureInitialRequest(archive, current);
        const auto history = captured.value("input").toObject().value("chat_history").toArray();
        need(history.size() == 12, "未保留最近十二条");
        Array evidence;
        for (int i = 0; i < history.size(); ++i) {
            const auto entry = history[i].toObject(); const auto expected = previous[i + 18];
            need(entry.value("job_id") == expected.value("id") && entry.value("request") == expected.value("payload").toObject().value("text") &&
                entry.value("response") == expected.value("result").toObject().value("summary"), "近期历史顺序、失败或取消决定丢失");
            evidence.append(Object{{"job_id",entry.value("job_id")},{"created",expected.value("created")},{"status",expected.value("status")}});
        }
        writeBytes(appRoot + "/acceptance/native-main-history-order.json", json(Object{{"synthetic",true},{"model_api_calls",0},
            {"recent_history",evidence},{"current_user_exact",true},{"current_request_sha256",QString::fromLatin1(QCryptographicHash::hash(current.value("payload").toObject().value("text").toString().toUtf8(),QCryptographicHash::Sha256).toHex())}},true));
    });
    test("普通Main相同created按稳定id排序且缺失非法历史时间不冒充最新", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto projectId = archive.create("同时间历史隔离").value("id").toString();
        QStringList ids;
        for (int i = 0; i < 14; ++i) ids.append(historyJob(archive,projectId,100,"同时间真实决定","原回执","succeeded").value("id").toString());
        auto legacy = historyJob(archive,projectId,1,"历史缺时间旧范围","旧回执","failed"); legacy.remove("created"); archive.putJob(legacy);
        auto invalid = historyJob(archive,projectId,1,"字符串伪时间","旧回执","cancelled"); invalid["created"] = "999999999999"; archive.putJob(invalid);
        ids.sort(Qt::CaseSensitive); auto current=archive.enqueue(projectId,"agent",{{"text","当前独立任务"}});
        const auto history=captureInitialRequest(archive,current).value("input").toObject().value("chat_history").toArray();
        need(history.size()==12,"同时间上限未生效");
        for(int i=0;i<12;++i) need(history[i].toObject().value("job_id")==ids[i+2],"同时间或legacy排序不稳定");
    });
    test("普通Main历史字符上限同时计算用户和回执且当前原文完整", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto projectId=archive.create("历史字符限额隔离").value("id").toString();
        historyJob(archive,projectId,1,"不应挤入更早范围","旧回执","succeeded");
        const auto first=historyJob(archive,projectId,2,QString(23990,'a'),QString(10,'b'),"failed");
        const auto second=historyJob(archive,projectId,3,QString(23990,'c'),QString(10,'d'),"cancelled");
        auto current=archive.enqueue(projectId,"agent",{{"text","当前A12授权原文"}});
        const auto history=captureInitialRequest(archive,current).value("input").toObject().value("chat_history").toArray();
        need(history.size()==2&&history[0].toObject().value("job_id")==first.value("id")&&history[1].toObject().value("job_id")==second.value("id"),"48000字符边界不精确");
        int total=0;for(const auto &value:history){const auto entry=value.toObject();total+=entry.value("request").toString().size()+entry.value("response").toString().size();}
        need(total==48000,"字符预算遗漏原用户或回执");
    });
    test("普通Main最新历史单条超限不会用更早旧任务填充且当前请求仍完整", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto projectId=archive.create("过大历史隔离").value("id").toString();
        historyJob(archive,projectId,1,"旧75秒scope","原回执","succeeded");
        historyJob(archive,projectId,2,QString(48001,'x'),"","failed");
        auto current=archive.enqueue(projectId,"agent",{{"text","当前仅A12"}});
        need(captureInitialRequest(archive,current).value("input").toObject().value("chat_history").toArray().isEmpty(),"跳过最新范围后误用更早任务填充");
    });
    test("普通Main原pending请求恢复保留原历史输入及完整请求字节", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto projectId=archive.create("冻结历史恢复隔离").value("id").toString();
        auto current=archive.enqueue(projectId,"agent",{{"text","当前A12原文保持"}});
        const auto id=current.value("id").toString();
        const Object frozen{{"run_id",id},{"request_id",id+"-0"},{"seq",0},{"role","main"},
            {"input",Object{{"current_project",archive.get(projectId)},{"current_user_job_id",id},{"request",current.value("payload").toObject().value("text")},
                {"chat_history",Array{Object{{"job_id","historic-frozen"},{"request","原冻结旧75秒说明"},{"response","原始答复"}}}}}}, {"tool_results",Array{}}};
        current["protected_pending_request"]=frozen; current["protected_identity_epoch"]="history-order-fixture";current["protected_account_id"]="history-owner";archive.putJob(current);
        historyJob(archive,projectId,1000,"后来新30秒scope","新回执","cancelled");
        const auto captured=captureInitialRequest(archive,current);
        need(json(captured)==json(frozen),"恢复重建了原请求或历史，可能破坏原key幂等");
    });
    auto runSelectionProgram = [&](Store &archive, Object &parent, Engine &executor,
                                   const std::function<Object(const Object &)> &program, int &inspections) {
        executor.protectedTransport_ = [&](const Object &request) {
            if (request["role"] == "asset_review") { ++inspections; return completed(request, selectionObservation()); }
            return program(request);
        };
#if FBWX_DEVELOPER_BUILD
        executor.visionTransport_ = [&](const Object &) { ++inspections; return json(Object{{"choices", Array{Object{
            {"finish_reason", "stop"}, {"message", Object{{"content", selectionObservation()}}}}}}}); };
        executor.agentTransport_ = [&](const Object &) {
            const auto response = program({});
            return json(Object{{"choices", Array{Object{{"finish_reason", response["finish_reason"]},
                {"message", Object{{"content", response["content"]}, {"tool_calls", response["tool_calls"]}}}}}}});
        };
        try { parent["result"] = executor.runAgent(archive, parent, {}, [](const QString &) {}); parent["status"] = "succeeded"; }
        catch (const Failure &failure) { parent["status"] = "failed"; parent["error"] = QString::fromUtf8(failure.what()); }
        archive.putJob(parent);
#else
        executor.execute(parent["id"].toString(), std::make_shared<std::atomic_bool>(false)); parent = archive.job(parent["id"].toString());
#endif
    };
    Array handoffCases;
    for (const auto &mode : {"earlier_version", "selected_then_review", "same_run_reselect", "user_third_version"})
    test("同资产多候选尊重本run真实选择与用户同期选择 · " + QString(mode), [&] {
        QTemporaryDir directory; Store archive(directory.path() + "/data");
        const auto fixture = selectionFixture(archive, directory.path()); const auto pid = fixture["project"].toObject()["id"].toString();
        const auto media = fixture["media"].toArray();
        auto parent = archive.enqueue(pid, "agent", {{"text", "审查两个候选，并选合适的通过版本采用和读回。"}});
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        int steps = 0, inspections = 0; Array originalReviews; QJsonValue firstReview;
        auto program = [&](const Object &request) {
            const auto step = steps++; const auto project = archive.get(pid); Array tools;
            auto inspect = [&](int index) { return call("inspect-" + QString::number(step) + "-" + QString::number(index), "inspect_image", {{"asset_id", "A"}, {"media_id", media[index].toObject()["id"]}}); };
            auto select = [&](const QString &version) { return call("select-" + QString::number(step), "select_asset_version", {{"asset_id", "A"}, {"version_id", version}, {"revision", project["revision"]}, {"note", "原授权范围内依据实际通过候选作本轮选择"}}); };
            if (step == 0) { tools.append(inspect(0)); if (QString(mode) != "selected_then_review") tools.append(inspect(1)); }
            if (step == 1) {
                originalReviews = project["reviews"].toArray(); firstReview = originalReviews.first();
                if (QString(mode) == "selected_then_review") tools.append(select("v1"));
                if (QString(mode) == "user_third_version") {
                    auto assets = project["assets"].toArray(); auto asset = assets[0].toObject(); asset["adopted"] = "v3";
                    asset["selection"] = Object{{"actor", "user_interface"}, {"note", "用户实际同期选择第三版"}}; assets[0] = asset;
                    archive.save(pid, project["revision"].toInt(), {{"assets", assets}}, "用户同期选择");
                }
            }
            if (QString(mode) == "selected_then_review") {
                if (step == 2) tools.append(call("read-first", "read_project", {}));
                if (step == 3) tools.append(inspect(1));
                if (step == 4) originalReviews = project["reviews"].toArray();
            } else {
                if (step == 2 || step == 5) tools.append(call("read-" + QString::number(step), "read_project", {}));
                if (step == 3) tools.append(select("v1"));
                if (step == 4 && QString(mode) == "same_run_reselect") tools.append(select("v2"));
            }
            return completed(request, tools.isEmpty() ? "按实际候选继续收尾。" : QString(), tools);
        };
        runSelectionProgram(archive, parent, executor, program, inspections);
        const auto saved = archive.get(pid); const auto adopted = saved["assets"].toArray().first().toObject()["adopted"].toString();
        handoffCases.append(Object{{"mode", mode}, {"status", parent["status"]}, {"steps", steps}, {"inspections", inspections}, {"adopted", adopted},
            {"result", parent["result"]}, {"checkpoint", parent["asset_selection_candidates"]}, {"original_reviews_unchanged", saved["reviews"].toArray() == originalReviews}});
        writeBytes(appRoot + "/acceptance/native-asset-handoff-cases.json", json(Object{{"synthetic", true}, {"cases", handoffCases}}, true));
        need(inspections == 2 && saved["reviews"].toArray() == originalReviews && saved["reviews"].toArray().first() == firstReview,
             "多候选收尾重审或改写原证据");
        if (QString(mode) == "user_third_version") need(parent["status"] == "succeeded" && parent["result"].toObject()["completion_state"] == "partial" && adopted == "v3", "用户第三版被旧run覆盖或部分结果被当作失败");
        else need(parent["status"] == "succeeded" && adopted == (QString(mode) == "same_run_reselect" ? "v2" : "v1") &&
            ProtectedDirector::pendingAssetSelection(archive, parent).isEmpty() && steps <= 7, "正常创作选择被最后审查版本覆盖或误报并发");
    });
    const Array waitingCases{
        Object{{"name", "common_confirmation"}, {"quote", "每个阶段完成后需我确认再继续"}},
        Object{{"name", "after_confirmation"}, {"quote", "完成后由我确认"}},
        Object{{"name", "confirmation_precondition"}, {"quote", "未经我确认不得采用"}},
        Object{{"name", "negative_wait"}, {"quote", "不要等我确认"}, {"reject", true}},
        Object{{"name", "negative_no_wait"}, {"quote", "不用等我确认"}, {"reject", true}},
        Object{{"name", "negative_audit"}, {"quote", "不要等待审核"}, {"reject", true}},
        Object{{"name", "negative_repeat_question"}, {"quote", "不用再问我"}, {"reject", true}},
        Object{{"name", "negative_repeat_confirmation"}, {"quote", "无需再次问我"}, {"reject", true}},
        Object{{"name", "prior_user"}, {"quote", "每个阶段完成后需我确认再继续"}, {"source", "user"}},
        Object{{"name", "delegated_codex"}, {"quote", "每个阶段完成后需我确认再继续"}, {"source", "codex"}},
        Object{{"name", "confirmed_fact"}, {"quote", "每个阶段完成后需我确认再继续"}, {"source", "fact"}},
        Object{{"name", "new_creative"}, {"decision", "creative_question"}},
        Object{{"name", "creative_without_aspect"}, {"decision", "creative_question"}},
        Object{{"name", "creative_after_read"}, {"decision", "creative_question"}, {"read_first", true}},
        Object{{"name", "displayed_review"}, {"decision", "creative_question"}, {"objects", true}},
        Object{{"name", "displayed_review_after_read"}, {"decision", "creative_question"}, {"objects", true}, {"read_first", true}},
        Object{{"name", "technical_question"}, {"decision", "creative_question"}, {"reject", true}},
        Object{{"name", "creative_with_technical_context"}, {"decision", "creative_question"}},
        Object{{"name", "technical_options"}, {"decision", "creative_question"}, {"reject", true}},
        Object{{"name", "unstated_question"}, {"decision", "creative_question"}, {"reject", true}},
        Object{{"name", "duplicate_options"}, {"decision", "creative_question"}, {"reject", true}}};
    for (const auto &value : waitingCases)
    test("真实人审与新创作问题合法交接并拒绝技术假门 · " + value.toObject()["name"].toString(), [&] {
        const auto scenario = value.toObject(); const auto name = scenario["name"].toString();
        QTemporaryDir directory; Store archive(directory.path() + "/data");
        const auto fixture = selectionFixture(archive, directory.path()); const auto pid = fixture["project"].toObject()["id"].toString();
        const auto media = fixture["media"].toArray().first().toObject()["id"].toString();
        QString request = "审查当前道具图，并在明确范围内继续。"; Object source;
        if (!scenario["quote"].toString().isEmpty()) request += scenario["quote"].toString() + "。";
        if (!scenario["source"].toString().isEmpty()) {
            const auto previous = archive.enqueue(pid, "agent", {{"text", scenario["quote"].toString() + "。"}, {"actor", scenario["source"] == "codex" ? "codex" : "user"}});
            request = "继续当前阶段，沿用已经确定的人审流程。";
            if (scenario["source"] == "fact") {
                const auto project = archive.get(pid);
                archive.save(pid, project["revision"].toInt(), {{"facts", Array{Object{{"id", "human-gate"}, {"kind", "confirmed_decision"},
                    {"text", "阶段人审"}, {"quote", scenario["quote"]}, {"source_job_id", previous["id"]}}}}}, "原用户确认的人审事实");
                source["confirmed_decision_id"] = "human-gate";
            } else source["source_job_id"] = previous["id"];
        }
        auto parent = archive.enqueue(pid, "agent", {{"text", request}});
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        int steps = 0, inspections = 0; Array originalReviews;
        auto program = [&](const Object &wire) {
            const auto step = steps++;
            if (step == 0) return completed(wire, {}, Array{call("inspect", "inspect_image", {{"asset_id", "A"}, {"media_id", media}})});
            if (step == 1) { originalReviews = archive.get(pid)["reviews"].toArray(); return completed(wire, "本阶段图像审查已完成。"); }
            if (step == 2 && scenario["read_first"].toBool()) return completed(wire, {}, Array{call("actual-read", "read_project", {})});
            auto scope = source; scope["asset_id"] = "A"; scope["reason"] = "保留真实阶段人审或创作取舍";
            QString summary = "本阶段结果已保存，等待你审核后继续。";
            if (scenario["decision"] == "creative_question") {
                scope["decision"] = "creative_question"; scope["aspect"] = scenario["objects"].toBool() ? "stage_review" : "style";
                const auto question = scenario["objects"].toBool() ? "请审核灰色道具，再决定下一阶段。" : "此处更适合写实材质还是绘本笔触？";
                scope["question"] = question; summary = question;
                if (scenario["objects"].toBool()) scope["review_objects"] = Array{Object{{"asset_id", "A"}, {"version_id", "v1"}}};
                else scope["options"] = Array{"偏写实的材质表现", "偏绘本的线条笔触"};
                if (name == "technical_question") { scope["question"] = "是否允许read_project读取最新revision？"; summary = scope["question"].toString(); }
                if (name == "creative_without_aspect") scope.remove("aspect");
                if (name == "creative_after_read" || name == "displayed_review_after_read") summary = "已读取最新项目 revision并保存。\n" + summary;
                if (name == "creative_with_technical_context") summary = "已完成read_project读取，后续还有revision记录。\n" + summary;
                if (name == "technical_options") scope["options"] = Array{"read_project获取最新revision", "采用写实笔触"};
                if (name == "unstated_question") summary = "本阶段审查已完成。";
                if (name == "duplicate_options") scope["options"] = Array{"偏写实", "偏写实 "};
            } else { scope["decision"] = "awaiting_user"; scope["request_quote"] = scenario["quote"]; }
            return completed(wire, QString::fromUtf8(json(Object{{"summary", summary}, {"asset_selection_scope", Array{scope}}})));
        };
        runSelectionProgram(archive, parent, executor, program, inspections);
        const auto saved = archive.get(pid);
        handoffCases.append(Object{{"mode", name}, {"status", parent["status"]}, {"steps", steps}, {"inspections", inspections}, {"result", parent["result"]},
            {"checkpoint", parent["asset_selection_candidates"]}, {"original_reviews_unchanged", saved["reviews"].toArray() == originalReviews}});
        writeBytes(appRoot + "/acceptance/native-asset-handoff-cases.json", json(Object{{"synthetic", true}, {"cases", handoffCases}}, true));
        need(inspections == 1 && saved["reviews"].toArray() == originalReviews && saved["assets"].toArray().first().toObject()["adopted"] == "", "人审交接擅自采用、重审或改写证据");
        if (scenario["reject"].toBool()) need(parent["status"] == "succeeded" && parent["result"].toObject()["completion_state"] == "partial", "否定原话或技术/隐藏问题被伪装成人工门");
        else need(parent["status"] == "succeeded" && parent["result"].toObject()["completion_state"] == "waiting_for_user" && steps == (scenario["read_first"].toBool() ? 4 : 3), "真实人审因措辞或出处不同被强推技术失败");
    });
    for (const auto &variant : {"linked", "missing", "concurrent"})
    test("缩小原稿选区原子保留事实与真实文档追溯 · " + QString(variant), [&] {
        QTemporaryDir directory; Store archive(directory.path() + "/data");
        const QString text = "Episode1\n甲拿杯。\nScene2\n乙藏起钥匙。\nEnd";
        auto sample = archive.create("原稿选区来源回归", text + "\n仅旧原稿有的句子。"); const auto projectId = sample["id"].toString();
        const auto file = directory.path() + "/full-script.txt", other = directory.path() + "/notes.txt";
        writeBytes(file, text.toUtf8()); writeBytes(other, QString("另一本札记。").toUtf8());
        const auto document = archive.ingest(projectId, file, {{"kind", "document"}, {"mime", "text/plain"}});
        const auto notes = archive.ingest(projectId, other, {{"kind", "document"}, {"mime", "text/plain"}});
        auto parent = archive.enqueue(projectId, "agent", {{"text", "本轮先制作开场。"}});
        const Object inside{{"id", "in"}, {"kind", "source_fact"}, {"text", "原稿动作"}, {"quote", "甲拿杯"}, {"custom", "原样保留"}};
        const Object outside{{"id", "out"}, {"kind", "source_fact"}, {"text", "后场史料"},
            {"quote", QString(variant) == "missing" ? "仅旧原稿有的句子" : "乙藏起钥匙"}, {"custom", "背景原事实"}};
        const Object bound{{"id", "other"}, {"kind", "source_fact"}, {"text", "另一文档事实"}, {"quote", "另一本札记"}, {"source_media_id", notes["id"]}};
        const Object decision{{"id", "decision"}, {"kind", "confirmed_decision"}, {"text", "制作当前开场"}, {"quote", "先制作开场"}, {"source_job_id", parent["id"]}};
        sample = archive.save(projectId, sample["revision"].toInt(), {{"facts", Array{inside, outside, bound, decision}}}, "真实来源事实夹具");
        const auto before = sample; const auto history = archive.history(projectId);
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        Object args{{"revision", QString(variant) == "concurrent" ? sample["revision"].toInt() - 1 : sample["revision"].toInt()},
            {"media_id", document["id"]}, {"start_marker", "Episode1"}, {"end_marker", "Scene2"}};
        bool rejected = false;
        try { sample = executor.callTool(archive, projectId, "select_script_source", args, parent); }
        catch (const Failure &) { rejected = true; }
        if (QString(variant) == "linked") {
            auto linked = outside; linked["source_media_id"] = document["id"];
            need(!rejected && sample["source"] == "Episode1\n甲拿杯。" && sample["facts"].toArray() == Array{inside, linked, bound, decision} &&
                sample["revision"].toInt() == before["revision"].toInt() + 1 && archive.history(projectId).size() == history.size() + 1 &&
                archive.getRevision(projectId, before["revision"].toInt())["facts"] == before["facts"], "选区缩小丢失或改写事实、覆盖显式文档来源或非原子提交");
        } else need(rejected && archive.get(projectId) == before && archive.history(projectId) == history,
            "原文无引用或并发版本仍留下部分选区/事实写入");
    });
    Array assetWorkCases;
    for (const auto &variant : {"three_targets", "one_unverified", "review_one", "implicit_existing", "cached_adopt", "stalled", "owner_changed", "generate_only", "scoped_generate_only", "stale", "source_wrong", "expand", "pending_replay", "local_wait", "cancel_wait", "generation_forbidden", "candidate_swap"})
    test("本run资产工作范围正常入口 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store archive(directory.path() + "/data");
        auto current = archive.create("本run资产步骤隔离"); const auto projectId = current["id"].toString();
        archive.setSetting("canvas-session", {{"identity_epoch", "work-scope"}, {"account_id", "work-owner"}});
        const QString quote = mode == "implicit_existing" ? "检查当前第一张已归档的新候选，仅审查不采用。" : "检查A、B、C已有新图，通过者采用，失败保留并继续其余目标。";
        auto parent = archive.enqueue(projectId, "agent", {{"text", quote}, {"actor", "user"}});
        Array assets, children, media;
        for (int index = 0; index < 3; ++index) {
            const auto aid = QString(QChar('A' + index));
            QImage pixels(32, 32, QImage::Format_RGB32); pixels.fill(index == 0 ? Qt::gray : index == 1 ? Qt::blue : Qt::green);
            const auto file = directory.path() + "/" + aid + ".png"; need(pixels.save(file), "合成范围图片失败");
            const auto medium = archive.ingest(projectId, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
            auto child = archive.enqueue(projectId, "generation", {{"plan", Object{{"target_id", aid}, {"purpose", "asset"}}}});
            child["origin_agent_job"] = parent["id"]; child["status"] = "succeeded";
            child["result"] = Object{{"media", Array{medium}}}; archive.putJob(child);
            children.append(child); media.append(medium);
            assets.append(Object{{"id", aid}, {"title", aid}, {"kind", "prop"}, {"description", "当前合成方块"}, {"adopted", ""},
                {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}, {"job_id", child["id"]}}}}});
        }
        current = archive.save(projectId, current["revision"].toInt(), {{"assets", assets}}, "合成现成候选");
        const auto initialProject = digest(current), initialBasis = AssetReview::basis(current, assets.first().toObject());
        const auto originalReviews = current["reviews"].toArray();
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto signal = std::make_shared<std::atomic_bool>(false);
        int mainCalls = 0, imageCalls = 0, guardCalls = 0;
        auto scope = [&] {
            Array items;
            for (int index = 0; index < (mode == "review_one" || mode == "implicit_existing" || mode == "pending_replay" || mode == "local_wait" || mode == "cancel_wait" ? 1 : 3); ++index) {
                Object item{{"asset_id", assets[index].toObject()["id"]}};
                if (mode == "review_one" || mode == "implicit_existing" || mode == "pending_replay" || mode == "generation_forbidden" || mode == "cached_adopt") {
                    item["steps"] = mode == "cached_adopt" ? Array{"review", "adopt_passed"} : Array{"review"}; item["media_ids"] = Array{media[index].toObject()["id"]};
                } else {
                    item["steps"] = mode == "scoped_generate_only" || mode == "cancel_wait" ? Array{"generate"} : Array{"generate", "review", "adopt_passed"};
                    item["generation_job_id"] = children[index].toObject()["id"];
                }
                items.append(item);
            }
            return Object{{"run_id", parent["id"]}, {"source_job_id", parent["id"]}, {"request_quote", quote}, {"items", items}};
        };
        auto registerScope = [&](Object value) {
            return executor.callTool(archive, projectId, "save_direction", {{"revision", archive.get(projectId)["revision"]},
                {"patch", Object{{"bible", Object{{"asset_work_scope", value}}}}}, {"note", "登记明确资产步骤"}}, parent, {});
        };
        auto denied = [&](const std::function<void()> &operation) {
            bool rejected = false; try { operation(); } catch (const Failure &) { rejected = true; }
            need(rejected, "范围或真实来源限制未拒绝");
        };
        if (QStringList{"source_wrong", "expand", "stale", "owner_changed", "local_wait", "generation_forbidden", "candidate_swap", "pending_replay"}.contains(mode)) {
            auto requested = scope();
            if (mode == "expand") requested["items"] = Array{requested["items"].toArray().first()};
            if (mode == "source_wrong") {
                auto wrong = requested; wrong["source_job_id"] = "other-run"; denied([&] { registerScope(wrong); });
                wrong = requested; wrong["request_quote"] = "原消息没有的额外授权"; denied([&] { registerScope(wrong); });
                wrong = requested; wrong["run_id"] = "other-run"; denied([&] { registerScope(wrong); });
                need(!parent.contains("asset_work_scope") && digest(archive.get(projectId)) == initialProject, "错误授权写入任务或设计");
                return;
            }
            const auto registered = registerScope(requested);
            need(registered["scope_registered"].toBool() && digest(archive.get(projectId)) == initialProject &&
                 AssetReview::basis(archive.get(projectId), assets.first().toObject()) == initialBasis, "登记范围修改了项目/P4依据");
            if (mode == "expand") {
                const auto before = digest(parent.value("asset_work_scope"));
                auto repeated = registerScope(requested); need(repeated["reused"].toBool(), "同范围登记不是幂等");
                denied([&] { registerScope(scope()); });
                auto changed = requested; auto items = requested["items"].toArray(); auto first = items.first().toObject(); first["steps"] = Array{"review"}; items[0] = first; changed["items"] = items;
                denied([&] { registerScope(changed); });
                need(digest(parent.value("asset_work_scope")) == before && digest(archive.get(projectId)) == initialProject, "扩范围覆盖原登记或项目");
                return;
            }
            if (mode == "owner_changed") {
                archive.setSetting("canvas-session", {{"identity_epoch", "other-epoch"}, {"account_id", "other-owner"}});
                denied([&] { executor.callTool(archive, projectId, "inspect_image", {{"asset_id", "A"}, {"media_id", media.first().toObject()["id"]}}, parent, {}); });
                need(ProtectedDirector::assetWorkScopeState(archive, parent)["items"].toArray().first().toObject()["remaining"] == "owner_changed", "切换账号未保留原范围归属");
                return;
            }
            if (mode == "stale") {
                auto updated = archive.get(projectId); auto changed = updated["assets"].toArray(); auto first = changed.first().toObject(); first["description"] = "同期真实修改设计"; changed[0] = first;
                archive.save(projectId, updated["revision"].toInt(), {{"assets", changed}}, "同期用户变更");
                denied([&] { executor.callTool(archive, projectId, "inspect_image", {{"asset_id", "A"}, {"media_id", media.first().toObject()["id"]}}, parent, {}); });
                const auto progress = ProtectedDirector::assetWorkScopeState(archive, parent);
                need(progress["completion_state"] == "partial" && progress["items"].toArray().first().toObject()["remaining"] == "design_changed" && imageCalls == 0, "同期依据改变触发付费或伪完成");
                return;
            }
            if (mode == "generation_forbidden") {
                denied([&] { executor.callTool(archive, projectId, "enqueue_generation", {{"target_id", "A"}, {"purpose", "asset"}}, parent, {}); });
                need(archive.jobs(projectId).size() == 4, "现成候选检查范围新建了生成任务"); return;
            }
            if (mode == "candidate_swap") {
                denied([&] { executor.callTool(archive, projectId, "inspect_image", {{"asset_id", "A"}, {"media_id", media[1].toObject()["id"]}}, parent, {}); });
                need(imageCalls == 0, "越候选范围触发付费"); return;
            }
            if (mode == "local_wait") {
                auto child = children.first().toObject(); child["status"] = "running"; archive.putJob(child);
                QTimer::singleShot(25, &executor, [&] { child["status"] = "succeeded"; archive.putJob(child); });
                QString summary = "三图全部已审";
                need(ProtectedDirector::continueAssetSelection(archive, parent, summary, {}) && imageCalls == 0 && mainCalls == 0,
                     "原生等待原受理任务时新增模型轮询");
                need(ProtectedDirector::assetWorkScopeState(archive, parent)["items"].toArray().first().toObject()["remaining"] == "inspect_existing_candidate", "等待后丢失未审事项");
                return;
            }
        }
        auto observation = [&] {
            ++imageCalls;
            auto parsed = QJsonDocument::fromJson(selectionObservation().toUtf8()).object();
            if ((mode == "three_targets" || mode == "one_unverified") && imageCalls == 1) {
                auto checks = parsed["checks"].toObject(); auto identity = checks["identity"].toObject();
                identity["status"] = mode == "one_unverified" ? "unverified" : "failed"; identity["evidence"] = "合成首目标身份未通过"; identity["repair"] = "保留原结论，不自动生成"; checks["identity"] = identity; parsed["checks"] = checks;
            }
            return QString::fromUtf8(json(parsed));
        };
        Object originalPending;
        if (mode == "pending_replay") {
            parent["protected_seq"] = 7; parent["protected_identity_epoch"] = "work-scope"; parent["protected_account_id"] = "work-owner";
            originalPending = {{"run_id", parent["id"]}, {"request_id", "original-scope-request"}, {"seq", 7}, {"role", "main"},
                {"input", Object{{"current_project", archive.get(projectId)}}}, {"tool_results", Array{}}};
            parent["protected_pending_request"] = originalPending; archive.putJob(parent);
        }
        Object interruptedStop;
        if (mode == "cancel_wait") {
            auto child = children.first().toObject(); child["status"] = "running"; archive.putJob(child);
            QTimer::singleShot(30, &executor, [signal] { signal->store(true); });
        }
        auto mainResponse = [&](const Object &wire) {
            ++mainCalls;
            guardCalls += wire["input"].toObject().contains("native_completion_guard") ? 1 : 0;
            if (mode == "pending_replay" && mainCalls == 1) need(wire == originalPending, "恢复原pending请求字节发生变化");
            if (mode == "cancel_wait" && mainCalls == 2) interruptedStop = wire;
            if (mode == "cancel_wait" && mainCalls == 3) need(wire == interruptedStop, "取消等待后的恢复没有沿原stop回执编号与原body");
            Array calls;
            auto add = [&](const QString &name, const Object &arguments) { calls.append(Object{{"id", QString("scope-%1-%2").arg(mainCalls).arg(calls.size())}, {"type", "function"},
                {"function", Object{{"name", name}, {"arguments", QString::fromUtf8(json(arguments))}}}}); };
            const QJsonValue revision = archive.get(projectId).value("revision");
            if (mode == "generate_only") return completed(wire, "本轮三个生成任务完成，未申请检查。");
            if (mainCalls == 1 && mode != "pending_replay") add("save_direction", {{"revision", revision}, {"patch", Object{{"bible", Object{{"asset_work_scope", scope()}}}}}, {"note", "本run步骤"}});
            if (mode == "pending_replay" && mainCalls == 2) add("inspect_image", {{"asset_id", "A"}, {"media_id", media[0].toObject()["id"]}});
            if ((mode == "review_one" || mode == "implicit_existing") && mainCalls == 2) add("inspect_image", {{"asset_id", "A"}, {"media_id", media[0].toObject()["id"]}});
            if (mode == "cached_adopt") {
                if (mainCalls == 2 || mainCalls == 4 || mainCalls == 6) add("select_asset_version", {{"revision", revision}, {"asset_id", assets[(mainCalls - 2) / 2].toObject()["id"]}, {"version_id", "v1"}, {"note", "复用当前真实已审结果采用"}});
                if (mainCalls == 3 || mainCalls == 5 || mainCalls == 7) add("read_project", {});
            }
            if (mode == "three_targets" || mode == "one_unverified") {
                if (mainCalls == 2) add("inspect_image", {{"asset_id", "A"}, {"media_id", media[0].toObject()["id"]}});
                if (mainCalls == 4) for (int i : {1, 2}) add("inspect_image", {{"asset_id", assets[i].toObject()["id"]}, {"media_id", media[i].toObject()["id"]}});
                if (mainCalls == 5 || mainCalls == 7) add("select_asset_version", {{"revision", revision}, {"asset_id", mainCalls == 5 ? "B" : "C"}, {"version_id", "v1"}, {"note", "当前实际审查通过，按原范围选用"}});
                if (mainCalls == 6 || mainCalls == 8) add("read_project", {});
            }
            auto response = completed(wire, calls.isEmpty() ? "三张全部完成实际像素审查，是否继续其他目标？" : QString(), calls);
            if (mode == "cancel_wait") {
                response["usage"] = Object{{"total_tokens", 1}};
                response["billing"] = Object{{"scope", "turn"}, {"ledger_ref", wire["request_id"]}, {"currency", "CNY"}, {"usage_cost_micros", 1}, {"actual_charge_micros", QJsonValue::Null}};
            }
            return response;
        };
        executor.protectedTransport_ = [&](const Object &wire) { return wire["role"] == "asset_review" ? completed(wire, observation()) : mainResponse(wire); };
        executor.visionTransport_ = [&](const Object &) { return json(Object{{"choices", Array{Object{{"finish_reason", "stop"}, {"message", Object{{"content", observation()}}}}}}}); };
        if (mode == "cached_adopt") {
            auto observer = archive.enqueue(projectId, "agent", {{"text", "先前已完成的实际候选审查"}, {"actor", "user"}});
            for (int i = 0; i < 3; ++i) executor.callTool(archive, projectId, "inspect_image", {{"asset_id", assets[i].toObject()["id"]}, {"media_id", media[i].toObject()["id"]}}, observer, {});
            observer["status"] = "succeeded"; archive.putJob(observer);
        }
        const auto previousImageCalls = imageCalls;
#if FBWX_DEVELOPER_BUILD
        executor.agentTransport_ = [&](const Object &) {
            const auto response = mainResponse({{"input", Object{{"native_completion_guard", parent.value("asset_selection_completion")}}}});
            return json(Object{{"choices", Array{Object{{"finish_reason", response["finish_reason"]}, {"message", Object{{"content", response["content"]}, {"tool_calls", response["tool_calls"]}}}}}}});
        };
        try {
            parent["result"] = mode == "pending_replay" || mode == "cancel_wait" ? executor.runProtectedAgent(archive, parent, signal, [](const QString &) {}) : executor.runAgent(archive, parent, signal, [](const QString &) {});
            parent["status"] = "succeeded";
        } catch (const Failure &failure) { parent["status"] = signal->load() ? "cancelled" : "failed"; parent["error"] = QString::fromUtf8(failure.what()); }
        archive.putJob(parent);
#else
        executor.execute(parent["id"].toString(), signal); parent = archive.job(parent["id"].toString());
#endif
        if (mode == "cancel_wait") {
            need(parent["status"] == "cancelled" && parent["protected_pending_request"] == interruptedStop && parent["protected_seq"] == interruptedStop["seq"] &&
                parent["result"].toObject()["completion_state"] == "partial", "取消原生等待丢失可恢复原stop请求或真实partial结果");
            signal->store(false); auto child = children.first().toObject(); child["status"] = "succeeded"; archive.putJob(child);
            executor.resume(parent["id"].toString()); parent = archive.job(parent["id"].toString());
            parent["result"] = executor.runProtectedAgent(archive, parent, signal, [](const QString &) {});
            parent["status"] = "succeeded"; archive.putJob(parent);
            need(mainCalls == 3 && imageCalls == 0 && parent["result"].toObject()["completion_state"] == "completed" &&
                !parent.contains("protected_pending_request") && parent["service_usage"].toArray().size() == 2 && archive.jobs(projectId).size() == 4,
                "原stop回放恢复产生新图审、生成或重复费用回执");
            return;
        }
        const auto result = parent["result"].toObject(), saved = archive.get(projectId);
        assetWorkCases.append(Object{{"mode", mode}, {"main_calls", mainCalls}, {"image_calls", imageCalls}, {"guards", guardCalls},
            {"completion_state", result["completion_state"]}, {"model_summary", result["model_summary"]}, {"progress", result["asset_work_progress"]}});
        if (mode == "stalled") {
            need(parent["status"] == "failed" && result["completion_state"] == "partial" && result["asset_work_progress"].toObject()["reviewed_asset_count"] == 0 &&
                 result["model_summary_history"].toArray().size() >= 2 && imageCalls == 0 && mainCalls == 4, "虚报已审且未完成被伪签或无界重试");
            return;
        }
        need(parent["status"] == "succeeded", "范围正常工作未成功 · " + parent["error"].toString());
        if (parent.contains("asset_work_scope")) {
            for (const auto &candidate : media) need(!result["summary"].toString().contains(candidate.toObject()["id"].toString()), "人类摘要泄露候选内部编号");
            need(!QRegularExpression("\\b(?:passed|failed|unverified|not_reviewed|inspect_existing_candidate)\\b").match(result["summary"].toString()).hasMatch(), "人类摘要仍含内部状态代码");
        }
        if (mode == "three_targets" || mode == "one_unverified") need(imageCalls == 3 && result["completion_state"] == "completed_with_issues" &&
            result["asset_work_progress"].toObject()["reviewed_asset_count"] == 3 && result["asset_work_progress"].toObject()["adopted_asset_count"] == 2 &&
            saved["assets"].toArray()[0].toObject()["adopted"] == "" && saved["assets"].toArray()[1].toObject()["adopted"] == "v1" &&
            saved["assets"].toArray()[2].toObject()["adopted"] == "v1" && !result["summary"].toString().contains("三张全部") &&
            result["model_summary"].toString().contains("三张全部") && mainCalls == 9, "首失败后没有检查并采用其余目标或公开统计不实");
        else if (mode == "generate_only") need(imageCalls == 0 && !parent.contains("asset_work_scope") && mainCalls == 1, "纯生成任务被新增图审");
        else if (mode == "scoped_generate_only") need(imageCalls == 0 && mainCalls == 2 && result["completion_state"] == "completed", "显式仅生成范围被新增检查");
        else if (mode == "cached_adopt") need(imageCalls == previousImageCalls && result["completion_state"] == "completed" &&
            result["asset_work_progress"].toObject()["adopted_asset_count"] == 3 && mainCalls == 8, "现成当前passed采用重复付费检查或没有真实读回");
        else need(imageCalls == 1 && result["completion_state"] == "completed" && saved["assets"].toArray()[0].toObject()["adopted"] == "" &&
            saved["reviews"].toArray().size() == originalReviews.size() + 1, "仅审一项发生越范围审查、采用或重复付费");
        need(archive.jobs(projectId).size() == (mode == "cached_adopt" ? 5 : 4), "完成守卫新建了媒体生成任务");
    });
    Array assetWorkChecks;
    for (const auto &value : checks) if (value.toObject()["name"].toString().startsWith("本run资产工作范围正常入口")) assetWorkChecks.append(value);
    writeBytes(appRoot + "/acceptance/asset-work-scope-tests.json", json(Object{{"schema", "asset-work-scope-tests/1"}, {"checks", assetWorkChecks}, {"cases", assetWorkCases}}, true));
    Array assetCompletionCases;
    for (const auto &variant : {"complete", "review_only", "unauthorized", "defer", "stage_review", "creative_review", "failed", "unverified",
                                "stale", "codex_stale", "concurrent", "cancel", "stalled", "false_scope", "history_scope", "negated_scope", "stale_revision"})
    test("实际资产审查采用收尾正常入口 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store archive(directory.path() + "/data");
        auto current = archive.create("资产收尾隔离样例"); const auto projectId = current["id"].toString();
        archive.setSetting("canvas-session", {{"identity_epoch", "asset-finish"}, {"account_id", "asset-finish-owner"}});
        QImage pixels(32, 32, QImage::Format_RGB32); pixels.fill(Qt::gray);
        const auto image = directory.path() + "/image.png"; need(pixels.save(image), "合成资产原件写入失败");
        const auto medium = archive.ingest(projectId, image, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
        Array assets;
        for (const auto &id : {"A", "B"}) assets.append(Object{{"id", id}, {"kind", "prop"}, {"description", "灰色方块道具"}, {"title", id},
            {"adopted", ""}, {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}, Object{{"id", "v2"}, {"media_id", medium["id"]}}}}});
        // Each observed media belongs to one candidate version. A second version
        // is reserved only for the concurrent explicit user-choice case.
        pixels.fill(Qt::blue); const auto otherImage = directory.path() + "/other.png"; need(pixels.save(otherImage), "第二原件写入失败");
        const auto other = archive.ingest(projectId, otherImage, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
        for (int index = 0; index < assets.size(); ++index) { auto asset = assets[index].toObject();
            auto versions = asset["versions"].toArray(); auto version = versions[1].toObject(); version["media_id"] = other["id"]; versions[1] = version;
            asset["versions"] = versions; assets[index] = asset; }
        current = archive.save(projectId, current["revision"].toInt(), {{"assets", assets}}, "正常入口合成候选");
        const auto initialRevision = current["revision"];
        QString text = "本轮完成A和B，实际图像审查通过后采用并读回。不发视频。";
        QString scopeQuote;
        if (mode == "review_only") { text = "本轮只审查，不采用。"; scopeQuote = "本轮只审查"; }
        if (mode == "unauthorized") { text = "检查这两张资产图片。"; scopeQuote = "检查这两张资产图片"; }
        if (mode == "defer") { text = "检查A和B，等我确认后再采用。"; scopeQuote = "等我确认后再采用"; }
        if (mode == "stage_review") { text = "本阶段只做图像审查，完成后交我审核，再继续下一阶段。"; scopeQuote = "完成后交我审核"; }
        if (mode == "creative_review") { text = "先完成图像审查，制作风格若有取舍请先问我。"; scopeQuote = "制作风格若有取舍请先问我"; }
        if (mode == "false_scope") scopeQuote = "不发视频";
        if (mode == "history_scope") { text = "此前只审查。现在完成A和B，通过后采用并读回。"; scopeQuote = "此前只审查"; }
        if (mode == "negated_scope") { text = "不要只审查，通过后采用A和B并读回。"; scopeQuote = "不要只审查"; }
        auto parent = archive.enqueue(projectId, "agent", {{"text", text}});
        if (mode == "codex_stale") { auto payload = parent["payload"].toObject(); payload["actor"] = "codex"; parent["payload"] = payload; archive.putJob(parent); }
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        const auto signal = std::make_shared<std::atomic_bool>(false);
        int mainCalls = 0, inspections = 0, guards = 0; Array originalReviews;
        auto observation = [&] {
            ++inspections; Object checks;
            const auto status = mode == "failed" ? "failed" : mode == "unverified" ? "unverified" : "passed";
            for (const auto &key : {"identity", "state", "geometry", "material", "framing", "requirements"})
                checks[key] = Object{{"status", status}, {"observed", "实际灰色方块合成原件"}, {"expected", "当前方块资产"},
                    {"evidence", "合成图片形体及画幅可读"}, {"repair", QString(status) == "failed" ? "修正合成缺陷" : ""}};
            return QString::fromUtf8(json(Object{{"checks", checks}, {"evidence", "仅作工具链回归的实际像素夹具"}}));
        };
        auto mainResponse = [&](const Object &request) {
            const auto step = mainCalls++;
            const auto latest = archive.get(projectId);
            if (!parent.value("asset_selection_completion").toObject().isEmpty() ||
                !request["input"].toObject()["native_completion_guard"].toObject().isEmpty()) ++guards;
            if (mode == "cancel" && step == 2) signal->store(true);
            Array calls;
            if (step == 0) for (const auto &id : {"A", "B"}) calls.append(call("inspect-" + QString(id), "inspect_image", {{"asset_id", id}, {"media_id", medium["id"]}}));
            if (step == 1) {
                originalReviews = latest["reviews"].toArray();
                if (mode == "stale" || mode == "codex_stale" || mode == "concurrent") {
                    auto changed = latest["assets"].toArray(); auto a = changed[0].toObject();
                    if (mode == "stale" || mode == "codex_stale") a["description"] = "用户已修订当前形体设定";
                    else { a["adopted"] = "v2"; a["selection"] = Object{{"actor", "user_interface"}, {"note", "用户同期另选"}}; }
                    changed[0] = a; archive.save(projectId, latest["revision"].toInt(), {{"assets", changed}}, "真实同期变更夹具");
                }
            }
            const bool full = mode == "complete" || mode == "stale_revision";
            if (full) {
                if (step == 2 || step == 5 || step == 8 || (mode == "stale_revision" && step == 4)) calls.append(call("read-" + QString::number(step), "read_project", {}));
                if (step == 3 || (mode == "stale_revision" && step == 5)) calls.append(call("select-a-" + QString::number(step), "select_asset_version",
                    {{"revision", mode == "stale_revision" && step == 3 ? initialRevision : latest["revision"]}, {"asset_id", "A"}, {"version_id", "v1"}, {"note", "本轮实际审查通过，按原授权采用"}}));
                if (step == 6) calls.append(call("select-b", "select_asset_version", {{"revision", latest["revision"]}, {"asset_id", "B"}, {"version_id", "v1"}, {"note", "当前实际审查通过"}}));
            }
            if ((mode == "stale" || mode == "codex_stale" || mode == "concurrent") && step == 2) calls.append(call("blocked-select", "select_asset_version",
                {{"revision", latest["revision"]}, {"asset_id", "A"}, {"version_id", "v1"}, {"note", "检查并发或旧依据拒绝"}}));
            QString answer = calls.isEmpty() ? "实际审查已保存，采用还需读取新revision，请用户继续。" : QString();
            if (step >= 2 && !scopeQuote.isEmpty()) {
                Array scope;
                for (const auto &id : {"A", "B"}) scope.append(Object{{"asset_id", id}, {"decision", mode == "defer" || mode == "stage_review" || mode == "creative_review" ? "awaiting_user" : "review_only"}, {"request_quote", scopeQuote}, {"reason", "按原用户实际范围结束"}});
                answer = QString::fromUtf8(json(Object{{"summary", mode == "creative_review" ? "请选择更偏写实还是绘本风格，再继续本阶段。" : "已完成本轮明确范围内的图片审查。"}, {"asset_selection_scope", scope}}));
            }
            if (full && step >= 9) answer = "已按当前实际审查采用A和B，并读回确认。";
            auto response = completed(request, answer, calls);
            response["usage"] = Object{{"total_tokens", 10}};
            response["billing"] = Object{{"ledger_ref", request["request_id"]}, {"currency", "CNY"}, {"usage_cost_micros", 10}, {"actual_charge_micros", QJsonValue::Null}};
            return response;
        };
        executor.protectedTransport_ = [&](const Object &request) {
            if (request["role"] == "asset_review") return completed(request, observation());
            return mainResponse(request);
        };
#if FBWX_DEVELOPER_BUILD
        executor.visionTransport_ = [&](const Object &) {
            return json(Object{{"choices", Array{Object{{"finish_reason", "stop"},
                {"message", Object{{"content", observation()}}}}}}});
        };
        executor.agentTransport_ = [&](const Object &request) {
            need(json(request).contains(text.toUtf8()), "开发Main丢失原任务范围");
            const auto response = mainResponse({{"run_id", parent["id"]}, {"request_id", QString::number(mainCalls)}, {"seq", mainCalls}, {"role", "main"}});
            return json(Object{{"choices", Array{Object{{"finish_reason", response["finish_reason"]}, {"message", Object{{"content", response["content"]}, {"tool_calls", response["tool_calls"]}}}}}}});
        };
        try { parent["result"] = executor.runAgent(archive, parent, signal, [](const QString &) {}); parent["status"] = "succeeded"; }
        catch (const Failure &error) { parent["status"] = signal->load() ? "cancelled" : "failed"; parent["error"] = QString::fromUtf8(error.what()); }
        archive.putJob(parent);
#else
        executor.execute(parent["id"].toString(), signal); parent = archive.job(parent["id"].toString());
#endif
        const auto saved = archive.get(projectId);
        const auto savedAssets = saved["assets"].toArray();
        const bool full = mode == "complete" || mode == "stale_revision";
        const bool scoped = mode == "review_only" || mode == "unauthorized" || mode == "defer" || mode == "stage_review" || mode == "creative_review";
        const bool noPass = mode == "failed" || mode == "unverified";
        Array finalChoices;
        for (const auto &value : savedAssets) finalChoices.append(Object{{"asset_id", value.toObject()["id"]}, {"adopted", value.toObject()["adopted"]}});
        assetCompletionCases.append(Object{{"mode", mode}, {"status", parent["status"]}, {"main_calls", mainCalls}, {"inspection_calls", inspections}, {"guard_turns", guards},
            {"result", parent["result"]}, {"final_choices", finalChoices}, {"original_reviews_unchanged", originalReviews == saved["reviews"].toArray()},
            {"checkpoint", parent["asset_selection_candidates"]}, {"read_revision", parent["asset_selection_read_revision"]}});
        writeBytes(appRoot + "/acceptance/native-asset-completion-cases.json", json(Object{{"synthetic", true}, {"edition", FBWX_DEVELOPER_BUILD ? "developer_direct" : "standard_execute"}, {"cases", assetCompletionCases}}, true));
        need(inspections == 2 && originalReviews == saved["reviews"].toArray(), "收尾重做收费审查或改写原始结论");
        if (full) need(parent["status"] == "succeeded" && mainCalls == 10 && guards >= 3 && savedAssets[0].toObject()["adopted"] == "v1" &&
            savedAssets[1].toObject()["adopted"] == "v1" && ProtectedDirector::pendingAssetSelection(archive, parent).isEmpty(), "原授权两资产没有正常读取、采用、读回或被两次上限截断");
        else if (mode == "cancel") need(parent["status"] == "cancelled" && savedAssets[0].toObject()["adopted"] == "", "取消后仍推进采用或丢失停止状态");
        else if (scoped || noPass) need(parent["status"] == "succeeded" && mainCalls <= 3 &&
            savedAssets[0].toObject()["adopted"] == "" && savedAssets[1].toObject()["adopted"] == "", "只审查、未授权或未通过发生自动采用或无法合法结束");
        else need(parent["status"] == "succeeded" && parent["result"].toObject()["completion_state"] == "partial" &&
            !parent["result"].toObject()["asset_selection_progress"].toObject()["candidates"].toArray().isEmpty() &&
            savedAssets[0].toObject()["adopted"] == (mode == "concurrent" ? "v2" : ""), "空转、旧依据或同期用户选择被伪装成完成或被覆盖");
        if (mode == "defer" || mode == "stage_review" || mode == "creative_review") need(parent["result"].toObject()["completion_state"] == "waiting_for_user", "真实人工确认门没有保留等待状态");
        if (mode == "creative_review") need(parent["result"].toObject()["summary"].toString().contains("请选择"), "真实创作问题被技术收尾吞掉");
        if (mode == "stalled") need(parent["result"].toObject()["summary"].toString().contains("请用户继续") &&
            !parent["result"].toObject()["model_summary"].toString().isEmpty(), "未完成回执丢失导演原始问题或说明");
    });
    test("服务额度不足明确反馈且不透传私有上游错误或改写计量", [&] {
        const Object request{{"run_id", "quota-fixture"}, {"request_id", "quota-fixture-0"}, {"seq", 0}, {"role", "direction_review"}};
        const Object usage{{"total_tokens", 123}}, billing{{"ledger_ref", "quota-original-ledger"}, {"actual_charge_micros", QJsonValue::Null}};
        ProtectedDirector::Response response; response.status = 503;
        response.body = json(Object{{"status", "unverified"}, {"code", "DIRECTOR_SERVICE_QUOTA_UNAVAILABLE"},
            {"error", "private provider https://private.invalid/secret"}, {"usage", usage}, {"billing", billing}});
        bool mapped = false;
        try { ProtectedDirector::turnResponse(request, response); }
        catch (const ServiceFailure &failure) {
            const auto text = QString::fromUtf8(failure.what()); const auto entry = failure.diagnostic["service_usage"].toArray().first().toObject();
            mapped = text == "制作服务当前额度不足，请联系服务方处理" && !failure.uncertain && entry["usage"] == usage && entry["billing"] == billing;
        }
        need(mapped, "额度错误被遮盖、泄露私有地址或计量改变");
    });
    for (const auto &variant : {"typed", "generic", "wrong_owner", "wrong_key", "wrong_scope", "repeated_missing", "transient_get"})
    test("原方向请求网络恢复保持原键边界 · " + QString(variant), [&] {
        const auto previousSession = store.setting("canvas-session");
        const QString publicAccount = "typed-public-account";
        const auto scope = QString::fromLatin1(QCryptographicHash::hash(("FBW:edgeone:" + publicAccount).toUtf8(), QCryptographicHash::Sha256).toHex()).left(32);
        store.setSetting("canvas-session", {{"identity_epoch", "typed-recovery"}, {"account_id", scope}});
        int posts = 0, gets = 0; Object original;
        const auto run = uid("recovery");
        auto transport = [&](const Object &request) -> Object {
            if (request["_http_method"] != "GET") {
                ++posts;
                if (posts == 1) {
                    original = request;
                    throw ServiceFailure("fixture first POST connection lost", 0, true,
                        {{"network_error_code", 2}, {"method", "POST"}, {"request_phase", "director_submit"}});
                }
                need(request == original, "原键恢复改变了冻结body");
                if (QString(variant) != "repeated_missing") return completed(request, "{}");
                throw ServiceFailure("fixture replay connection lost", 0, true);
            }
            ++gets;
            if (QString(variant) == "transient_get") {
                if (gets <= 2) throw ServiceFailure("fixture temporary GET lost", 0, true);
                return completed(request, "{}");
            }
            Object body{{"error", "本次读取无原持久记录"}};
            if (QString(variant) != "generic") {
                body["code"] = "NO_ORIGINAL_TURN"; body["account_id"] = QString(variant) == "wrong_owner" ? "another-owner" : publicAccount;
                body["request_id"] = QString(variant) == "wrong_key" ? "another-request" : request["request_id"].toString();
                body["owner_scope"] = QString(variant) == "wrong_scope" ? QString(32, '0') : scope;
                body["resume_original_post"] = true;
            }
            ProtectedDirector::Response missing; missing.status = 404; missing.body = json(body);
            return ProtectedDirector::turnResponse(request, missing);
        };
        bool uncertain = false; Object result;
        try { result = ProtectedDirector::review(store, run, "direction_review", {{"frozen", "same"}}, {}, transport); }
        catch (const ServiceFailure &failure) { uncertain = failure.uncertain; }
        if (QString(variant) == "typed") need(result["status"] == "completed" && posts == 2 && gets == 1, "typed原key恢复没有唯一重放");
        else if (QString(variant) == "transient_get") need(result["status"] == "completed" && posts == 1 && gets == 3, "暂态GET未有界恢复或重POST");
        else need(uncertain && posts == (QString(variant) == "repeated_missing" ? 2 : 1), "泛404、错owner/key/scope或重复缺记录盲目重POST");
        const auto saved = store.setting("protected-turn-poll-" + original["request_id"].toString());
        need(saved["request"] == original && saved["network_failures"].toArray().first().toObject()["network_error_code"] == 2 &&
            saved["network_failures"].toArray().first().toObject()["method"] == "POST", "恢复丢失原始冻结请求或首次网络诊断");
        store.setSetting("canvas-session", previousSession);
    });
    for (const auto &mode : {"stalled", "forked", "progress", "historical_partial", "negated_partial", "partial", "stage_only", "history", "waiting"})
    test("本run草稿目标收尾边界 · " + QString(mode), [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto sample = archive.create("草稿目标收尾隔离回归"); const auto projectId = sample["id"].toString();
        sample = ModelSelection::choose(archive, projectId, sample["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        archive.setSetting("canvas-session", {{"identity_epoch", "stage-test"}, {"account_id", "stage-owner"}});
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        archive.stageDirection(projectId, "history", sample["revision"].toInt(), 0,
            {{"analysis", Object{{"structure", "历史草稿"}}}}, {{"shots", 99}}, 0, "只作历史不属于本run");
        QString text = "本轮完成登记目标，每批1镜。timeline也不登记不提交，不发图片视频。最终commit_direction并read_project核对。";
        if (QString(mode) == "partial") text = "只暂存首批，等我确认后再补齐，不要调用commit_direction。";
        if (QString(mode) == "stage_only") text = "全部3镜完整暂存，不要调用commit_direction，暂存齐后结束。";
        if (QString(mode) == "historical_partial") text = "此前只暂存前6镜，现在请完成全部3镜并commit_direction/read_project。";
        if (QString(mode) == "negated_partial") text = "不要只暂存部分，继续完成本轮目标，最终commit_direction/read_project。";
        const bool finish = QString(mode) == "progress" || QString(mode) == "historical_partial" || QString(mode) == "negated_partial";
        auto current = archive.enqueue(projectId, "agent", {{"text", text}});
        Object external;
        if (QString(mode) == "waiting") external = archive.enqueue(projectId, "generation", {{"plan", Object{{"purpose", "asset"}, {"target_id", "waiting"}}}});
        int calls = 0, guards = 0;
        auto stage = [&](const QString &id, int number, int target) {
            const auto draft = archive.directionDraft(projectId, id);
            return call("stage-" + QString::number(calls), "stage_direction", {{"draft_id", id}, {"revision", archive.get(projectId)["revision"]},
                {"draft_revision", draft["draft_revision"].toInt()}, {"expected_counts", Object{{"shots", target}}}, {"expected_duration", target},
                {"patch", Object{{"shots", Array{Object{{"id", "S" + QString::number(number)}, {"duration", 1}}}}}}});
        };
        executor.protectedTransport_ = [&](const Object &request) {
            const auto seq = request["seq"].toInt(); ++calls;
            const auto guard = request["input"].toObject()["native_completion_guard"].toObject();
            if (!guard.isEmpty()) { ++guards; need(guard["tool"] == "stage_direction", "草稿目标被错误当作commit失败"); }
            Array tools;
            if (seq == 0 && QString(mode) != "history") tools.append(stage(QString(mode) == "forked" ? "old-target" : "active", 1, 3));
            if (QString(mode) == "forked" && seq == 1) tools.append(call("new-target", "stage_direction", {{"draft_id", "new-target"},
                {"revision", sample["revision"]}, {"draft_revision", 0}, {"expected_counts", Object{{"shots", 4}}},
                {"patch", Object{{"scenes", Array{Object{{"id", "SC"}}}}}}}));
            if (QString(mode) == "forked" && seq >= 2) need(guard["draft_id"] == "new-target" && guard["counts"].toObject()["shots"] == 0,
                "活动稿借用了其他稿S1或目标数量");
            if ((finish || QString(mode) == "stage_only") && (seq == 2 || seq == 4)) tools.append(stage("active", seq / 2 + 1, 3));
            if (finish && seq == 6) tools.append(call("commit", "commit_direction", {{"draft_id", "active"},
                {"draft_revision", archive.directionDraft(projectId, "active")["draft_revision"]}}));
            if (finish && seq == 7) tools.append(call("readback", "read_project", {}));
            if (QString(mode) == "waiting" && seq == 0) tools.append(call("wait", "wait_for_jobs", {{"job_ids", Array{external["id"]}}, {"timeout_seconds", 1}}));
            auto result = completed(request, tools.isEmpty() ? "当前批次已暂存，接下来继续。" : QString(), tools);
            const auto receipt = proof(request, skillRoot); result["model_rule_proof"] = receipt;
            result["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return result;
        };
#if FBWX_DEVELOPER_BUILD
        try { current["result"] = executor.runProtectedAgent(archive, current, {}, [](const QString &) {}); current["status"] = "succeeded"; }
        catch (const Failure &error) { current["status"] = "failed"; current["error"] = QString::fromUtf8(error.what()); }
        archive.putJob(current);
#else
        executor.execute(current["id"].toString(), std::make_shared<std::atomic_bool>(false)); current = archive.job(current["id"].toString());
#endif
        const auto active = archive.directionDraft(projectId, QString(mode) == "forked" ? "new-target" : "active");
        const auto diagnostic = QString::fromUtf8(json(Object{{"mode", mode}, {"calls", calls}, {"guards", guards}, {"status", current["status"]},
            {"error", current["error"]}, {"draft", active.value("draft_revision")}, {"progress", current["result"].toObject()["draft_progress"]}}));
        if (QString(mode) == "stalled" || QString(mode) == "forked")
            need(current["status"] == "failed" && calls == (QString(mode) == "forked" ? 5 : 4) && current["result"].toObject()["completion_state"] == "partial" &&
                active["status"] == "draft" && archive.get(projectId)["shots"].toArray().isEmpty(), "进展回复被当作完成或混合草稿 " + diagnostic);
        else if (finish)
            need(current["status"] == "succeeded" && calls == 9 && active["status"] == "committed" &&
                archive.get(projectId)["shots"].toArray().size() == 3, "每批1镜或timeline不提交误阻断完整目标 " + diagnostic);
        else if (QString(mode) == "stage_only")
            need(current["status"] == "succeeded" && calls == 6 && active["status"] == "draft" && active["patch"].toObject()["shots"].toArray().size() == 3,
                "明确只需暂存齐的任务被强迫提交 " + diagnostic);
        else if (QString(mode) == "partial")
            need(current["status"] == "succeeded" && calls == 2 && guards == 0 && active["patch"].toObject()["shots"].toArray().size() == 1,
                "明确只暂存首批的用户暂停被覆盖 " + diagnostic);
        else if (QString(mode) == "waiting")
            need(current["status"] == "failed" && calls == 2 && current["result"].toObject()["draft_progress"].toObject()["waiting_job_ids"].toArray().contains(external["id"]),
                "真实等待被忙循环或假完成替代 " + diagnostic);
        else need(current["status"] == "succeeded" && calls == 1 && guards == 0 && current.value("direction_draft_ids").toArray().isEmpty(), "历史草稿强迫本run继续 " + diagnostic);
        need(archive.directionDraft(projectId, "history")["status"] == "draft", "历史草稿被改动");
    });
    for (const bool recover : {false, true}) test(recover ? "提交失败后同run真实修复提交解除收尾拦截" : "提交失败后虚假完成不能标成功且保留原草稿", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto sample = archive.create("真实提交回执收尾");
        const auto projectId = sample["id"].toString();
        sample = ModelSelection::choose(archive, projectId, sample["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        const auto draft = archive.stageDirection(projectId, "unfinished", sample["revision"].toInt(), 0,
            {{"analysis", Object{{"structure", "原暂存稿独有内容"}}}, {"timeline", Array{Object{{"id", "virtual"}, {"track", "video"},
                {"start", 0}, {"in", 0}, {"out", 1}, {"media_id", "missing"}}}}}, {}, 0, "合成虚拟剪辑失败夹具");
        archive.setSetting("canvas-session", {{"identity_epoch", "commit-test"}, {"account_id", "commit-owner"}});
        Engine executor(archive.root(), directory.path() + "/isolated-app", skillRoot); executor.timer_.stop();
        auto current = archive.enqueue(projectId, "agent", {{"text", "保存已授权设计并核对正式项目"}});
        int calls = 0, guards = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; const auto seq = request["seq"].toInt();
            if (seq >= 2) {
                const auto guard = request["input"].toObject()["native_completion_guard"].toObject();
                if (seq < 4) need(guard["tool"] == "commit_direction" && !guard["error"].toString().isEmpty(), "恢复没有真实失败依据");
                if (!guard.isEmpty()) ++guards;
            }
            Array tools;
            if (seq == 0) tools.append(call("failed-commit", "commit_direction", {{"draft_id", "unfinished"}, {"draft_revision", draft["draft_revision"]}}));
            if (recover && seq == 2) tools.append(call("fix-draft", "stage_direction", {{"draft_id", "unfinished"},
                {"revision", sample["revision"]}, {"draft_revision", draft["draft_revision"]}, {"patch", Object{{"timeline", Array{
                    Object{{"id", "virtual"}, {"track", "subtitle"}, {"text", "合成字幕夹具"}}}}}}}));
            if (recover && seq == 3) tools.append(call("real-commit", "commit_direction", {{"draft_id", "unfinished"},
                {"draft_revision", archive.directionDraft(projectId, "unfinished")["draft_revision"]}}));
            auto result = completed(request, seq == 4 ? "真实提交已核对。" : "提交成功，全部已读回。", tools);
            const auto receipt = proof(request, skillRoot);
            result["model_rule_proof"] = receipt; result["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return result;
        };
#if FBWX_DEVELOPER_BUILD
        try { current["result"] = executor.runProtectedAgent(archive, current, {}, [](const QString &) {}); current["status"] = "succeeded"; }
        catch (const Failure &error) { current["status"] = "failed"; current["error"] = QString::fromUtf8(error.what()); }
        archive.putJob(current);
#else
        executor.execute(current["id"].toString(), std::make_shared<std::atomic_bool>(false));
        current = archive.job(current["id"].toString());
#endif
        const auto saved = archive.get(projectId), remaining = archive.directionDraft(projectId, "unfinished");
        const auto diagnostic = QString::fromUtf8(json(Object{{"job_status", current["status"]}, {"error", current["error"]},
            {"calls", calls}, {"guards", guards}, {"draft_status", remaining["status"]}, {"actions", current["actions"]}}));
        if (recover) need(current["status"] == "succeeded" && calls == 5 && guards == 2 &&
            saved["analysis"].toObject()["structure"] == "原暂存稿独有内容" && saved["timeline"].toArray().first().toObject()["track"] == "subtitle" &&
            remaining["status"] == "committed", "真实提交没有解除失败状态或丢失草稿内容 " + diagnostic);
        else need(current["status"] == "failed" && calls == 4 && guards == 2 && saved["analysis"] == sample["analysis"] &&
            remaining["status"] == "draft" && remaining["patch"].toObject()["analysis"].toObject()["structure"] == "原暂存稿独有内容" &&
            current["partial_text"] == "暂存稿尚未提交成功，原草稿和正式项目已保留。", "假完成获成功状态或原草稿丢失 " + diagnostic);
    });
    test("普通导演正常worker超过48轮仍在原run完成后续保存", [&] {
        QTemporaryDir directory; Store data(directory.path());
        auto sample = data.create("长授权任务");
        const auto projectId = sample["id"].toString();
        sample = ModelSelection::choose(data, projectId, sample["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        data.setSetting("canvas-session", {{"identity_epoch", "long-run"}, {"account_id", "long-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = data.enqueue(projectId, "agent", {{"text", "完成已有授权的全部设计阶段"}});
        const auto runId = job["id"].toString(); int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            const auto seq = request["seq"].toInt();
            need(request["run_id"] == runId && request["request_id"] == runId + "-" + QString::number(seq) && seq == calls++, "长任务创建了新run或乱序请求");
            if (seq < 50) return completed(request, {}, Array{call(QString("read-%1").arg(seq), "read_project", {})});
            if (seq == 50) {
                const auto current = request["input"].toObject()["current_project"].toObject();
                auto response = completed(request, {}, Array{call("late-save", "save_direction", {{"revision", current["revision"]},
                    {"patch", Object{{"analysis", Object{{"structure", "第51轮实际保存"}}}}}, {"note", "完整授权延续"}})});
                const auto receipt = proof(request, skillRoot); response["model_rule_proof"] = receipt;
                response["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return response;
            }
            return completed(request, "授权阶段已完成并已核对保存。");
        };
#if FBWX_DEVELOPER_BUILD
        const auto result = executor.runProtectedAgent(data, job, {}, [](const QString &) {});
#else
        executor.execute(runId, std::make_shared<std::atomic_bool>(false));
        job = data.job(runId); const auto result = job["result"].toObject();
        need(job["status"] == "succeeded", "普通worker没有依据真实终结完成");
#endif
        need(calls == 52 && data.get(projectId)["analysis"].toObject()["structure"] == "第51轮实际保存" &&
            result["summary"] == "授权阶段已完成并已核对保存。" && job["protected_seq"] == 52,
            "48轮被当成授权完成或丢失后续真实保存");
    });
    test("长导演任务预算阻断保留原请求且不会返回假完成", [&] {
        QTemporaryDir directory; Store data(directory.path());
        const auto projectId = data.create("长任务预算阻断")["id"].toString();
        data.setSetting("canvas-session", {{"identity_epoch", "budget-run"}, {"account_id", "budget-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = data.enqueue(projectId, "agent", {{"text", "继续完整授权任务"}}); int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) -> Object {
            ++calls;
            if (request["seq"].toInt() == 53) throw ServiceFailure("当前账号制作预算不足，已保存任务仍待完成", 402, false);
            return completed(request, {}, Array{call(QString("budget-%1").arg(calls), "read_project", {})});
        };
#if FBWX_DEVELOPER_BUILD
        bool blocked = false;
        try { executor.runProtectedAgent(data, job, {}, [](const QString &) {}); }
        catch (const ServiceFailure &error) { blocked = error.status == 402; }
        need(blocked, "预算阻断被当成完成");
#else
        executor.execute(job["id"].toString(), std::make_shared<std::atomic_bool>(false)); job = data.job(job["id"].toString());
        need(job["status"] == "failed" && job["error"].toString().contains("预算不足"), "普通worker预算阻断仍标成功");
#endif
        need(calls == 54 && job["protected_seq"] == 53 && job["protected_pending_request"].toObject()["seq"] == 53,
            "预算阻断后丢失原seq或继续发起付费请求");
    });
    test("长导演任务取消保留原回合且恢复沿同key继续", [&] {
        QTemporaryDir directory; Store data(directory.path());
        const auto projectId = data.create("长任务取消恢复")["id"].toString();
        data.setSetting("canvas-session", {{"identity_epoch", "cancel-long"}, {"account_id", "cancel-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = data.enqueue(projectId, "agent", {{"text", "持续完成授权设计"}});
        auto cancel = std::make_shared<std::atomic_bool>(false); Object original; int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            if (request["seq"].toInt() == 51) { original = request; cancel->store(true); }
            return completed(request, {}, Array{call(QString("cancel-%1").arg(request["seq"].toInt()), "read_project", {})});
        };
        bool stopped = false;
        try { executor.runProtectedAgent(data, job, cancel, [](const QString &) {}); } catch (const Failure &) { stopped = true; }
        const auto saved = job["protected_native_receipts"].toObject();
        need(stopped && calls == 52 && job["protected_pending_request"].toObject() == original &&
            saved["request_id"] == original["request_id"] && saved["request_hash"] == digest(original) &&
            saved["response"].toObject()["status"] == "completed" && saved["response"].toObject()["seq"] == 51 &&
            saved["results"].toObject().isEmpty(), "取消后仍继续、丢失原回合或漏存已成功Main响应");
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            const auto results = request["tool_results"].toArray();
            need(request["run_id"] == original["run_id"] && request["request_id"] == original["run_id"].toString() + "-52" &&
                request["seq"] == 52 && results.size() == 1 &&
                results.first().toObject()["tool_call_id"] == "cancel-51" &&
                !results.first().toObject()["content"].toObject().contains("error"),
                "取消恢复没有复用原成功Main、执行原工具并沿同run进入下一seq");
            return completed(request, "原授权已继续完成。");
        };
        const auto result = executor.runProtectedAgent(data, job, {}, [](const QString &) {});
        need(calls == 53 && result["summary"] == "原授权已继续完成。", "取消恢复未沿同一授权请求完成");
    });
    test("空项目两秒Wan3镜头引用不存在时原回合自行修正并保存", [&] {
        QTemporaryDir dir;
        Store data(dir.path());
        auto project=data.create("两秒单镜头");
        data.setSetting("canvas-session",{{"identity_epoch","single-shot-session"},{"account_id","test-project-owner"}});
        const auto projectId=project["id"].toString();
        project=ModelSelection::choose(data,projectId,project["revision"].toInt(),"wan3",{},{{"actor","user_interface"}});
        Engine runner(data.root(),appRoot,skillRoot);runner.timer_.stop();
        auto job=data.enqueue(projectId,"agent",{{"text","用Wan3生成一条2秒的片子"}});
        const auto initial=project["revision"];
        int count=0;
        runner.protectedTransport_=[&](const Object &request) {
            const int turn=count++;
            const auto results=request["tool_results"].toArray();
            if (turn==1) {
                const auto correction=results.first().toObject()["content"].toObject();
                need(correction["code"]=="SHOT_ASSET_REFERENCE_MISSING" && correction["missing_id"]=="woman_station" &&
                    correction["revision"]==initial && correction["available_count"].toInt(-1)==0 && !correction["next_step"].toString().isEmpty(),
                    "模型没有收到针对本镜头的可执行修复回执");
            }
            if (turn>=2) {
                need(turn==2 && data.get(projectId)["shots"].toArray().size()==1,"修复未保存或产生额外回合");
                return completed(request,"两秒单镜头设计已保存。");
            }
            const Object shot{{"id","S01"},{"scene_id","SC01"},{"duration",2},{"intent","建立雨夜车站"},
                {"action","女人抬眼"},{"camera","近景固定"},{"geometry_prompt","站牌左侧人物面对街道"},
                {"sound","雨声"},{"continuity","抬眼后停住"},{"asset_ids",turn==0?Array{"woman_station"}:Array{}}};
            const Object patch{{"scenes",Array{Object{{"id","SC01"},{"title","雨夜车站"}}}},{"shots",Array{shot}}};
            auto response=completed(request,{},Array{call("save-"+QString::number(turn),"save_direction",
                {{"revision",initial},{"patch",patch},{"note","单镜头设计"}})});
            const auto receipt=proof(request,skillRoot);
            response["model_rule_proof"]=receipt;
            response["rules"]=Object{{"file_count",2},{"total_bytes",1234},{"sha256",receipt["rules_basis"]}};
            return response;
        };
        const auto result=runner.runProtectedAgent(data,job,{},[](const QString &){});
        need(count==3 && result["summary"]=="两秒单镜头设计已保存。" && data.jobs(projectId).size()==1 &&
            data.get(projectId)["shots"].toArray().first().toObject()["asset_ids"].toArray().isEmpty(),
            "未在原任务内修正引用，或意外下单");
    });
    test("受保护主导演在本地执行选模和设计工具且只接收规则摘要", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "用Wan3"}, {"actor", "user"}});
        int turns = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            need(request["role"] == "main" && request["seq"].toInt() == turns++, "主会话顺序不一致");
            const auto actual = request["input"].toObject()["current_project"].toObject();
            need(!request["input"].toObject().contains("director_rules"), "客户端发送了私有规则正文");
            if (request["seq"] == 0)
                return completed(request, {}, Array{call("select", "select_video_model", {{"revision", actual["revision"]},
                    {"family", "wan3"}, {"source_job_id", job["id"]}, {"quote", "用Wan3"}})});
            auto response = request["seq"] == 1 ? completed(request, {}, Array{call("design", "save_direction",
                {{"revision", actual["revision"]}, {"patch", Object{{"bible", Object{{"visual", "日间自然光线"}}}}}, {"note", "模型专项设计"}})})
                : completed(request, "模型已确认，导演设计已保存。");
            const auto receipt = proof(request, skillRoot);
            response["model_rule_proof"] = receipt;
            response["rules"] = Object{{"version", "fixture"}, {"sha256", receipt["rules_basis"]}};
            return response;
        };
        const auto result = engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        project = store.get(pid);
        need(turns == 3 && result["actions"].toArray().size() == 2 && project["bible"].toObject()["visual"] == "日间自然光线",
             "主导演没有通过本地工具真实保存");
        need(ProtectedDirector::rulesReady(job, ModelSelection::state(project)), "规则摘要没有绑定当前选择");
        auto changed = ModelSelection::state(project); changed["selection_id"] = "changed";
        need(!ProtectedDirector::rulesReady(job, changed), "旧规则凭据继续覆盖模型变更");
    });
    test("真实服务暂存省略revision使用可信回合版本并保留完整草稿", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "继续导演设计"}});
        int turns = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++turns;
            if (request["seq"] == 0) {
                auto response = completed(request, {}, Array{call("stage-missing", "stage_direction", {{"draft_id", "trusted-context"}, {"draft_revision", 0},
                    {"patch", Object{{"scenes", Array{Object{{"id", "SC-trusted"}, {"title", "可信场次"}}}}}}})});
                const auto receipt = proof(request, skillRoot); response["model_rule_proof"] = receipt;
                response["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return response;
            }
            need(!request["tool_results"].toArray().first().toObject()["content"].toObject().contains("error"), "缺字段被误报并发冲突");
            return completed(request, "草稿已保存");
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(turns == 2 && store.directionDraft(pid, "trusted-context")["patch"].toObject()["scenes"].toArray().size() == 1,
             "可信上下文暂存没有落盘");
        bool denied = false;
        try { engine.callTool(store, pid, "stage_direction", {{"draft_id", "no-context"}, {"draft_revision", 0}, {"patch", Object{{"analysis", Object{{"x", "y"}}}}}}, job); }
        catch (const Failure &error) { denied = QString::fromUtf8(error.what()).contains("缺少项目 revision"); }
        need(denied, "没有可信回合时隐式采用了当前版本");
    });
    test("后台候选与审查追加可安全续存和提交而采用或设计变更仍冲突", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("后台候选并发暂存"); const auto projectId = p["id"].toString();
        Object a{{"id", "A"}, {"kind", "prop"}, {"title", "道具"}, {"description", "黑色伞"}, {"versions", Array{}}, {"adopted", ""}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{a}}}, "原始设定");
        QImage image(32, 32, QImage::Format_RGB32); image.fill(Qt::gray);
        const auto file = directory.path() + "/candidate.png"; need(image.save(file), "候选夹具写入失败");
        const auto medium = archive.ingest(projectId, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
        const auto base = p;
        auto staged = archive.stageDirection(projectId, "background", p["revision"].toInt(), 0, {{"analysis", Object{{"structure", "原有设计的分批分析"}}}}, {}, 0, "暂存");
        a["versions"] = Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{a}}, {"reviews", Array{Object{{"id", "pending"}, {"kind", "asset"}, {"status", "unverified"}}}}}, "候选后台入档");
        need(Store::canRebaseDirection(base, p), "候选追加被当成导演设计改变");
        staged = archive.stageDirection(projectId, "background", base["revision"].toInt(), staged["draft_revision"].toInt(),
            {{"analysis", Object{{"continuity", "动作状态保持"}}}}, {}, 0, "续存");
        a["versions"] = Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}, Object{{"id", "v2"}, {"media_id", medium["id"]}}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{a}}}, "第二候选入档");
        p = archive.commitDirection(projectId, "background", staged["draft_revision"].toInt());
        need(p["analysis"].toObject()["continuity"] == "动作状态保持" && p["assets"].toArray().first().toObject()["versions"].toArray().size() == 2 &&
            p["reviews"].toArray().size() == 1, "提交覆盖了后台候选或审查");
        const auto expected = p;
        for (const auto &field : {"description", "adopted", "generation"}) {
            auto changed = a; changed[field] = "实际改变";
            auto candidate = expected; candidate["assets"] = Array{changed};
            need(!Store::canRebaseDirection(expected, candidate), "资产设计或采用变化被忽略");
        }
        auto changed = expected; changed["source"] = "用户新稿";
        need(!Store::canRebaseDirection(expected, changed), "真实原稿更改被忽略");
    });
    test("混合阶段空事实补丁保持用户决定且显式删除改写仍拒绝", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("空事实补丁"); const auto projectId = p["id"].toString();
        const Object decision{{"id", "D1"}, {"kind", "confirmed_decision"}, {"text", "保持15秒"}};
        p = archive.save(projectId, p["revision"].toInt(), {{"facts", Array{decision}}}, "用户决定");
        p = archive.save(projectId, p["revision"].toInt(), {{"facts", Array{}}, {"analysis", Object{{"theme", "交接"}}}}, "混合分析", true);
        need(p["facts"].toArray() == Array{decision} && p["analysis"].toObject()["theme"] == "交接", "默认空列表删除了用户决定");
        bool denied = false;
        try { archive.save(projectId, p["revision"].toInt(), {{"facts", Array{}}}, "明确清空", true); } catch (const Failure &) { denied = true; }
        need(denied, "单独删除用户决定仍被允许");
        auto altered = decision; altered["text"] = "改成30秒"; denied = false;
        try { archive.save(projectId, p["revision"].toInt(), {{"facts", Array{altered}}, {"analysis", Object{}}}, "改写", true); } catch (const Failure &) { denied = true; }
        need(denied, "混合补丁非空改写绕过保护");
    });
    {
        QTemporaryDir directory; Store archive(directory.path());
        auto current = archive.create("save_direction事实按id合并", "甲先稳箱再接伞。"); const auto projectId = current["id"].toString();
        const Object decision1{{"id", "D1"}, {"kind", "confirmed_decision"}, {"text", "保持15秒"}, {"custom_source", "既有用户记录"}};
        const Object decision2{{"id", "D2"}, {"kind", "confirmed_decision"}, {"text", "保持中文对白"}};
        const Object fact{{"id", "F1"}, {"kind", "source_fact"}, {"text", "甲先稳箱"}, {"quote", "甲先稳箱"}, {"custom_note", "保留原字段"}};
        current = archive.save(projectId, current["revision"].toInt(), {{"facts", Array{decision1, decision2, fact}}}, "既有事实");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop(); Object job;
        auto saveFacts = [&](const QJsonValue &items) {
            const auto saved = executor.callTool(archive, projectId, "save_direction", {{"revision", archive.get(projectId)["revision"]},
                {"patch", Object{{"facts", items}, {"analysis", Object{{"structure", "已记录当前阶段"}}}}}, {"note", "仅提交本次事实变化"}}, job);
            current = archive.get(projectId); return saved;
        };
        test("save_direction非空部分事实追加保留全部既有用户决定与顺序", [&] {
            const Object appended{{"id", "J03"}, {"kind", "proposal"}, {"text", "按现有候选继续核对几何"}};
            saveFacts(Array{appended});
            need(current["facts"].toArray() == Array{decision1, decision2, fact, appended}, "部分追加删除或重排了既有事实");
            saveFacts(Array{});
            need(current["facts"].toArray() == Array{decision1, decision2, fact, appended}, "空列表清空了工具现有事实");
        });
        test("save_direction同id部分字段合并保留用户决定的原始字段", [&] {
            saveFacts(Array{Object{{"id", "D1"}, {"text", "保持15秒"}}, Object{{"id", "F1"}, {"text", "甲先稳箱再接伞"}}});
            const auto facts = current["facts"].toArray();
            need(facts[0].toObject() == decision1 && facts[1].toObject() == decision2 && facts[2].toObject()["quote"] == fact["quote"] &&
                facts[2].toObject()["custom_note"] == fact["custom_note"] && facts[2].toObject()["text"] == "甲先稳箱再接伞", "合并覆盖了用户确认或未提供字段");
        });
        test("save_direction同id改写既有用户决定继续拒绝并整笔回滚", [&] {
            const auto before = archive.get(projectId); bool denied = false;
            try { saveFacts(Array{Object{{"id", "D1"}, {"text", "改成30秒"}}}); }
            catch (const Failure &error) { denied = QString::fromUtf8(error.what()).contains("用户决定不可"); }
            need(denied && archive.get(projectId) == before, "部分合并绕过用户决定保护");
        });
        test("save_direction重复或缺失事实id明确拒绝且不留部分追加", [&] {
            const Object first{{"id", "J04"}, {"kind", "proposal"}, {"text", "第一条过程记录"}};
            auto duplicate = first; duplicate["text"] = "同id冲突内容";
            for (const auto &invalid : Array{Array{first, duplicate}, Array{Object{{"kind", "proposal"}, {"text", "缺编号"}}}, QJsonValue("invalid")}) {
                const auto before = archive.get(projectId); bool denied = false;
                try { saveFacts(invalid); } catch (const Failure &error) { denied = QString::fromUtf8(error.what()).contains("facts"); }
                need(denied && archive.get(projectId) == before, "事实id冲突或无效列表留下了半笔内容");
            }
        });
        test("普通Store手工保存仍保留事实完整替换语义", [&] {
            current = archive.save(projectId, current["revision"].toInt(), {{"facts", Array{}}}, "用户手工替换事实");
            need(current["facts"].toArray().isEmpty(), "工具事实合并改变了手工Store语义");
        });
    }
    test("同回合后台无关落盘续执行且真实人工设计变更可读取后重新判断", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "核对并存分析"}});
        const auto before = store.get(pid); int turns = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++turns;
            if (request["seq"] == 0) {
                auto current = store.get(pid); auto reviews = current["reviews"].toArray();
                reviews.append(Object{{"id", uid("review")}, {"kind", "asset"}, {"status", "unverified"}});
                store.save(pid, current["revision"].toInt(), {{"reviews", reviews}}, "后台审查记录");
                return completed(request, {}, Array{call("analysis", "save_direction", {{"revision", before["revision"]},
                    {"patch", Object{{"analysis", Object{{"structure", "后台工作继续时保存分析"}}}}}, {"note", "保存分析"}})});
            }
            need(!request["tool_results"].toArray().first().toObject()["content"].toObject().contains("error"), "无关审查追加误拦分析保存");
            return completed(request, "已保存");
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(turns == 2 && store.get(pid)["analysis"].toObject()["structure"] == "后台工作继续时保存分析", "语义无变化时仍未保存");
        job = store.enqueue(pid, "agent", {{"text", "继续核对"}}); bool conflict = false, readSucceeded = false;
        engine.protectedTransport_ = [&](const Object &request) {
            if (request["seq"] == 0) {
                const auto current = store.get(pid); store.save(pid, current["revision"].toInt(), {{"title", "人工改变标题"}}, "人工更改");
                return completed(request, {}, Array{call("stale", "save_direction", {{"revision", current["revision"]}, {"patch", Object{{"analysis", Object{{"theme", "旧工作"}}}}}}),
                    call("refresh", "read_project", {{"section", "analysis"}})});
            }
            const auto outputs = request["tool_results"].toArray();
            conflict = outputs[0].toObject()["content"].toObject().contains("error");
            readSucceeded = !outputs[1].toObject()["content"].toObject().contains("error");
            return completed(request, "已读取变更，设计待重新核对");
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(conflict && readSucceeded, "真实设计更改被覆盖或无法读取新内容");
    });
    test("服务回合不确定时保留同一请求并在恢复时复用原键", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "查看当前设计"}});
        Object first;
        engine.protectedTransport_ = [&](const Object &request) {
            first = request;
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "unknown"},
                {"usage", Object{{"prompt_tokens", 10}}}, {"billing", Object{{"ledger_ref", "fixture-main"}, {"status", "reserved"}, {"reserved_credits", 2}}}};
        };
        bool uncertain = false;
        try { engine.runProtectedAgent(store, job, {}, [](const QString &) {}); }
        catch (const ServiceFailure &error) { uncertain = error.uncertain; }
        need(uncertain && job["protected_pending_request"].toObject() == first, "不确定请求被丢弃或标成确定失败");
        engine.protectedTransport_ = [&](const Object &request) {
            need(request == first, "恢复时创建了新请求或改变了请求体");
            auto result = completed(request, "当前设计已保存。");
            result["usage"] = Object{{"prompt_tokens", 10}, {"completion_tokens", 5}};
            result["billing"] = Object{{"ledger_ref", "fixture-main"}, {"status", "charged"}, {"charged_credits", 2}, {"released_credits", 0}};
            return result;
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(job["service_usage"].toArray().size() == 1 && job["service_usage"].toArray().first().toObject()["billing"].toObject()["status"] == "charged",
             "恢复重复计费记录或丢失最终真实账务状态");
    });
    test("跨会话响应不能执行本地工具或覆盖项目", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "检查项目"}});
        const auto before = store.get(pid);
        engine.protectedTransport_ = [&](const Object &request) { auto response = completed(request, "无效回合"); response["run_id"] = "other"; return response; };
        bool rejected = false;
        try { engine.runProtectedAgent(store, job, {}, [](const QString &) {}); } catch (const Failure &) { rejected = true; }
        need(rejected && store.get(pid) == before, "跨会话响应改变了项目");
    });
    test("已保存本地工具回执在恢复同回合时复用且不重复执行", [&] {
        const auto before = store.get(pid);
        auto job = store.enqueue(pid, "agent", {{"text", "项目帧率设为30"}});
        const Object arguments{{"revision", before["revision"]}, {"changes", Object{{"fps", 30}}}};
        const auto result = engine.callTool(store, pid, "update_project_settings", arguments, job);
        const Object request{{"run_id", job["id"]}, {"request_id", job["id"].toString() + "-0"}, {"seq", 0}, {"role", "main"},
            {"input", Object{{"current_project", before}}}, {"tool_results", Array{}}, {"tools", engine.toolDefinitions()["tools"]}};
        job["protected_pending_request"] = request;
        job["protected_identity_epoch"] = "director-fixture";
        job["protected_account_id"] = "director-owner";
        job["protected_native_receipts"] = Object{{"request_id", request["request_id"]}, {"project_revision", store.get(pid)["revision"]},
            {"results", Object{{"settings", result}}}};
        const int revision = store.get(pid)["revision"].toInt();
        engine.protectedTransport_ = [&](const Object &incoming) {
            if (incoming["seq"] == 0) return completed(incoming, {}, Array{call("settings", "update_project_settings", arguments)});
            need(incoming["tool_results"].toArray().first().toObject()["content"].toObject()["revision"] == revision,
                 "恢复没有复用真实本地回执");
            return completed(incoming, "帧率已更新。");
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(store.get(pid)["revision"] == revision, "恢复重复执行了本地修改");
    });
    for (const auto &mode : {"same_response", "next_response"})
    test(QString("历史项目cap未派发拒绝保留原回执但不再强迫人工预算恢复 · %1").arg(mode), [&] {
        QTemporaryDir directory; Store data(directory.path());
        const auto source = data.create("只计量无项目cap", "甲听见敲门后抬眼。"); const auto projectId = source["id"].toString();
        data.setSetting("canvas-session", {{"identity_epoch", "child-budget-epoch"}, {"account_id", "child-budget-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = data.enqueue(projectId, "agent", {{"text", "继续已授权的设计"}, {"actor", "codex"}});
        int mainCalls = 0, designCalls = 0;
        auto plan = [&](const QString &id) { return call(id, "plan_direction", {{"scope", "global"}, {"complete", false}, {"target_duration", 10}, {"repair_notes", id}}); };
        executor.protectedTransport_ = [&](const Object &request) -> Object {
            if (request["role"] == "direction_design") {
                ++designCalls;
                throw ServiceFailure("历史项目累计cap未派发拒绝夹具", 402, false,
                    {{"code", "API_BUDGET_EXCEEDED"}, {"error_status", 402}, {"dispatch_state", "not_dispatched"}, {"billing", QJsonValue::Null}});
            }
            ++mainCalls; const auto seq = request["seq"].toInt();
            if (seq == 0) {
                Array calls{call("saved-settings", "update_project_settings", {{"revision", source["revision"]}, {"changes", Object{{"fps", 30}}}}), plan("blocked-first")};
                if (QString(mode) == "same_response") calls.append(plan("blocked-second"));
                return completed(request, {}, calls);
            }
            const auto outputs = request["tool_results"].toArray();
            need(!outputs.isEmpty() && outputs.last().toObject()["content"].toObject()["code"] == "API_BUDGET_EXCEEDED", "真实旧拒绝未交还Main");
            if (QString(mode) == "next_response" && seq == 1) return completed(request, {}, Array{plan("blocked-second")});
            return completed(request, "已读取真实旧拒绝，不设置或提高项目预算。");
        };
        const auto result = executor.runProtectedAgent(data, job, {}, [](const QString &) {});
        need(result["summary"] == "已读取真实旧拒绝，不设置或提高项目预算。" && designCalls == 2 &&
             mainCalls == (QString(mode) == "same_response" ? 2 : 3) && data.get(projectId)["spec"].toObject()["fps"] == 30 &&
             job.value("budget_pause").toObject().isEmpty() && !job.contains("protected_pending_request") &&
             job.value("service_usage").toArray().isEmpty(), "旧项目cap仍触发人工resume/重复本地操作/伪造收费或丢失回执");
    });
    test("未登录和已取消请求在网络提交前停止", [&] {
        bool denied = false, stopped = false;
        try { ProtectedDirector::turn(store, {}, {}); } catch (const Failure &) { denied = true; }
        try { ProtectedDirector::turn(store, {}, std::make_shared<std::atomic_bool>(true)); } catch (const Failure &) { stopped = true; }
        need(denied && stopped, "账号与停止前置检查没有生效");
    });
    test("服务会话比较更新保持退出后的账号状态", [&] {
        const Object original{{"cookies", "fixture-original"}};
        store.setSetting("cookie-cas-fixture", original);
        store.setSetting("cookie-cas-fixture", {});
        need(!store.compareSetSetting("cookie-cas-fixture", original, {{"cookies", "fixture-rotated"}}) &&
            store.setting("cookie-cas-fixture").isEmpty(), "旧worker会话复活了已退出账号");
        need(store.compareSetSetting("cookie-cas-fixture", {}, original) && store.setting("cookie-cas-fixture") == original,
            "合法会话比较更新没有保存");
    });
    test("服务规则凭据缺文档或角色错误时整项拒绝且不授设计权限", [&] {
        for (const auto &variant : {"official", "wrapper", "role", "wan_hash"}) {
            auto job = store.enqueue(pid, "agent", {{"text", "核对规则"}});
            const Object request{{"run_id", job["id"]}, {"input", Object{{"current_project", store.get(pid)}}}};
            auto receipt = proof(request, skillRoot);
            auto sources = receipt["source_hashes"].toObject();
            if (QString(variant) == "official") sources.remove("references/wan3-official.md");
            if (QString(variant) == "wrapper") sources.remove("references/wan3-execution.md");
            if (QString(variant) == "role") receipt["role"] = "direction_review";
            if (QString(variant) == "wan_hash") receipt["wan_skill_hash"] = QString(64, 'c');
            receipt["source_hashes"] = sources;
            receipt["rules_basis"] = digest(sources);
            const Object response{{"model_rule_proof", receipt}, {"rules", Object{{"sha256", receipt["rules_basis"]}}}};
            bool rejected = false;
            try { ProtectedDirector::applyProof(job, response, store.get(pid), job["id"].toString(), "main"); }
            catch (const Failure &) { rejected = true; }
            need(rejected && !ProtectedDirector::rulesReady(job, ModelSelection::state(store.get(pid))), "不完整或其他角色凭据授予了设计权限");
        }
    });
    test("服务费用按会话角色回合区分且同一真实回执更新原记录", [&] {
        Object job;
        const Object main{{"run_id", "main"}, {"role", "main"}, {"seq", 0}, {"usage", Object{{"prompt_tokens", 10}}},
            {"billing", Object{{"ledger_ref", "main-ledger"}, {"status", "reserved"}}}};
        const Object review{{"run_id", "review"}, {"role", "direction_review"}, {"seq", 0}, {"usage", Object{{"prompt_tokens", 20}}},
            {"billing", Object{{"ledger_ref", "review-ledger"}, {"status", "charged"}}}};
        ProtectedDirector::mergeUsage(job, Array{main, review});
        auto updated = main; updated["billing"] = Object{{"ledger_ref", "main-ledger"}, {"status", "charged"}, {"released_credits", 2}};
        ProtectedDirector::mergeUsage(job, Array{updated});
        need(job["service_usage"].toArray().size() == 2 && !job["service_usage"].toArray().first().toObject()["billing"].toObject().contains("refunded_credits"),
             "同seq跨会话费用被合并或把解除预留记成退款");
    });
    test("服务排队仅轮询原审查请求且保持请求体一致", [&] {
        int requests = 0;
        Object first;
        const auto response = ProtectedDirector::review(store, "review-pending-fixture", "direction_review", {}, {}, [&](const Object &request) {
            if (requests++ == 0) {
                first = request;
                return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                    {"poll_path", "/api/desktop/director/turn/" + request["request_id"].toString()}};
            }
            auto original = request;
            original.remove("_http_method"); original.remove("_http_path");
            need(original == first && request["_http_method"] == "GET" &&
                request["_http_path"] == "/api/desktop/director/turn/" + first["request_id"].toString(),
                "轮询时改了回合键或输入，或仍重复POST");
            return completed(request, "{}");
        });
        need(requests == 2 && response["status"] == "completed", "排队状态未沿原回合恢复");
    });
    test("后台queued丢失唤醒时只以原完整POST补唤醒一次再GET", [&] {
        int posts = 0, gets = 0;
        Object original;
        const auto response = ProtectedDirector::review(store, "review-wake-fixture", "direction_review", {}, {}, [&](const Object &request) {
            const bool get = request["_http_method"] == "GET";
            if (get) ++gets;
            else { ++posts; if (original.isEmpty()) original = request; else need(request == original, "唤醒改变原输入或请求键"); }
            if (posts == 2 && gets == 2) return completed(request, "{}");
            Object result{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                {"poll_path", "/api/desktop/director/turn/" + request["request_id"].toString()}, {"execution_state", "queued"}};
            if (get) { result["code"] = "BACKGROUND_WAKE_PENDING"; result["resume_original_post"] = true; }
            return result;
        });
        need(response["status"] == "completed" && posts == 2 && gets == 2, "queued未自愈或重复唤醒超过一次");
    });
    test("方向审查取消后重启对象沿原keyGET恢复且拒绝跨账号和改输入", [&] {
        auto cancel = std::make_shared<std::atomic_bool>(false);
        int posts = 0, gets = 0;
        Object original;
        auto transport = [&](const Object &request) {
            if (request["_http_method"] == "GET") { ++gets; return completed(request, "{}"); }
            ++posts; original = request; cancel->store(true);
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                {"poll_path", "/api/desktop/director/turn/" + request["request_id"].toString()}};
        };
        bool cancelled = false;
        try { ProtectedDirector::review(store, "review-restart-fixture", "direction_review", {{"design", "same"}}, cancel, transport); }
        catch (const Failure &) { cancelled = true; }
        need(cancelled && posts == 1 && gets == 0, "取消后仍继续网络调用");
        Store reopened(store.root());
        const auto response = ProtectedDirector::review(reopened, "review-restart-fixture", "direction_review", {{"design", "same"}}, {}, transport);
        need(response["status"] == "completed" && posts == 1 && gets == 1, "重启后未沿原keyGET恢复");
        bool denied = false;
        try { ProtectedDirector::review(reopened, "review-restart-fixture", "direction_review", {{"design", "changed"}}, {}, transport); }
        catch (const Failure &) { denied = true; }
        need(denied && posts == 1 && gets == 1, "修改输入仍使用原请求");
        const auto session = reopened.setting("canvas-session");
        reopened.setSetting("canvas-session", {{"identity_epoch", "other"}, {"account_id", "other"}});
        denied = false;
        try { ProtectedDirector::review(reopened, "review-restart-fixture", "direction_review", {{"design", "same"}}, {}, transport); }
        catch (const Failure &) { denied = true; }
        need(denied && posts == 1 && gets == 1, "其他账号查询了原方向审查");
        reopened.setSetting("canvas-session", session);
    });
    test("方向进度拒绝异源查询路径且不会向它发请求", [&] {
        int calls = 0; bool denied = false;
        try { ProtectedDirector::review(store, "review-path-fixture", "direction_review", {}, {}, [&](const Object &request) {
            ++calls;
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"},
                {"poll_path", "https://review-fixture.invalid/api/desktop/director/turn/other"}};
        }); } catch (const Failure &) { denied = true; }
        need(denied && calls == 1, "非法进度路径仍触发网络请求");
    });
    const auto previousDirectorConfig = store.setting("native-llm");
    store.setSetting("native-llm", {{"provider", "managed"}});
    test("受保护worker未知回合经正常恢复入口沿原会话成功完成", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "查看已有导演设计"}});
        job["director_provider"] = "managed"; store.putJob(job);
        const auto id = job["id"].toString();
        Object original;
        engine.protectedTransport_ = [&](const Object &request) {
            original = request;
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "unknown"}};
        };
        engine.execute(id, std::make_shared<std::atomic_bool>(false));
        need(store.job(id)["status"] == "unknown", "worker错误地把未知回合记成确定失败");
        engine.resume(id);
        need(store.job(id)["status"] == "queued", "正常恢复入口没有重新排队原会话");
        engine.protectedTransport_ = [&](const Object &request) {
            need(request == original, "worker恢复时改变了服务请求");
            return completed(request, "原回合已恢复。");
        };
        engine.execute(id, std::make_shared<std::atomic_bool>(false));
        need(store.job(id)["status"] == "succeeded", "worker恢复未成功保存原会话结果");
    });
    test("普通版停止后保留原回合并经正常恢复入口继续", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "核对已存项目"}});
        job["director_provider"] = "managed"; store.putJob(job);
        const auto id = job["id"].toString();
        const auto cancelled = std::make_shared<std::atomic_bool>(false);
        engine.active_[id] = cancelled;
        Object original;
        engine.protectedTransport_ = [&](const Object &request) {
            original = request;
            engine.cancel(id);
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "pending"}};
        };
        engine.execute(id, cancelled);
        engine.active_.remove(id);
        need(store.job(id)["status"] == "cancelled" && !store.job(id)["protected_pending_request"].toObject().isEmpty(),
             "停止时丢失了原服务会话");
        engine.resume(id);
        engine.protectedTransport_ = [&](const Object &request) { need(request == original, "停止后恢复创建了新请求"); return completed(request, "原会话继续完成。"); };
        engine.execute(id, std::make_shared<std::atomic_bool>(false));
        need(store.job(id)["status"] == "succeeded", "停止后的原会话未完成");
    });
    test("普通版独立设计审查使用独立服务角色并保存逐项证据", [&] {
        project = store.get(pid);
        project = store.save(pid, project["revision"].toInt(), {{"shots", Array{Object{{"id", "S1"}, {"title", "抬眼"}, {"duration", 4},
            {"asset_ids", Array{}}, {"intent", "注意力变化"}, {"action", "敲门后抬眼"}, {"camera", "近景"}, {"sound", "敲门与环境底"}, {"continuity", "保持听到敲门前的注意力"}, {"geometry_prompt", "入点人物头部朝向桌面，手仍在原动作"}}}}}, "隔离设计");
        engine.protectedTransport_ = [&](const Object &request) {
            need(request["role"] == "direction_review" && !request.contains("tools"), "独立审查混入主会话或工具上下文");
            const auto supplied = request["input"].toObject();
            const auto brief = supplied["design"].toObject()["trusted_review_brief"].toObject();
            need(brief["text"] == "独立检查设计" && !brief["job_id"].toString().isEmpty() &&
                supplied["current_project"].toObject().keys() == QStringList{"bible", "id", "spec"}, "真实父任务原话或最小项目请求没有绑定");
            Array entries;
            const auto required = request["input"].toObject()["required_checks"].toObject();
            for (auto it = required.begin(); it != required.end(); ++it) entries.append(Object{{"check_id", it.key()}, {"status", "passed"},
                {"observed", "先听见敲门后抬眼"}, {"evidence", "S1动作和声音的先后明确"}, {"repair", ""}});
            auto response = completed(request, QString::fromUtf8(json(Object{{"checks", entries}, {"evidence", "S1共同时间明确"}})));
            response["usage"] = Object{{"prompt_tokens", 20}, {"completion_tokens", 10}};
            response["billing"] = Object{{"ledger_ref", "fixture-review"}, {"status", "charged"}, {"charged_credits", 3}};
            return response;
        };
        auto reviewJob = store.enqueue(pid, "agent", {{"text", "独立检查设计"}});
        reviewJob["director_provider"] = "managed"; store.putJob(reviewJob);
        const auto result = engine.callTool(store, pid, "inspect_direction", {{"shot_ids", Array{"S1"}}}, reviewJob);
        need(result["status"] == "passed" && !result["checks"].toArray().isEmpty(), "独立设计审查未保存具体检查结果");
        need(reviewJob["service_usage"].toArray().first().toObject()["role"] == "direction_review", "独立设计审查费用未附回原生任务");
        need(result["trusted_review_brief"].toObject()["job_id"] == reviewJob["id"] && result["review_context_basis"].toString().size() == 64 &&
            !result["source_receipts"].toArray().isEmpty(), "审查范围或原始来源未持久绑定");
        const auto key = result["source_receipts"].toArray().first().toObject()["key"].toString();
        const auto raw = store.setting(key);
        need(raw["request"].toObject()["role"] == "direction_review" && !raw["raw_response_base64"].toString().isEmpty(), "解析前没有加密保存真实回执");
        auto forged = reviewJob; auto payload = forged["payload"].toObject(); payload["text"] = "伪造用户许可"; forged["payload"] = payload;
        bool denied = false;
        try { engine.callTool(store, pid, "inspect_direction", {}, forged); } catch (const Failure &) { denied = true; }
        need(denied, "从可改参数伪造了真实用户审查范围");
    });
    test("普通版独立图片审查发送实际像素和原文件哈希且隔离作者设计", [&] {
        QImage image(80, 40, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) image.setPixelColor(x, y, x < 40 ? Qt::red : Qt::blue);
        const auto file = temporary.path() + "/actual-pixels.png";
        need(image.save(file), "实际图片夹具无法写入");
        const auto medium = store.ingest(pid, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 80}, {"height", 40}});
        Object job;
        bool pixelsSeen = false;
        engine.protectedTransport_ = [&](const Object &request) {
            const auto input = request["input"].toObject();
            need(request["role"] == "storyboard_review" && !input["current_project"].toObject().contains("shots"), "图片观察混入作者镜头设计");
            need(input["image_sources"].toArray().first().toObject()["sha256"] == medium["sha256"], "图片原文件哈希没有绑定请求");
            const auto url = input["content"].toArray().last().toObject()["image_url"].toObject()["url"].toString();
            const auto decoded = QImage::fromData(QByteArray::fromBase64(url.mid(url.indexOf(',') + 1).toLatin1()));
            pixelsSeen = decoded.size() == image.size() && decoded.pixelColor(10, 10).red() > 200 && decoded.pixelColor(70, 10).blue() > 200;
            auto response = completed(request, "可见左侧红色、右侧蓝色");
            response["usage"] = Object{{"prompt_tokens", 30}, {"completion_tokens", 10}};
            response["billing"] = Object{{"ledger_ref", "fixture-image"}, {"status", "charged"}, {"charged_credits", 4}};
            return response;
        };
        const auto result = engine.inspectImage(store, pid, {{"media_id", medium["id"]}, {"criteria", "描述实际色块位置"}}, job, {});
        need(pixelsSeen && result["actual_image_input"].toBool(), "图片审查仅发送了元数据");
        need(job["service_usage"].toArray().first().toObject()["role"] == "storyboard_review", "独立图像审查费用没有保存");
    });
    store.setSetting("native-llm", previousDirectorConfig);
    test("换账号阻止原导演回合且原账号显式恢复仍使用原键", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "沿原会话核对"}});
        Object original;
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls; original = request;
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "unknown"}};
        };
        try { engine.runProtectedAgent(store, job, {}, [](const QString &) {}); } catch (const ServiceFailure &) {}
        job["status"] = "unknown"; store.putJob(job);
        store.setSetting("canvas-session", {{"identity_epoch", "other-login"}, {"account_id", "other-owner"}});
        bool runDenied = false, resumeDenied = false;
        try { engine.runProtectedAgent(store, job, {}, [](const QString &) {}); } catch (const ServiceFailure &failure) { runDenied = failure.status == 409; }
        try { engine.resume(job["id"].toString()); } catch (const Failure &) { resumeDenied = true; }
        need(runDenied && resumeDenied && calls == 1 && job["protected_pending_request"].toObject() == original, "换账号仍执行或改变原请求");
        store.setSetting("canvas-session", {{"identity_epoch", "owner-relogin"}, {"account_id", "director-owner"}});
        engine.resume(job["id"].toString());
        job = store.job(job["id"].toString());
        engine.protectedTransport_ = [&](const Object &request) { ++calls; need(request == original, "原账号恢复改变请求键或正文"); return completed(request, "原任务已恢复"); };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(calls == 2 && job["protected_identity_epoch"] == "owner-relogin", "原账号显式恢复仍被错误锁死");
        store.setSetting("canvas-session", {{"identity_epoch", "director-fixture"}, {"account_id", "director-owner"}});
    });
    test("独立审查跨回合账号变化禁止继续付费和复用原run", [&] {
        int calls = 0;
        bool denied = false;
        try { ProtectedDirector::review(store, "review-identity-fixture", "direction_review", {}, {}, [&](const Object &request) {
            ++calls;
            store.setSetting("canvas-session", {{"identity_epoch", "changed-review"}, {"account_id", "other-owner"}});
            auto response = completed(request, "{}"); response["continue_required"] = true; return response;
        }); } catch (const ServiceFailure &failure) { denied = failure.status == 409; }
        need(denied && calls == 1, "账号变化后继续请求独立审查");
        denied = false;
        try { ProtectedDirector::review(store, "review-identity-fixture", "direction_review", {}, {}, [&](const Object &request) { ++calls; return completed(request, "{}"); }); }
        catch (const ServiceFailure &failure) { denied = failure.status == 409; }
        need(denied && calls == 1, "另一账号复用了旧审查run");
        store.setSetting("canvas-session", {{"identity_epoch", "director-fixture"}, {"account_id", "director-owner"}});
    });
    test("已知模型JSON失败保留HTTP与业务状态及原回合真实用量", [&] {
        const Object request{{"run_id", "original-run"}, {"request_id", "original-run-8"}, {"seq", 8}, {"role", "main"}};
        ProtectedDirector::Response response; response.status = 503;
        response.body = json(Object{{"status", "unverified"}, {"error_status", 502}, {"error", "模型工具参数不完整"}, {"expected_seq", 8},
            {"usage", Object{{"prompt_tokens", 147513}, {"completion_tokens", 951}}},
            {"billing", Object{{"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"ledger_ref", "original-ledger-8"},
                {"usage_cost_micros", 12455}, {"actual_charge_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}}}});
        bool failed = false;
        try { ProtectedDirector::turnResponse(request, response); }
        catch (const ServiceFailure &error) {
            const auto diagnostic = error.diagnostic;
            need(error.status == 503 && !error.uncertain && diagnostic["status"] == "unverified" && diagnostic["error_status"] == 502 &&
                diagnostic["expected_seq"] == 8 && diagnostic["request_id"] == request["request_id"] &&
                diagnostic["service_usage"].toArray().first().toObject()["seq"] == 8 &&
                diagnostic["service_usage"].toArray().first().toObject()["billing"].toObject()["usage_cost_micros"] == 12455,
                "确定性失败被当未知或丢失已计量用量");
            failed = true;
        }
        need(failed, "已知失败被接受为完成");
        response.body = json(Object{{"error", "服务暂时未返回结果"}});
        failed = false;
        try { ProtectedDirector::turnResponse(request, response); }
        catch (const ServiceFailure &error) { failed = error.uncertain && error.diagnostic["http_status"] == 503; }
        need(failed, "没有业务终态的HTTP失败被擅自判定为确定失败");
    });
    test("上下文HTTP413准确说明服务范围并保留原请求恢复且不误报账号", [&] {
        const Object request{{"run_id", "range-original"}, {"request_id", "range-original-29"}, {"seq", 29}, {"role", "main"}};
        for (const int status : {413, 503}) {
            ProtectedDirector::Response response; response.status = status;
            response.body = json(Object{{"status", "unverified"}, {"error_status", 413}, {"error", "导演上下文已达当前范围，请按场次继续"}, {"expected_seq", 29}});
            bool rejected = false;
            try { ProtectedDirector::turnResponse(request, response); }
            catch (const ServiceFailure &failure) {
                const auto message = QString::fromUtf8(failure.what());
                need(!failure.uncertain && message.contains("HTTP 413") && message.contains("导演上下文已达当前范围") &&
                    message.contains("原会话与请求已保留") && !message.contains("账号权限") &&
                    failure.diagnostic["request_id"] == request["request_id"] && failure.diagnostic["seq"] == 29 &&
                    failure.diagnostic["expected_seq"] == 29 && failure.diagnostic["error_status"] == 413,
                    "413被误报账号问题或丢失原请求依据");
                rejected = true;
            }
            need(rejected, "上下文超限被接受为完成");
        }
    });
    test("原JSON失败升级回执沿同run进入下一seq且原计量账单只保留一次", [&] {
        auto job = store.enqueue(pid, "agent", {{"text", "原授权消息"}});
        const auto runId = job["id"].toString();
        const Object original{{"run_id", runId}, {"request_id", runId + "-8"}, {"seq", 8}, {"role", "main"},
            {"input", Object{{"current_project", store.get(pid)}}}, {"tool_results", Array{}}};
        const Object billing{{"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"ledger_ref", "repair-original-ledger"},
            {"usage_cost_micros", 12455}, {"actual_charge_micros", QJsonValue()}};
        job["protected_seq"] = 8; job["protected_pending_request"] = original;
        job["protected_identity_epoch"] = "director-fixture"; job["protected_account_id"] = "director-owner";
        job["service_usage"] = Array{Object{{"run_id", runId}, {"seq", 8}, {"role", "main"}, {"billing", billing}}};
        int originalCalls = 0, nextCalls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            need(request["run_id"] == runId, "纠错创建了新main run");
            if (request["seq"] == 8) {
                ++originalCalls; need(request == original, "纠错重放改变原请求体");
                auto response = completed(request, {}); response["continue_required"] = true; response["finish_reason"] = "tool_calls";
                response["billing"] = billing; response["usage"] = Object{{"prompt_tokens", 147513}, {"completion_tokens", 951}}; return response;
            }
            ++nextCalls;
            // 主回合发送的是同项目的上下文投影：历史审查长证据被截断，身份/版本/制作内容不变。
            const auto sent = request["input"].toObject()["current_project"].toObject(), current = store.get(pid);
            need(request["seq"] == 9 && request["request_id"] == runId + "-9" &&
                 sent["id"] == current["id"] && sent["revision"] == current["revision"] &&
                 sent["source"] == current["source"] && sent["spec"] == current["spec"] &&
                 sent["shots"] == current["shots"] && sent["assets"] == current["assets"] &&
                 sent["reviews_compacted_for_context"].toObject()["count"].toInt() == current["reviews"].toArray().size(),
                 "纠错后的下一回合没有当前实际项目");
            return completed(request, "沿原会话继续完成");
        };
        engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(originalCalls == 1 && nextCalls == 1 && job["service_usage"].toArray().size() == 1 &&
            job["service_usage"].toArray().first().toObject()["billing"].toObject()["usage_cost_micros"] == 12455,
             "纠错重复原计量账单或没有进入下一回合");
    });
    {
        QTemporaryDir directory; Store waiting(directory.path()); const auto project = waiting.create("原生任务等待隔离");
        const auto projectId = project["id"].toString(); Engine executor(waiting.root(), appRoot, skillRoot); executor.timer_.stop();
        Object job;
        auto target = waiting.enqueue(projectId, "generation", {{"plan", Object{{"purpose", "asset"}}}});
        target["submitted"] = true; target["external_id"] = "original-task"; waiting.putJob(target);
        auto wait = [&](const Object &args, const Cancel &cancel = Cancel{}) { return executor.callTool(waiting, projectId, "wait_for_jobs", args, job, cancel); };
        test("本地等待已完成或未知任务立即返回且不重新提交原任务", [&] {
            const auto count = waiting.jobs(projectId).size();
            for (const auto &status : {"succeeded", "failed", "cancelled", "unknown"}) {
                target["status"] = status; waiting.putJob(target); const auto before = waiting.job(target["id"].toString());
                const auto result = wait({{"job_ids", Array{target["id"], target["id"]}}});
                need(!result["timed_out"].toBool() && result["jobs"].toArray().size() == 1 && result["jobs"].toArray().first().toObject()["status"] == status &&
                    waiting.job(target["id"].toString()) == before && waiting.jobs(projectId).size() == count, "等待创建提交或改变终态");
            }
        });
        test("本地等待在任务完成时返回并保持界面事件可处理", [&] {
            target["status"] = "running"; waiting.putJob(target); bool eventHandled = false;
            QTimer::singleShot(25, &executor, [&] { auto done = waiting.job(target["id"].toString()); done["status"] = "succeeded"; waiting.putJob(done); eventHandled = true; });
            const auto result = wait({{"job_ids", Array{target["id"]}}, {"timeout_seconds", 1}});
            need(eventHandled && !result["timed_out"].toBool() && result["jobs"].toArray().first().toObject()["status"] == "succeeded", "等待阻塞事件或未返回真实完成状态");
        });
        test("本地等待超时与取消保留实际执行中任务和原受理编号", [&] {
            target["status"] = "running"; waiting.putJob(target); const auto before = waiting.job(target["id"].toString());
            const auto result = wait({{"job_ids", Array{target["id"]}}, {"timeout_seconds", 1}});
            need(result["timed_out"].toBool() && result["jobs"].toArray().first().toObject()["status"] == "running" && waiting.job(target["id"].toString()) == before,
                 "超时错误改变了实际任务");
            const auto cancelled = std::make_shared<std::atomic_bool>(false);
            QTimer::singleShot(25, &executor, [cancelled] { cancelled->store(true); }); bool stopped = false;
            try { wait({{"job_ids", Array{target["id"]}}, {"timeout_seconds", 1}}, cancelled); }
            catch (const Failure &error) { stopped = QString::fromUtf8(error.what()).contains("等待已停止"); }
            need(stopped && waiting.job(target["id"].toString()) == before && before["external_id"] == "original-task", "取消本地等待取消了远端原任务或丢失编号");
        });
        test("本地等待拒绝跨项目导演自身任务及无效时限", [&] {
            const auto other = waiting.create("其他项目"); const auto foreign = waiting.enqueue(other["id"].toString(), "generation", {});
            const auto agent = waiting.enqueue(projectId, "agent", {{"text", "当前导演"}}); const auto before = waiting.jobs().size();
            const QList<Object> invalid{{{"job_ids", Array{foreign["id"]}}}, {{"job_ids", Array{agent["id"]}}},
                {{"job_ids", Array{target["id"]}}, {"timeout_seconds", 0}}, {{"job_ids", Array{target["id"]}}, {"timeout_seconds", 61}},
                {{"job_ids", Array{target["id"]}}, {"timeout_seconds", 1.5}}, {{"job_ids", Array{}}}};
            for (const auto &args : invalid) { bool rejected = false; try { wait(args); } catch (const Failure &) { rejected = true; } need(rejected, "等待接受不正确范围"); }
            need(waiting.jobs().size() == before, "等待验证创建了任务");
        });
    }
    test("条件停止与否定暂停保留完整制作需求且纯控制仍走本地", [&] {
        for (const auto &text : {"继续补齐导演设计，完成后停止", "制作并导出成片后停止", "不要停止，继续生成资产", "不要暂停", "先只做设计，不要生成"})
            need(!ProductionTask::pauses(text), QString("误吞完整需求 · ") + text);
        for (const auto &text : {"暂停", "立即停止生成", "暂停，先不要生成", "先停一下", "等我说"})
            need(ProductionTask::pauses(text), QString("即时暂停未保留 · ") + text);
        need(ProductionTask::asksStatus("已经在生成资产了吗？") && !ProductionTask::asksStatus("进度到哪了，请继续补齐并导出"), "混合需求被当纯状态查询");
        need(ProductionTask::kindForText("补齐分镜和资产，制作并导出成片") == "delivery", "混合目标丢失交付阶段");
    });
    test("跳过分镜图不暂停制作且保留角色资产授权及其它限制", [&] {
        const QString generateAssets = "先生成角色资产，不要生成分镜图";
        need(!ProductionTask::pauses("不要生成分镜图") &&
             !ProductionTask::authorizes("只做文字分镜，不要生成分镜图") &&
             !ProductionTask::authorizes("不用生成分镜图") &&
             !ProductionTask::pauses(generateAssets) &&
             ProductionTask::authorizes(generateAssets) &&
             ProductionTask::kindForText(generateAssets) == "asset" &&
             !ProductionTask::authorizes("先生成角色资产，不要生成分镜图和角色图") &&
             ProductionTask::pauses("暂停，不要生成分镜图"), "分镜图范围误改为全局暂停或扩大制作授权");
    });
    test("设计原生缺项自动续行保存读回且不新增生成或采用", [&] {
        QTemporaryDir directory; Store data(directory.path());
        auto project = data.create("本机契约修复隔离"); const auto projectId = project["id"].toString();
        project = ModelSelection::choose(data, projectId, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        data.setSetting("canvas-session", {{"identity_epoch", "contract-loop"}, {"account_id", "contract-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "继续补齐导演设计，完成后停止", "Claude", {});
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            const int seq = calls++; const auto input = request["input"].toObject();
            Object response;
            if (seq == 0) {
                const Object shot{{"id", "S1"}, {"duration", 3}, {"action", "风吹过废墟"}, {"camera", "固定全景"},
                    {"geometry_prompt", "空无一人的废墟入点"}, {"sound", "风声"}, {"continuity", "空镜接续"}, {"asset_ids", Array{}}};
                response = completed(request, {}, Array{call("incomplete-design", "save_direction", {{"revision", input["current_project"].toObject()["revision"]},
                    {"patch", Object{{"shots", Array{shot}}}}, {"note", "保留待补齐设计"}})});
            } else if (seq == 1) {
                need(!input["native_contract_guard"].toObject()["native_contract_issues"].toArray().isEmpty(), "真实保存缺项未送下一轮");
                response = completed(request, "设计已经完成。");
            } else if (seq == 2) {
                need(input["native_completion_guard"].toObject()["tool"] == "native_direction_contract", "文字假完成未按原生契约续行");
                response = completed(request, {}, Array{call("repair-design", "save_direction", {{"revision", input["current_project"].toObject()["revision"]},
                    {"merge_arrays", true}, {"patch", Object{{"shots", Array{Object{{"id", "S1"}, {"intent", "以环境建立叙事空间"}}}}}}, {"note", "补齐原生字段"}})});
            } else {
                need(seq == 3 && !input.contains("native_contract_guard"), "正确修复仍死循环");
                const auto outputs = request.value("tool_results").toArray();
                need(!outputs.isEmpty(), "字段修复没有工具回执");
                const auto receipt = outputs.first().toObject().value("content").toObject();
                need(receipt["native_readback"].toObject()["matches_saved_revision"].toBool(), "未真实读回正式版本");
                response = completed(request, "导演设计已保存并读回；未生成、未采用、未导出。");
            }
            const auto receipt = proof(request, skillRoot); response["model_rule_proof"] = receipt;
            response["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return response;
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        const auto savedShots = data.get(projectId).value("shots").toArray();
        need(calls == 4 && !savedShots.isEmpty() && savedShots.first().toObject()["intent"] == "以环境建立叙事空间", "未完成授权内修复");
        for (const auto &value : data.jobs(projectId)) need(value.toObject()["kind"] != "generation", "设计修复新增媒体费用");
        need(result["summary"].toString().contains("未采用"), "假称采用");
        need(result["completion_state"] == "design_saved" && result["completion_scope"] == "design_persistence_only", "完整设计真实保存读回仍被误标未完成或媒体就绪");
        const auto guard = ProductionTask::guard(data, current);
        need(!guard["instruction"].toString().contains("批量入队") && guard["task_kind"] == "design", "设计门禁误命令资产制作");
    });
    for (const auto &mode : {QString("draft"), QString("stalled"), QString("cancelled")}) test("原生契约续行保留草稿范围取消与有界无进展 · " + mode, [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "bounded-contract"}, {"account_id", "contract-owner"}});
        const auto projectId = data.create("范围与取消隔离")["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, mode == "draft" ? "开始保存部分导演设计草稿" : "继续补齐完整导演设计", "Claude", {});
        current["native_direction_contract"] = Object{{"revision", 1}, {"readback_required", false}, {"production_ready", false},
            {"native_contract_issues", Array{Object{{"shot_id", "S1"}, {"fields", Array{"intent"}}}}},
            {"next_actions", Array{Object{{"tool", "save_direction"}, {"shot_id", "S1"}}}}};
        const auto signal = std::make_shared<std::atomic_bool>(false); int calls = 0; bool stopped = false;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            need((mode == "draft") == !request["input"].toObject().contains("native_contract_guard"), "草稿范围被强制补全或完整目标丢失门禁");
            if (mode == "cancelled") signal->store(true);
            return completed(request, "暂存内容保留。");
        };
        try { executor.runProtectedAgent(data, current, signal, [](const QString &) {}); }
        catch (const Failure &) { stopped = true; }
        need(mode == "draft" ? !stopped && calls == 1 : stopped && calls == (mode == "stalled" ? 3 : 1), "取消未停止或无进展无限续行");
        if (mode == "stalled") need(current["result"].toObject()["completion_state"] == "partial", "无进展误报完成");
        if (mode == "cancelled") need(!current["protected_pending_request"].toObject().isEmpty(), "取消丢失原请求");
        need(data.jobs(projectId).size() == 1, "技术门禁创建收费制作任务");
    });
    test("失败取消不覆盖目标且未知受理只查原任务", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "dispatch-evidence"}, {"account_id", "task-owner"}});
        auto project = data.create("排产非产出隔离"); const auto projectId = project["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "开始生成资产", "Claude", {});
        project = data.save(projectId, project["revision"].toInt(), {{"assets", Array{Object{{"id", "A"}, {"kind", "prop"}, {"title", "方块"}, {"description", "合成方块"}, {"versions", Array{}}, {"adopted", ""}}}}}, "定义夹具");
        auto child = data.enqueue(projectId, "generation", {{"plan", Object{{"target_id", "A"}, {"purpose", "asset"}}}});
        child["origin_agent_job"] = current["id"]; child["external_id"] = "original-request"; child["submitted"] = true;
        for (const auto &status : {"failed", "cancelled", "unknown", "running"}) {
            child["status"] = status; data.putJob(child);
            const auto state = ProductionTask::state(data, current);
            need(state["complete"].toBool() == (QString(status) == "running"), "排产完成错误覆盖失败取消或未知任务");
            if (QString(status) == "unknown") {
                const auto guard = ProductionTask::guard(data, current);
                const auto nextActions = guard.value("next_actions").toArray();
                need(state["remaining_asset_ids"].toArray().isEmpty() && guard["recovery_job_ids"].toArray() == Array{child["id"]} &&
                    !nextActions.isEmpty() && nextActions.first().toObject()["tool"] == "list_jobs", "未知任务被要求重新入队");
            } else if (QString(status) != "running") need(state["remaining_count"] == 1, "失败目标不再待处理");
            need(state["completion_scope"] == "dispatch_only" && state["candidate_count"] == 0, "受理被说成产出");
        }
    });
    test("本地执行网关提交供应商受理与候选产出分别计数", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "acceptance-scope"}, {"account_id", "task-owner"}});
        const auto projectId = data.create("受理证据分层隔离")["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto current = executor.startAgent(projectId, "开始生成资产", "Claude", {});
        auto child = data.enqueue(projectId, "generation", {{"plan", Object{{"target_id", "A"}, {"purpose", "asset"}}}});
        child["origin_agent_job"] = current["id"]; child["status"] = "running"; child["submitted"] = true;
        auto expectCounts = [&](int recorded, int supplier, int candidates, const QString &reason) {
            data.putJob(child);
            const auto state = ProductionTask::state(data, current);
            need(state["accepted_count"].toInt() == recorded && state["supplier_accepted_count"].toInt() == supplier &&
                state["candidate_count"].toInt() == candidates, reason);
            need(state["acceptance_scope"] == "recorded_submission_not_media_or_adoption", "受理证据范围丢失");
        };
        expectCounts(0, 0, 0, "本地前置审查running/submitted被误报供应商受理");
        child["protected_media_request_id"] = "original-request";
        child["protected_media_request"] = Object{{"request_id", "original-request"}};
        child["external_id"] = "original-request";
        expectCounts(0, 0, 0, "managed原请求号被误作真实提交或供应商回执");
        child["protected_media_receipt"] = Object{{"job", Object{{"id", "gateway-job"}, {"state", "error"}, {"error", "前置输入拒绝"}}}};
        expectCounts(1, 0, 0, "网关error提交回执被误报供应商受理或产出");
        child["protected_media_receipt"] = Object{{"job", Object{{"id", "gateway-job"}, {"remote_id", "supplier-job"}, {"state", "running"}}}};
        expectCounts(1, 1, 0, "真实remote_id未计供应商受理或被误报已有候选");
        child["protected_media_receipt"] = Object{{"job", Object{{"id", "gateway-job"}, {"state", "completed"}}}};
        child["result"] = Object{{"media", Array{Object{{"id", "synthetic-output"}}}}};
        expectCounts(1, 1, 1, "真实完成媒体回执未分开统计候选");
    });
    for (const auto &mode : {QString("draft"), QString("delivery")}) test("设计保存元数据不冒充整片完成 · " + mode, [&] {
        QTemporaryDir directory; Store data(directory.path());
        auto project = data.create("设计保存元数据隔离"); const auto projectId = project["id"].toString();
        project = ModelSelection::choose(data, projectId, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        data.setSetting("canvas-session", {{"identity_epoch", "metadata-scope"}, {"account_id", "task-owner"}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, mode == "draft" ? "开始保存部分导演设计草稿" : "继续补齐导演设计并制作导出成片", "Claude", {});
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            const int turn = calls++;
            need(turn < (mode == "draft" ? 2 : 3), "设计/交付元数据无进展超过有界循环");
            auto response = turn == 0 ? completed(request, {}, Array{call("metadata-save", "save_direction",
                {{"revision", request.value("input").toObject().value("current_project").toObject().value("revision")},
                 {"patch", Object{{"bible", Object{{"visual", "已有设计的本地保存夹具"}}}}}, {"note", "仅验证设计保存元数据"}})})
                : completed(request, "设计内容已保存并读回，未生成或导出。");
            const auto receipt = proof(request, skillRoot); response["model_rule_proof"] = receipt;
            response["rules"] = Object{{"sha256", receipt["rules_basis"]}}; return response;
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        need(calls == (mode == "draft" ? 2 : 3) && result["completion_state"] == (mode == "draft" ? "saved_draft" : "partial"), "草稿或交付任务被误报完整设计/整片完成");
        need(data.jobs(projectId).size() == 1, "元数据修复新增收费任务");
    });
    // These are local protocol fixtures, not encoded-media or artistic-QA evidence.
    for (const auto &variant : {"valid", "tool_chain", "foreign_project", "foreign_kind", "final_export", "missing_job",
            "stale_timeline", "stale_spec", "stale_context", "missing_video", "empty_package", "directory_traversal",
            "directory_backslash", "directory_absolute", "video_traversal", "package_traversal", "no_action",
            "unknown", "failed", "cancelled", "queued", "running", "wait_complete", "cancel_wait"})
        test("交付闭环只认本轮真实审看版原任务与文件 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "delivery-fixture"}, {"account_id", "delivery-owner"}});
        auto project = data.create("免费交付协议夹具"); const auto projectId = project.value("id").toString();
        writeBytes(directory.path() + "/fixture.mp4", "synthetic-local-video-fixture-not-encoded");
        const auto medium = data.ingest(projectId, directory.path() + "/fixture.mp4",
            {{"kind", "video"}, {"video", true}, {"audio", false}, {"duration", 1}});
        project = data.save(projectId, project.value("revision").toInt(), {{"timeline", Array{Object{
            {"id", "C1"}, {"track", "video"}, {"media_id", medium.value("id")}, {"start", 0}, {"in", 0}, {"out", 1}}}}}, "本地合成片源");
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "继续制作并导出审看版，不要每阶段停下询问", "Claude", {});
        auto snapshot = project;
        if (mode == "stale_timeline") snapshot["timeline"] = Array{};
        if (mode == "stale_spec") { auto spec = snapshot.value("spec").toObject(); spec["fps"] = 25; snapshot["spec"] = spec; }
        if (mode == "stale_context") snapshot["source"] = "旧叙事上下文";
        const auto exportProject = mode == "foreign_project" ? data.create("外部项目").value("id").toString() : projectId;
        Object original;
        const Object receipt{{"directory", "fixture-export"}, {"video", "review.mp4"}, {"package", "delivery.zip"},
            {"report", Object{{"decoded", true}, {"artistic_acceptance", "unverified"}}}};
        if (mode != "missing_video") writeBytes(data.root() + "/exports/fixture-export/review.mp4", "synthetic-review-output");
        writeBytes(data.root() + "/exports/fixture-export/delivery.zip", mode == "empty_package" ? QByteArray{} : QByteArray("synthetic-package-output"));
        if (mode != "tool_chain") {
            original = data.enqueue(exportProject, mode == "foreign_kind" ? "generation" : "export",
                {{"snapshot", snapshot}, {"final", mode == "final_export"}});
            const bool pending = QStringList{"queued", "running", "wait_complete", "cancel_wait"}.contains(mode);
            original["status"] = pending ? (mode == "queued" ? "queued" : "running") :
                QStringList{"unknown", "failed", "cancelled"}.contains(mode) ? mode : QString("succeeded");
            original["result"] = receipt;
            auto result = receipt;
            if (mode == "directory_traversal") result["directory"] = "../fixture-export";
            if (mode == "directory_backslash") result["directory"] = "fixture-export\\child";
            if (mode == "directory_absolute") result["directory"] = directory.path();
            if (mode == "video_traversal") result["video"] = "../review.mp4";
            if (mode == "package_traversal") result["package"] = "../delivery.zip";
            original["result"] = result;
            original["error"] = "原任务失败原因夹具，不能重投抹去";
            data.putJob(original);
            if (mode != "no_action") current["actions"] = Array{Object{{"tool", "export_review"}, {"status", "executed"},
                {"job_id", mode == "missing_job" ? QJsonValue("missing-export-id") : original.value("id")}}};
        }
        const auto originalBefore = original; const auto before = data.jobs().size();
        const auto signal = std::make_shared<std::atomic_bool>(false);
        QElapsedTimer elapsed;
        qint64 firstCallMs = -1;
        int calls = 0; Array observed;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; need(calls <= 4, "交付无进展超过有界轮次");
            if (calls == 1) firstCallMs = elapsed.elapsed();
            const auto delivery = request.value("input").toObject().value("delivery_completion").toObject();
            if (!delivery.isEmpty()) observed.append(delivery);
            if (mode == "tool_chain" && calls == 2) return completed(request, {}, Array{call("real-local-export", "export_review", {})});
            if (mode == "tool_chain" && calls == 3) {
                const auto outputs = request.value("tool_results").toArray(); need(!outputs.isEmpty(), "原生导出未留下回执");
                original = data.job(outputs.first().toObject().value("content").toObject().value("id").toString());
                need(original.value("kind") == "export" && original.value("payload").toObject().value("final") == false,
                    "未通过正常export_review创建本地审看任务");
                original["status"] = "succeeded"; original["result"] = receipt; data.putJob(original);
            }
            return completed(request, "已完成制作并导出，最终通过。"); // Deliberately false model claim.
        };
        if (mode == "wait_complete") QTimer::singleShot(25, &executor, [&] {
            auto done = data.job(original.value("id").toString()); done["status"] = "succeeded"; data.putJob(done);
        });
        if (mode == "cancel_wait") QTimer::singleShot(25, &executor, [signal] { signal->store(true); });
        elapsed.start(); bool cancelled = false; Object result;
        try { result = executor.runProtectedAgent(data, current, signal, [](const QString &) {}); }
        catch (const Failure &) { cancelled = true; }
        const auto resultMs = elapsed.elapsed();
        const bool success = mode == "valid" || mode == "tool_chain" || mode == "wait_complete";
        need(cancelled == (mode == "cancel_wait"), "交付取消或负向回执产生意外异常");
        if (!cancelled) need(result.value("completion_state") == (success ? "draft_exported" : "partial"),
            "模型文字替代真实导出回执或有效本地导出未完成：" + QString::fromUtf8(json(result)));
        if (success) need(result.value("artistic_acceptance") == "unverified" && result.value("completion_scope") == "review_export_only" &&
            !result.value("summary").toString().contains("最终通过"), "审看版冒充最终QC通过");
        need(data.jobs().size() == before + (mode == "tool_chain" ? 1 : 0), "交付守卫盲重投原任务");
        if (mode != "tool_chain" && mode != "wait_complete") need(data.job(original.value("id").toString()) == originalBefore, "交付核对改写原任务状态或失败原因");
        if (QStringList{"queued", "running", "cancel_wait", "wait_complete"}.contains(mode)) {
            const auto verifiedMs = elapsed.elapsed();
            qInfo().noquote() << "[delivery-timing]" << mode << "calls" << calls << "first_call_ms" << firstCallMs
                              << "result_ms" << resultMs << "verified_ms" << verifiedMs;
            need(calls == 1 && verifiedMs < 2200, QString("本地短等转为LLM轮询或超时 · calls=%1 first_call_ms=%2 result_ms=%3 verified_ms=%4")
                .arg(calls).arg(firstCallMs).arg(resultMs).arg(verifiedMs));
        }
        if (mode == "unknown" || mode == "failed" || mode == "cancelled") {
            need(!observed.isEmpty(), "原任务状态未入回合");
            const auto state = observed.first().toObject(); const auto next = state.value("next_actions").toArray();
            need(state.value("original_error") == originalBefore.value("error") && !next.isEmpty() &&
                next.first().toObject().value("tool") == "list_jobs" && next.first().toObject().value("job_ids").toArray() == Array{original.value("id")},
                "未知/失败未保留原任务及原因或建议重投");
        }
    });
    for (const auto &variant : {"resume", "failed", "missing_media", "later_edit", "export"})
        test("回片与导出凭原任务自动接续 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "delivery-fixture"}, {"account_id", "delivery-owner"}});
        auto project = data.create("回片接续夹具");
        const auto projectId = project.value("id").toString();
        writeBytes(directory.path() + "/fixture.mp4", "synthetic-local-video-fixture-not-encoded");
        auto medium = data.ingest(projectId, directory.path() + "/fixture.mp4",
            {{"kind", "video"}, {"video", true}, {"audio", false}, {"duration", 1}});
        project = data.save(projectId, project.value("revision").toInt(), {{"timeline", Array{Object{
            {"id", "C1"}, {"track", "video"}, {"media_id", medium.value("id")}, {"start", 0}, {"in", 0}, {"out", 1}}}}}, "本地片源夹具");
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto director = executor.startAgent(projectId, "我要出片", "Claude", {});
        const auto ownerJob = director.value("id").toString();
        need(director.value("production_task").toObject().value("kind") == "delivery", "自然语言出片请求未进入交付任务");
        director["native_user_decision"] = Object{{"proposal_id", "fixture-batch"}};
        const Object plan{{"purpose", "video"}, {"video_submission_proposal", "fixture-batch"}};
        auto first = data.enqueue(projectId, "generation", {{"plan", plan}});
        auto last = data.enqueue(projectId, "generation", {{"plan", plan}});
        Object exportJob;
        if (mode == "export") {
            exportJob = data.enqueue(projectId, "export", {{"snapshot", project}, {"final", false}});
            director["actions"] = Array{Object{{"tool", "export_review"}, {"status", "executed"}, {"job_id", exportJob.value("id")}}};
        }
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            return completed(request, "原任务继续在本机队列执行。");
        };
        director["result"] = executor.runProtectedAgent(data, director, {}, [](const QString &) {});
        director["status"] = "succeeded"; data.putJob(director);
        const auto delivery = director.value("result").toObject().value("delivery_completion").toObject();
        const auto wait = delivery.value("wait_job_ids").toArray();
        need(calls == 1 && delivery.value("status") == "waiting_original_job" &&
            (mode == "export" ? wait == Array{exportJob.value("id")} :
             wait.size() == 2 && wait.contains(first.value("id")) && wait.contains(last.value("id"))),
            "回合没有留下明确的原任务等待状态");
        auto later = data.enqueue(projectId, "agent", {{"text", mode == "later_edit" ? "改用另一套导演方案" : "现在到哪了？"}});
        later["created"] = director.value("created").toDouble() + 1;
        later["status"] = "succeeded"; data.putJob(later);
        const auto jobCount = data.jobs(projectId).size();
        const auto reconcile = [&] { return executor.reconcileDeliveryAfterMedia(data, data.jobs(projectId)); };
        need(!reconcile(), "原任务未回片时错误启动导演");
        if (mode == "export") {
            writeBytes(data.root() + "/exports/fixture-export/review.mp4", "synthetic-review-output");
            writeBytes(data.root() + "/exports/fixture-export/delivery.zip", "synthetic-package-output");
            exportJob["status"] = "succeeded";
            exportJob["result"] = Object{{"directory", "fixture-export"}, {"video", "review.mp4"}, {"package", "delivery.zip"},
                {"report", Object{{"decoded", true}}}};
            data.putJob(exportJob);
            need(reconcile() && !reconcile() &&
                data.job(ownerJob).value("result").toObject().value("completion_state") == "draft_exported" &&
                data.job(ownerJob).value("status") == "succeeded", "导出后没有更新原交付状态，或重复派发了原回合");
        } else {
            first["status"] = "succeeded"; first["result"] = Object{{"media", Array{medium}}}; data.putJob(first);
            need(!reconcile(), "部分回片时错误启动了导演");
            last["status"] = mode == "failed" ? "failed" : "succeeded";
            last["result"] = Object{{"media", mode == "missing_media" ? Array{} : Array{medium}}}; data.putJob(last);
            need(reconcile() == (mode != "later_edit") && !reconcile(), "回片没有按当前请求和原任务状态只接续一次");
            auto current = data.job(ownerJob);
            if (mode == "resume") {
                need(current.value("status") == "queued" && current.value("delivery_media_resume").toObject().value("original_job_ids") == wait &&
                    current.value("result") == director.value("result"), "回片未接入原导演回合或覆盖了已留下的回复");
                bool denied = false;
                try { executor.callTool(data, projectId, "enqueue_canvas_generation", {}, current, {}); }
                catch (const Failure &error) { denied = QString::fromUtf8(error.what()).contains("已回片"); }
                need(denied, "自动剪辑续接可以重复提交付费生成");
                current["status"] = "succeeded"; data.putJob(current);
                need(!reconcile(), "同批回片已接续过，重启后仍重复派发");
            } else if (mode != "later_edit") {
                need(current.value("status") == "succeeded" &&
                    current.value("delivery_media_attention").toObject().value("job_id") == last.value("id") &&
                    current.value("delivery_media_attention").toObject().value("status") == mode,
                    "回片异常没有关联到原任务");
            }
        }
        need(calls == 1 && data.jobs(projectId).size() == jobCount, "核对回片或导出时额外调用模型或新增任务");
    });
    for (const auto &text : {"只设计导出方案，不生成", "开始只生成视频，不导出", "开始制作导出提案", "开始制作导出报价", "继续剪辑视频", "开始生成视频", "开始制作，不要导出", "能不能制作并导出审看版？", "只讨论如何制作并导出审看版"})
        test("非出片终点不触发交付续行 · " + QString(text), [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "non-delivery"}, {"account_id", "delivery-owner"}});
        const auto projectId = data.create("范围隔离").value("id").toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, text, "Claude", {});
        // Even an inherited delivery kind cannot create authorization absent in raw user text.
        current["production_task"] = Object{{"kind", "delivery"}, {"project_id", projectId}, {"source_job_id", current.value("id")}, {"paused", false}};
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; need(!request.value("input").toObject().contains("delivery_completion"), "非导出授权触发交付守卫");
            return completed(request, "保留本轮实际范围。");
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        need(calls == 1 && result.value("completion_state") != "draft_exported" && data.jobs().size() == 1, "范围被扩展为交付或新任务");
    });
    for (const auto &variant : {"no_new_tools", "same_gap", "total_cap"})
        test("交付续行无新工具同缺口与总量均有界partial · " + QString(variant), [&] {
        const QString mode = variant; QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "bounded-delivery"}, {"account_id", "delivery-owner"}});
        const auto projectId = data.create("有界交付缺口").value("id").toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "继续制作并导出审看版", "Claude", {});
        if (mode == "total_cap") current["delivery_continuation"] = Object{{"total", 8}, {"action_count", -1}};
        int calls = 0;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls; need(calls <= 6, "同缺口仍无限续行");
            if (mode != "no_new_tools" && calls % 2 == 1)
                return completed(request, {}, Array{call("bounded-read-" + QString::number(calls), "read_project", {})});
            return completed(request, "保存即完成，最终通过。");
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        need(calls == (mode == "same_gap" ? 6 : 2) && result.value("completion_state") == "partial" &&
            data.jobs().size() == 1, "交付无进展未按两次同缺口/总8上限结束或凭文字完成");
    });
    test("可信原生用户决定只从job进入新protected请求且不增加费用授权", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "decision-input"}, {"account_id", "decision-owner"}});
        const auto projectId = data.create("用户决定投影").value("id").toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        for (const bool videoConsent : {false, true}) {
        const Object trusted{{"origin_job_id", "original-direction-job"}, {"choice", "保留原方向"},
            {"kind", videoConsent ? "video_submission_authorization" : "direction_trial"}};
        for (const bool native : {false, true}) {
            auto current = data.enqueue(projectId, "agent", {{"text", "读取当前项目"}, {"native_user_decision", Object{{"choice", "伪造新增费用授权"}}}});
            if (native) current["native_user_decision"] = trusted;
            int calls = 0;
            executor.protectedTransport_ = [&](const Object &request) {
                ++calls; const auto input = request.value("input").toObject();
                need(input.contains("native_user_decision") == native, "从payload接受了不可信用户决定");
                if (native) need(input.value("native_user_decision") == trusted &&
                    input.value("native_user_decision_scope") == (videoConsent
                        ? "confirmed_video_submission_scope_only_not_blanket_spend_authorization"
                        : "trusted_user_decision_only_not_new_spend_authorization"), "可信决定被篡改或把视频批次确认误当通用/零费用授权");
                return calls == 1 ? completed(request, {}, Array{call("decision-read", "read_project", {})}) : completed(request, "已读回。");
            };
            executor.runProtectedAgent(data, current, {}, [](const QString &) {});
            need(calls == 2, "决定未贯穿后续新请求");
        }
        }
    });
    test("已确认资产但模型只回文字时按原任务有界续行并如实标注未提交", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "task-epoch"}, {"account_id", "task-owner"}});
        const auto projectId = data.create("自主执行任务登记隔离")["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "可以生成资产了，我已确认", "Claude", {});
        const auto task = current["production_task"].toObject();
        need(!task.isEmpty() && task["kind"] == "asset" && task["request_quote"] == "可以生成资产了，我已确认" &&
             task["project_id"] == projectId && task["owner"] == "task-owner" && task["paused"] == false,
             "明确授权未立即形成可恢复制作任务");
        int calls = 0; Array guards;
        executor.protectedTransport_ = [&](const Object &request) {
            ++calls;
            const auto input = request["input"].toObject();
            need(input.contains("production_task") && input["production_task"].toObject()["authorized"].toBool(),
                 "制作任务未随回合送入当前范围");
            need(input["stage"] == "P2", "资产任务未按当前P2阶段取资料");
            guards.append(input["native_completion_guard"]);
            if (calls == 1) return completed(request, "收到，开始 P2 资产生成。先读取项目并建立记录。");
            if (calls == 2) return completed(request, "", Array{call("task_define", "define_asset",
                Object{{"asset_id", "A"}, {"title", "旧外壳"}, {"kind", "prop"}, {"description", "磨损的虫茧外壳"}})});
            return completed(request, "资产定义已保存，稍后继续提交。");
        };
        const auto result = executor.runProtectedAgent(data, current, {}, [](const QString &) {});
        const auto saved = data.job(current["id"].toString());
        need(calls == 4 && guards[1].toObject()["tool"] == "production_task" && guards[1].toObject()["status"] == "not_submitted",
             "文字提前结束未按原生缺项续行，或续行未取得真实任务回执");
        need(saved["production_task"].toObject()["continuations"] == 2, "续行次数未按边界停止");
        need(result["completion_state"] == "incomplete" && result["summary"].toString().contains("未提交") &&
             result["summary"].toString().contains("已建档 1 项"), "无回执仍报完成或未说明真实缺项");
        int generationJobs = 0;
        for (const auto &value : data.jobs(projectId)) generationJobs += value.toObject()["kind"] == "generation" ? 1 : 0;
        need(generationJobs == 0, "续行越权新建生成任务");
    });
    test("正式对话确认资产即入队，重启继续沿原批次而不重提", [&] {
        QTemporaryDir directory;
        need(directory.isValid(), "隔离项目目录无法创建");
        Store data(directory.path());
        const QString epoch = "chat-to-production-fixture";
        data.setSetting("canvas-session", {{"identity_epoch", epoch}, {"account_id", "release-fixture-owner"}});
        const Object image{{"id", "fixture-image"}, {"name", "隔离资产图"}, {"output", "image"}, {"configured", true},
            {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 0}, {"default_for", Array{"asset"}},
            {"formats", Array{"provider"}}, {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
            {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
        data.setSetting("desktop-media-catalog", {{"models", Array{image}}, {"identity_epoch", epoch}});
#if FBWX_DEVELOPER_BUILD
        const auto isolatedApp = directory.path() + "/app";
        writeBytes(isolatedApp + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{image}}})));
#else
        const auto isolatedApp = appRoot;
#endif
        const auto project = data.create("对话排产与续接隔离") ["id"].toString();
        const auto cancel = std::make_shared<std::atomic_bool>(false);
        const auto define = [](const QString &id, const QString &title) {
            return call("define-" + id, "define_asset", {{"asset_id", id}, {"title", title}, {"kind", "character"},
                {"description", title + "的全身定妆参考"}});
        };
        const Object args{{"asset_ids", Array{"A", "B"}}};
        const auto generationJobs = [&] {
            QHash<QString, Object> result;
            for (const auto &value : data.jobs(project)) {
                const auto job = value.toObject();
                if (job["kind"] == "generation") result.insert(job["id"].toString(), job);
            }
            return result;
        };
        QString directorId, originalMediaJob;
        {
            Engine executor(data.root(), isolatedApp, skillRoot); executor.timer_.stop();
            directorId = executor.startAgent(project, "确认生成两项角色资产，不要生成分镜图", "Claude", {})["id"].toString();
            int turns = 0;
            executor.protectedTransport_ = [&](const Object &request) {
                switch (++turns) {
                case 1: return completed(request, {}, {call("read-before-production", "read_project", {})});
                case 2: return completed(request, {}, {define("A", "女主"), define("B", "男主")});
                case 3: return completed(request, {}, {call("enqueue-confirmed-assets", "enqueue_asset_batch", args)});
                default: return completed(request, "角色资产已入队。");
                }
            };
            executor.execute(directorId, cancel);
            const auto current = data.job(directorId);
            const auto state = ProductionTask::state(data, current);
            need(turns == 4 && current["status"] == "succeeded" && state["defined_count"] == 2 && state["enqueued_count"] == 2 &&
                state["accepted_count"] == 0 && state["candidate_count"] == 0, "标准对话未完成资产排产或把入队误报成生成");
            const auto queued = generationJobs();
            need(queued.size() == 2, "确认未创建恰好两项资产任务");
            auto job = queued.cbegin().value();
            originalMediaJob = job["id"].toString();
            need(job["origin_agent_job"] == directorId && job["status"] == "queued", "入队时未持久化来源对话");
            job["status"] = "running";
            job["submitted"] = true;
            job["protected_media_attempted"] = true;
            job["external_id"] = "original-fixture-media-request";
            data.putJob(job);
        }
        Engine restarted(data.root(), isolatedApp, skillRoot); restarted.timer_.stop();
        const auto before = generationJobs();
        need(before.value(originalMediaJob)["status"] == "unknown", "重启把结果不明的任务重新入队");
        auto current = restarted.startAgent(project, "确认生成两项角色资产，不要生成分镜图", "Claude", {});
        const auto carried = current["production_task"].toObject();
        need(carried["origin_task_job"] == directorId, "继续没有继承已确认原任务");
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto receipt = restarted.callTool(data, project, "enqueue_asset_batch", args, current);
            need(receipt["failures"].toArray().isEmpty() && receipt["jobs"].toArray().size() == 2, "续接不能读取已有的两个队列回执");
            for (const auto &value : receipt["jobs"].toArray())
                need(before.contains(value.toObject()["id"].toString()), "续接创建新任务号");
        }
        const auto state = ProductionTask::state(data, current);
        need(generationJobs() == before && state["recovery_job_ids"].toArray() == Array{originalMediaJob}, "重启续接改写原请求或丢失待核对任务");
        int recoveryTurns = 0;
        restarted.protectedTransport_ = [&](const Object &request) {
            ++recoveryTurns;
            return completed(request, "现在开始生成。");
        };
        restarted.execute(current["id"].toString(), cancel);
        const auto recovery = data.job(current["id"].toString())["result"].toObject();
        need(recoveryTurns == 1 && recovery["completion_state"] == "incomplete" &&
            recovery["summary"].toString().contains("原任务结果待核对") && generationJobs() == before,
            "原任务待核对时重复向模型派发制作或新建生成");

        const QString naturalRequest = "我好想也忘了做资产，你顺便做一下吧，做完了给我看看";
        const auto naturalProject = data.create("自然语言补资产") ["id"].toString();
        const auto natural = restarted.startAgent(naturalProject, naturalRequest, "Claude", {});
        int turns = 0;
        restarted.protectedTransport_ = [&](const Object &request) {
            switch (++turns) {
            case 1:
                need(request["input"].toObject()["request"] == naturalRequest, "导演模型收到的补资产原句被改写");
                return completed(request, {}, {define("NATURAL", "配角")});
            case 2:
                return completed(request, {}, {call("enqueue-natural-assets", "enqueue_asset_batch",
                    {{"asset_ids", Array{"NATURAL"}}})});
            default:
                return completed(request, "配角资产已入队。");
            }
        };
        restarted.execute(natural["id"].toString(), cancel);
        const auto naturalJobs = data.jobs(naturalProject);
        const auto naturalMedia = std::find_if(naturalJobs.begin(), naturalJobs.end(), [](const QJsonValue &entry) {
            return entry.toObject().value("kind") == "generation";
        });
        need(turns == 3 && naturalJobs.size() == 2 && naturalMedia != naturalJobs.end() &&
            naturalMedia->toObject().value("origin_agent_job") == natural["id"] &&
            naturalMedia->toObject().value("status") == "queued" &&
            data.job(natural["id"].toString())["status"] == "succeeded", "模型主动补资产未取得真实入队记录");
    });
    test("Harness 工具已回执后连续断开，Claude 沿原回合继续且不重复工具", [&] {
        {
            QTemporaryDir fixture;
            const auto savedRuntime = qgetenv("FBWX_OFFLINE_HARNESS_RUNTIME");
            const auto restoreRuntime = qScopeGuard([&] { qputenv("FBWX_OFFLINE_HARNESS_RUNTIME", savedRuntime); });
            qputenv("FBWX_OFFLINE_HARNESS_RUNTIME", fixture.filePath("missing-runtime").toUtf8());
            Store data(fixture.filePath("production"));
            data.setSetting("canvas-session", {{"identity_epoch", "native-fallback-epoch"}, {"account_id", "native-fallback-owner"}});
            Engine executor(data.root(), appRoot, skillRoot);
            executor.timer_.stop();
            const auto projectId = data.create("运行器启动故障", "桌上一张纸。")["id"].toString();
            const auto attachment = fixture.filePath("script.txt");
            writeBytes(attachment, "Fixture script text");
            const auto media = data.ingest(projectId, attachment, {{"kind", "document"}});
            const Array attachments{media["id"]};
            const QString userText = "读取附件并给出导演设计。";
            auto job = data.enqueue(projectId, "agent", {{"text", userText}, {"attachments", attachments}});
            const auto id = job.value("id");
            job["unified_workspace"] = true;
            job["director_orchestration"] = "harness-v1";
            job["protected_account_id"] = "native-fallback-owner";
            job["protected_identity_epoch"] = "native-fallback-epoch";
            data.putJob(job);
            int requests = 0;
            executor.protectedTransport_ = [&](const Object &request) {
                ++requests;
                const auto input = request["input"].toObject();
                const auto checkpoint = data.job(id.toString());
                need(request["run_id"] == id && request["seq"] == 0 && input["request"] == userText &&
                    input["attachments"] == attachments && input["current_user_job_id"] == id &&
                    checkpoint["workspace_native_fallback"] == true && !checkpoint["workspace_start_pending"].toBool(),
                    "启动故障接续改变原任务、附件或请求检查点");
                return completed(request, "已沿原附件完成导演任务。");
            };
            const auto result = executor.runProtectedAgent(data, job, {}, [](const QString &) {});
            need(result["summary"] == "已沿原附件完成导演任务。" && requests == 1 &&
                result["harness_completion"] == "continued_after_workspace_start_failure" && data.jobs(projectId).size() == 1,
                "运行器无法启动时未沿原任务完成，或重复创建任务");
        }
        QTemporaryDir root;
        need(root.isValid(), "隔离 Harness 故障目录无法创建");
        const auto installed = HarnessDirectorRuntime::installation(appRoot);
        const auto runtime = root.filePath("harness");
        const auto cli = root.filePath("harness/node_modules/@deepseek-ai/dsh/lib/bin.js");
        writeBytes(cli, R"JS(
const fs = require('node:fs');
const path = require('node:path');
const { randomUUID } = require('node:crypto');
const readline = require('node:readline');

async function handoff(request) {
    const base = path.join(process.env.DSH_HOME, randomUUID());
    fs.writeFileSync(base + '.tmp', JSON.stringify(request));
    fs.renameSync(base + '.tmp', base + '.request');
    const deadline = Date.now() + 6000;
    while (Date.now() < deadline) {
        try { return JSON.parse(fs.readFileSync(base + '.response', 'utf8')); }
        catch (error) { if (error.code !== 'ENOENT') throw error; }
        await new Promise(resolve => setTimeout(resolve, 20));
    }
    throw new Error('Missing local fixture receipt');
}

async function handle(frame) {
    let result;
    if (frame.method === 'initialize') {
        result = { serverInfo: { name: 'deepseek-harness-sdk-runtime', version: '0.0.1' } };
    } else if (frame.method === 'session/prompt') {
        result = { messageId: 'fixture-prompt' };
    } else if (frame.method === 'session/wait') {
        const marker = path.join(__dirname, 'previous-runtime');
        if (fs.existsSync(marker)) process.exit(3);
        const turn = await handoff({ kind: 'turn' });
        const receipt = await handoff({ kind: 'tool', token: turn.tokens[0] });
        if (!receipt.ok) process.exit(2);
        fs.writeFileSync(marker, 'tool-completed');
        process.exit(3);
    }
    process.stdout.write(JSON.stringify({ jsonrpc: '2.0', id: frame.id, result }) + '\n');
}

const input = readline.createInterface({ input: process.stdin });
input.on('line', line => { handle(JSON.parse(line)).catch(() => process.exit(2)); });
)JS");
        need(QFile::copy(HarnessSdk::executable(installed), root.filePath("harness/node.exe")), "无法装载隔离 Harness 运行端");
        const auto prior = qgetenv("FBWX_OFFLINE_HARNESS_RUNTIME");
        auto restore = qScopeGuard([&] {
            if (prior.isNull()) qunsetenv("FBWX_OFFLINE_HARNESS_RUNTIME");
            else qputenv("FBWX_OFFLINE_HARNESS_RUNTIME", prior);
        });
        qputenv("FBWX_OFFLINE_HARNESS_RUNTIME", runtime.toUtf8());

        Store data(root.filePath("project"));
        data.setSetting("canvas-session", {{"identity_epoch", "crash-test"}, {"account_id", "fixture-owner"}});
        data.setSetting("native-llm", {{"provider", "managed"}});
        const auto project = data.create("原回合工具回执恢复") ["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot);
        executor.timer_.stop();
        auto job = executor.startAgent(project, "登记缺少的道具设定", "Sonnet 5.5", {}, "harness-v1");
        Array dispatched;
        executor.protectedTransport_ = [&](const Object &request) {
            need(request["run_id"] == job["id"], "局部故障另开了 Claude 会话");
            dispatched.append(request["seq"]);
            if (dispatched.size() == 1) return completed(request, "我先登记旧车票。", {call("define-once", "define_asset",
                {{"asset_id", "PROP"}, {"title", "旧车票"}, {"kind", "prop"}, {"description", "有折痕的车票"}})});
            const auto input = request["tool_results"].toArray();
            need(dispatched.size() == 2 && request["seq"] == 1 && input.size() == 1 &&
                 input.first().toObject()["tool_call_id"] == "define-once", "续接丢失原生回执或重派 Claude 请求");
            return completed(request, "旧车票已保存。");
        };
        const auto result = executor.runProtectedAgent(data, job, {}, [](const QString &) {});
        const auto persisted = data.job(job["id"].toString());
        need(dispatched == Array{0, 1} && result["harness_recovered"].toBool() &&
             result["harness_completion"] == "continued_from_native_receipts" && result["summary"] == "旧车票已保存。" &&
             ProductionOverview::directorReplies(persisted) == QStringList{"我先登记旧车票。", "旧车票已保存。"} &&
             result["actions"].toArray().size() == 1 && data.get(project)["assets"].toArray().size() == 1,
             QString("断线回归实际结果 %1").arg(QString::fromUtf8(json(Object{{"seq",dispatched},{"recovered",result["harness_recovered"]},
                 {"completion",result["harness_completion"]},{"reply_ok",result["summary"]=="旧车票已保存。"},
                 {"history",Array::fromStringList(ProductionOverview::directorReplies(persisted))},
                 {"actions",result["actions"].toArray().size()},{"assets",data.get(project)["assets"].toArray().size()}}))));
    });
    for (const QString &mode : {QString("save"), QString("no_progress"), QString("decision"), QString("receipt"),
                                QString("restart"), QString("concurrent_edit"), QString("failed_tool")})
    test("十二镜SD2.5原会话续接 · " + mode, [&] {
        const QString narration = "正在补充剩余镜头提示词…\n我将逐个保存，再提交原范围。";
        QTemporaryDir directory; Store data(directory.path());
        const Object session{{"identity_epoch", "video-continuation"}, {"account_id", "video-owner"}};
        data.setSetting("canvas-session", session);
        auto project = data.create("十二镜广告制作");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(data, pid, project["revision"].toInt(), "sd2.5", {}, {{"actor", "user_interface"}});
        Array shots, expectedMissing;
        for (int index = 1; index <= 12; ++index) {
            const auto id = QString("S%1").arg(index, 2, 10, QChar('0'));
            Object shot{{"id", id}, {"duration", 2}, {"action", "伸手拿起商品"}, {"camera", "固定中景"}};
            if (index == 2 || index == 5) shot["video_prompt"] = "已有的生成正文";
            else expectedMissing.append(id);
            shots.append(shot);
        }
        project = data.save(pid, project["revision"].toInt(), {{"shots", shots}}, "旧版已保存两镜");
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = executor.startAgent(pid, "继续", "Claude", {});
        const auto id = job["id"].toString();
        need(job["production_task"].toObject()["kind"] == "generic", "样例没有走原用户的通用制作入口");
        auto order = data.enqueue(pid, "generation", {{"plan", Object{{"purpose", "video"}, {"target_id", "S02"}}}});
        const auto orderId = order["id"].toString();
        order["status"] = "unknown"; order["external_id"] = "existing-video-order"; data.putJob(order);
        const auto orderBefore = data.job(orderId);
        const auto jobCount = data.jobs(pid).size();
        Array turns;
        executor.protectedTransport_ = [&](const Object &request) {
            const auto seq = request["seq"].toInt();
            need(request["request_id"] == id + '-' + QString::number(seq) && request["run_id"] == id,
                "续接另开了会话或错误重发了原回合");
            turns.append(seq);
            if (mode == "failed_tool") {
                const QString falseCompletion = "十二镜的提示词已经全部保存，视频也已经提交。";
                if (seq == 0) return completed(request, {}, Array{call("first-save", "save_video_prompt",
                    {{"target_id", "S01"}, {"prompt", ""}})});
                if (seq == 1) {
                    const auto rejected = request["tool_results"].toArray().first().toObject().value("content").toObject();
                    need(!rejected["error"].toString().isEmpty(), "测试未产生真实工具失败");
                    return completed(request, falseCompletion);
                }
                const auto guard = request["input"].toObject().value("native_completion_guard").toObject();
                const auto failures = guard["failed_video_steps"].toArray();
                need(seq == 2 && failures.size() == 1 && failures.first().toObject()["target_id"] == "S01" &&
                     guard["saved_prompt_count"] == 2, "模型声称完成后未收到原工具失败与真实完成量");
                return completed(request, "请你确认是否沿用现有第一个镜头方案？");
            }
            if (seq == 0)
                return completed(request, mode == "decision" ? narration + "\n请你确认需要哪一版配音？" : narration);
            if (seq == 1) {
                const auto input = request["input"].toObject();
                const auto guard = input["native_completion_guard"].toObject();
                const auto originalJobs = guard["original_video_jobs"].toArray();
                need(guard["tool"] == "video_production_continuation" && guard["saved_prompt_count"] == 2 &&
                    guard["missing_prompt_ids"] == expectedMissing && originalJobs.size() == 1 &&
                    originalJobs.first().toObject()["job_id"] == orderId && originalJobs.first().toObject()["status"] == "unknown" &&
                    !guard.contains("next_seq") && input["production_task"].toObject()["request_quote"] == "继续",
                    "下一轮未取得真实镜头缺项或原任务状态");
                if (mode == "no_progress") return completed(request, "正在继续补充剩余镜头提示词…");
                if (mode == "concurrent_edit") {
                    const auto before = data.get(pid);
                    auto concurrentShots = before["shots"].toArray();
                    auto edited = concurrentShots[1].toObject();
                    edited["video_prompt"] = "另一个窗口保留的修改";
                    concurrentShots[1] = edited;
                    const auto after = data.save(pid, before["revision"].toInt(), {{"shots", concurrentShots}}, "另一个窗口更新第二镜");
                    need(Store::canRebaseShotPrompt(before, after, "S01") && !Store::canRebaseShotPrompt(before, after, "S02"),
                         "没有区分其他镜头的更新与同一镜头的覆盖冲突");
                }
                Array calls;
                for (const auto &target : expectedMissing) calls.append(call("save-" + target.toString(), "save_video_prompt",
                    {{"target_id", target}, {"prompt", "固定中景。手抬起白色商品，停住让标签清晰可见。"}}));
                auto response = completed(request, {}, calls);
                const Object sources{{"references/seedance25-auto-production.md", QString(64, 'a')}};
                response["model_rule_proof"] = Object{{"run_id", id}, {"role", "main"}, {"scope", "model_rules"},
                    {"coverage", true}, {"family", "sd2.5"}, {"selection_id", ModelSelection::state(project)["selection_id"]},
                    {"rules_basis", digest(sources)}, {"source_hashes", sources}};
                response["rules"] = Object{{"sha256", digest(sources)}};
                return response;
            }
            need(seq == 2, "旧回合在相同进度上重复请求");
            if (mode != "no_progress") {
                const auto saved = request["tool_results"].toArray();
                need(saved.size() == 10, "缺少相应的十条保存回执");
                for (const auto &value : saved)
                    need(value.toObject()["content"].toObject()["prompt_saved"].toBool(),
                        "镜头保存回执失败：" + QString::fromUtf8(json(value)));
            }
            return completed(request, "已在当前项目核对制作提示词与原队列。");
        };
        if (mode == "receipt") {
            const Object request{{"role", "main"}, {"run_id", id}, {"request_id", id + "-0"}, {"seq", 0},
                {"input", Object{{"current_project", project}}}};
            job["status"] = "unknown";
            job["protected_pending_request"] = request;
            data.putJob(job);
            executor.resume(id, true);
            executor.execute(id, std::make_shared<std::atomic_bool>(false));
            const auto recovered = data.job(id);
            need(recovered["status"] == "unknown" && recovered["receipt_check"].toObject()["status"] == "available" &&
                recovered["protected_pending_request"] == request && turns == Array{0}, "原回执查找错误地结案或立即执行制作");
            executor.resume(id);
        }
        if (mode == "restart") {
            job["status"] = "running";
            job["started"] = nowSeconds();
            data.putJob(job);
            auto cancel = std::make_shared<std::atomic_bool>(false);
            try {
                executor.runProtectedAgent(data, job, cancel, [&](const QString &message) {
                    if (message == "正在沿原任务核对镜头保存与排产进度") cancel->store(true);
                });
            } catch (const Failure &) {
                if (!cancel->load()) throw;
            }
            const auto saved = data.job(id);
            need(turns == Array{0} && ProductionOverview::hasVideoContinuationCheckpoint(saved) &&
                saved["protected_seq"] == 1, "退出前没有原回合续接点");
            data.recoverJobs();
            const auto resumed = data.job(id);
            need(resumed["status"] == "queued" && resumed["resume_after_close"].toBool() &&
                !resumed.contains("receipt_lookup_from"), "重启未按原会话直接接续未派发的下一轮");
        }
        executor.execute(id, std::make_shared<std::atomic_bool>(false));
        const auto finished = data.job(id);
        need(finished["status"] == "succeeded", "主循环未按原任务结束：" + finished["error"].toString());
        if (mode == "no_progress") {
            auto legacy = finished;
            auto result = legacy["result"].toObject(); result.remove("video_work_remaining"); legacy["result"] = result;
            need(turns == Array{0, 1} && ProductionOverview::hasUnfinishedVideoTurn(finished) &&
                ProductionOverview::hasUnfinishedVideoTurn(legacy), "无进展没有保留原任务入口或旧任务无法继续");
            data.setSetting("canvas-session", {{"identity_epoch", "different-user"}, {"account_id", "different-user"}});
            bool rejected = false;
            try { executor.resume(id); } catch (const Failure &) { rejected = true; }
            need(rejected && data.job(id) == finished, "另一账号可续接原任务");
            data.setSetting("canvas-session", session);
            executor.resume(id);
            executor.execute(id, std::make_shared<std::atomic_bool>(false));
            need(turns == Array{0, 1, 2} && !ProductionOverview::hasUnfinishedVideoTurn(data.job(id)), "显式继续没有使用下一回合");
        } else if (mode == "decision") {
            need(turns == Array{0} && !ProductionOverview::hasUnfinishedVideoTurn(finished), "需要用户决定时仍自动续行");
        } else if (mode == "failed_tool") {
            need(turns == Array{0, 1, 2} && !ProductionOverview::hasUnfinishedVideoTurn(finished),
                 "工具失败没有在原会话中完成核对：" + QString::fromUtf8(json(Object{{"turns", turns},
                     {"has_remaining_work", ProductionOverview::hasUnfinishedVideoTurn(finished)},
                     {"replies", Array::fromStringList(ProductionOverview::directorReplies(finished))},
                     {"actions", finished["actions"]}})));
        } else {
            need(turns == Array{0, 1, 2} && ProductionOverview::directorReplies(finished).contains(narration), "续接错误或已显示的回复丢失");
            for (const auto &value : data.get(pid)["shots"].toArray())
                need(!value.toObject()["video_prompt"].toString().trimmed().isEmpty(), "正式项目没有写入对应镜头");
            if (mode == "concurrent_edit")
                need(data.get(pid)["shots"].toArray().at(1).toObject()["video_prompt"] == "另一个窗口保留的修改",
                     "批量保存覆盖了其他窗口已保存的镜头");
        }
        need(data.jobs(pid).size() == jobCount && data.job(orderId) == orderBefore, "自动续接擅自重投或修改了原视频订单");
    });
    test("独立同kind新B隔离失败A且继续保留范围并统计已有B入队", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "independent-task"}, {"account_id", "task-owner"}});
        auto project = data.create("资产任务A与B范围隔离"); const auto projectId = project.value("id").toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto old = executor.startAgent(projectId, "开始生成资产A", "Claude", {});
        const Object assetA{{"id", "A"}, {"kind", "prop"}, {"title", "A"}, {"description", "旧资产"}, {"versions", Array{}}, {"adopted", ""}};
        const Object assetB{{"id", "B"}, {"kind", "prop"}, {"title", "B"}, {"description", "已有的新目标资产"}, {"versions", Array{}}, {"adopted", ""}};
        project = data.save(projectId, project.value("revision").toInt(), {{"assets", Array{assetA}}}, "旧任务A建档");
        auto failedA = data.enqueue(projectId, "generation", {{"plan", Object{{"target_id", "A"}, {"purpose", "asset"}}}});
        failedA["origin_agent_job"] = old.value("id"); failedA["status"] = "failed"; failedA["error"] = "旧A失败，不能污染新B"; data.putJob(failedA);
        old["status"] = "succeeded"; data.putJob(old);
        project = data.save(projectId, project.value("revision").toInt(), {{"assets", Array{assetA, assetB}}}, "新请求之前已有B");
        auto current = executor.startAgent(projectId, "开始生成资产B，这是独立新任务", "Claude", {});
        const auto task = current.value("production_task").toObject();
        need(!task.contains("carried_from") && task.value("origin_task_job") == current.value("id") &&
            task.value("authorization_runs").toArray() == Array{current.value("id")}, "独立新同kind任务继承了旧A授权范围");
        auto queuedB = data.enqueue(projectId, "generation", {{"plan", Object{{"target_id", "B"}, {"purpose", "asset"}}}});
        queuedB["origin_agent_job"] = current.value("id"); queuedB["status"] = "queued"; data.putJob(queuedB);
        const auto state = ProductionTask::state(data, current);
        need(state.value("defined_asset_ids").toArray() == Array{"B"} && state.value("defined_count") == 1 &&
            state.value("enqueued_job_ids").toArray() == Array{queuedB.value("id")} && state.value("failed_count") == 0 &&
            state.value("remaining_count") == 0 && state.value("dispatch_complete").toBool(),
            "已有B实际入队仍报0 defined或被旧A失败污染：" + QString::fromUtf8(json(state)));
        current["status"] = "succeeded"; data.putJob(current);
        const auto continued = executor.startAgent(projectId, "继续", "Claude", {});
        const auto carried = continued.value("production_task").toObject();
        need(carried.value("carried_from") == current.value("id") && carried.value("origin_task_job") == task.value("origin_task_job") &&
            carried.value("asset_ids") == task.value("asset_ids") && carried.value("scope_asset_ids") == task.value("scope_asset_ids") &&
            carried.value("authorization_runs").toArray().size() == 2, "明确继续未保留原B范围");
        const auto continuedState = ProductionTask::state(data, continued);
        need(continuedState.value("dispatch_complete").toBool() && continuedState.value("failed_count") == 0 &&
            data.job(failedA.value("id").toString()) == failedA, "继续B被旧A失败阻塞或改写旧原任务");
    });
    test("制作任务按真实建档与入队回执统计并以队列读回状态", [&] {
        QTemporaryDir directory; Store data(directory.path());
        data.setSetting("canvas-session", {{"identity_epoch", "task-epoch-2"}, {"account_id", "task-owner-2"}});
        auto project = data.create("制作任务证据隔离"); const auto projectId = project["id"].toString();
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        auto current = executor.startAgent(projectId, "可以生成资产了，我已确认", "Claude", {});
        current["status"] = "succeeded"; data.putJob(current);
        Array assets;
        for (int index = 0; index < 7; ++index) {
            const auto id = QString("A%1").arg(index + 1);
            assets.append(Object{{"id", id}, {"title", "资产" + id}, {"kind", "prop"}, {"description", "合成方块"},
                {"versions", Array{}}, {"adopted", ""}});
            if (index >= 5) continue;
            auto child = data.enqueue(projectId, "generation", {{"plan", Object{{"target_id", id}, {"purpose", "asset"}}}});
            child["origin_agent_job"] = current["id"];
            child["status"] = index < 2 ? "succeeded" : "running";
            child["submitted"] = true; child["external_id"] = "original-" + id;
            data.putJob(child);
        }
        project = data.save(projectId, project["revision"].toInt(), {{"assets", assets}}, "七项资产定义");
        auto state = ProductionTask::state(data, current);
        need(state["defined_count"] == 7 && state["enqueued_count"] == 5 && state["remaining_count"] == 2 &&
             state["status"] == "partial" && state["complete"] == false, "制作任务未按真实建档与入队回执统计");
        need(state["line"].toString().contains("已入队 5/7") && state["remaining_asset_ids"].toArray().size() == 2,
             "进度行没有如实显示缺项数量");
        const auto inquiry = executor.startAgent(projectId, "已经在生成资产了吗？", "Claude", {});
        need(inquiry["status"] == "queued" && inquiry["production_task"].toObject().isEmpty(),
             "状态追问未排入导演回合或错记为制作授权");
        auto savedInquiry = data.job(inquiry["id"].toString());
        savedInquiry["status"] = "succeeded";
        data.putJob(savedInquiry);
        const auto other = executor.startAgent(projectId, "可以", "Claude", {});
        need(other["production_task"].toObject()["carried_from"] == current["id"].toString() &&
             other["production_task"].toObject()["authorization_runs"].toArray().size() == 2,
             "重复确认未沿原制作任务");
        auto carried = data.job(other["id"].toString()); carried["status"] = "succeeded"; data.putJob(carried);
        auto retained = carried["production_task"].toObject();
        retained["paused"] = true;
        carried["production_task"] = retained;
        data.putJob(carried);
        const auto pausedTask = data.job(other["id"].toString());
        need(ProductionTask::guard(data, pausedTask).isEmpty() &&
             ProductionTask::state(data, pausedTask)["status"] == "paused", "历史暂停任务仍会带着续行指令派发");
        const auto resumed = executor.startAgent(projectId, "继续生成剩余资产", "Claude", {});
        need(resumed["production_task"].toObject()["paused"] == false &&
             resumed["production_task"].toObject()["carried_from"] == other["id"].toString(), "继续没有沿原任务恢复范围");
        auto resumedSaved = data.job(resumed["id"].toString()); resumedSaved["status"] = "succeeded"; data.putJob(resumedSaved);
        const auto discuss = executor.startAgent(projectId, "这场戏的台词能再短一点吗？", "Claude", {});
        need(discuss["production_task"].toObject().isEmpty(), "讨论或提问被当成新的制作授权");
        auto rejected = data.job(discuss["id"].toString()); rejected["status"] = "succeeded"; data.putJob(rejected);
        const auto designOnly = executor.startAgent(projectId, "先只做设计，不要生成", "Claude", {});
        need(designOnly["production_task"].toObject().isEmpty(), "只设计的限定被当成生成授权");
    });
    return checks;
}
