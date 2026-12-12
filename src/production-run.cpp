#include "production-run.h"
#include "engine.h"
#include "cloud.h"
#include "project-budget.h"
#include "model-selection.h"
#include "local-director-turn.h"
#include "workspace-permissions.h"
#include "access.h"
#include <QLockFile>
#include <windows.h>

namespace {
std::unique_ptr<QLockFile> lockDirectorRuntime(const QString &dataRoot) {
    if (!QDir().mkpath(dataRoot)) throw Failure("无法建立导演台数据目录，制作任务尚未启动");
    auto lock = std::make_unique<QLockFile>(QDir(dataRoot).filePath("native-director.lock"));
    lock->setStaleLockTime(30000);
    if (!lock->tryLock(100)) {
        if (lock->error() != QLockFile::LockFailedError)
            throw Failure("无法建立导演台数据运行锁，请检查目录权限，制作任务尚未启动");
        return {};
    }
    return lock;
}

Object saveDiagnostic(const std::exception &error) {
    if (const auto *failure = dynamic_cast<const FileWriteFailure *>(&error)) return failure->diagnostic;
    return {{"stage", "snapshot"}, {"error", QString::fromUtf8(error.what())}};
}

class DirectorReportFile {
  public:
    using Write = std::function<void(const QString &, const QByteArray &)>;
    explicit DirectorReportFile(QString path, Write write = writeBytes)
        : path_(std::move(path)), write_(std::move(write)) { elapsed_.start(); }
    bool due(bool force) const { return force || elapsed_.elapsed() >= nextAttempt_; }
    bool save(Object output, bool force = false) {
        if (!due(force)) return true;
        const bool recovering = failures_ > 0 || QFileInfo::exists(diagnosticPath());
        output["report_io_status"] = recovering ? "recovered" : "ok";
        const auto bytes = json(Access::publicValue(output), true);
        Object failure;
        int attempts = 0;
        for (const int delay : {0, 25, 75}) {
            if (delay) QThread::msleep(delay);
            ++attempts;
            try {
                write_(path_, bytes);
                nextAttempt_ = elapsed_.elapsed() + 1000;
                if (recovering) resolveDiagnostic();
                return true;
            } catch (const std::exception &error) { failure = saveDiagnostic(error); }
        }
        recordFailure(output, failure, attempts);
        return false;
    }
    void snapshotFailed(const Object &context, const std::exception &error) {
        recordFailure(context, saveDiagnostic(error), 0);
    }
    QString diagnosticPath() const { return path_ + ".write-error.json"; }
  private:
    void recordFailure(const Object &context, const Object &failure, int attempts) {
        ++failures_;
        nextAttempt_ = elapsed_.elapsed() + 5000;
        Object diagnostic{{"schema", "director-report-io/1"}, {"report_io_status", "failed"},
            {"report_path", path_}, {"failed_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"attempts", attempts}, {"failure_count", failures_}, {"diagnostic", failure}};
        for (const auto key : {"state", "project_id", "agent_job_id", "error", "elapsed_seconds"})
            if (context.contains(key)) diagnostic[key] = context[key];
        const auto project = context.value("project_id").toString();
        if (!project.isEmpty()) diagnostic["recovery_request"] = Object{{"export_only", true},
            {"project_id", project}, {"existing_job_id", context.value("agent_job_id")}};
        try { writeBytes(diagnosticPath(), json(diagnostic, true)); }
        catch (const std::exception &) { qWarning("Local director report and its diagnostic sidecar could not be saved"); }
    }
    void resolveDiagnostic() {
        if (!QFileInfo::exists(diagnosticPath())) return;
        try {
            auto diagnostic = readJson(diagnosticPath());
            diagnostic["report_io_status"] = "recovered";
            diagnostic["resolved_at"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
            writeBytes(diagnosticPath(), json(diagnostic, true));
        } catch (const std::exception &) { qWarning("Director report saved; prior local diagnostic could not be updated"); }
    }
    QString path_;
    Write write_;
    QElapsedTimer elapsed_;
    qint64 nextAttempt_ = 0;
    int failures_ = 0;
};

Object reportSnapshot(Store &store, const QString &projectId, const QString &agentId,
                      const QSet<QString> &excludedJobs, const QString &state,
                      double elapsed, const QString &error = {}, const Array &transportTrace = {}) {
    Array jobs;
    const auto projectJobs = projectId.isEmpty() ? Array{} : store.jobs(projectId);
    for (const auto &value : projectJobs) {
        const auto job = value.toObject();
        if (excludedJobs.contains(job["id"].toString())) continue;
        Object entry;
        for (const auto key : {"id", "kind", "status", "error", "result", "events", "external_id", "model_label", "service_usage", "billing", "receipt_check"})
            if (job.contains(key)) entry[key] = job[key];
        const auto pending = job["protected_pending_request"].toObject();
        if (!pending.isEmpty()) {
            Object recovery;
            for (const auto key : {"run_id", "request_id", "seq"}) recovery[key] = pending[key];
            const auto diagnostic = job["service_diagnostic"].toObject();
            for (const auto key : {"http_status", "status", "error_status", "expected_seq", "uncertain"})
                if (diagnostic["request_id"] == pending["request_id"] && diagnostic.contains(key)) recovery[key] = diagnostic[key];
            entry["recovery"] = recovery;
        }
        jobs.append(entry);
    }
    Object output{{"state", state}, {"project_id", projectId}, {"agent_job_id", agentId}, {"jobs", jobs},
        {"elapsed_seconds", elapsed}, {"error", error}, {"transport_trace", transportTrace}};
    if (!projectId.isEmpty()) output["project"] = store.get(projectId);
    return output;
}

int exportStoredReport(Store &store, const Object &request, DirectorReportFile &writer) {
    const auto jobId = request["existing_job_id"].toString();
    const auto job = jobId.isEmpty() ? Object{} : store.job(jobId);
    auto projectId = request["project_id"].toString();
    if (projectId.isEmpty()) projectId = job["project"].toString();
    if (projectId.isEmpty()) throw Failure("导出已有任务报告需提供project_id或existing_job_id");
    if (!job.isEmpty() && job["project"] != projectId) throw Failure("已有任务不属于本次导出项目");
    if (request.contains("resume_job_id") || request.contains("queued_generation_job_id") ||
        request.contains("export_current_review") ||
        request["prepare_only"].toBool() || request.contains("source_file") ||
        request.contains("asset_candidates") ||
        request.contains("spec") || !request["message"].toString().trimmed().isEmpty())
        throw Failure("只读导出请仅提供export_only、project_id和existing_job_id");
    const auto status = job["status"].toString();
    const auto state = job.isEmpty() ? QString("exported") : status == "succeeded" ? QString("completed") :
        QStringList{"queued", "running"}.contains(status) ? QString("running") : QString("needs_attention");
    auto snapshot = reportSnapshot(store, projectId, jobId, {}, state, 0);
    snapshot["export_only"] = true;
    snapshot["network_calls"] = 0;
    return writer.save(snapshot, true) ? 0 : 3;
}

Object prepareAssetCandidates(Store &store, const QString &projectId, const QJsonValue &requested) {
    const auto project = store.get(projectId);
    if (!requested.isArray() || requested.toArray().isEmpty() || requested.toArray().size() > 100)
        throw Failure("本地候选登记需提交 1–100 个明确的资产和媒体配对");
    auto assets = project["assets"].toArray();
    Array registered;
    QSet<QString> seen;
    for (const auto &value : requested.toArray()) {
        const auto candidate = value.toObject();
        const auto assetId = candidate["asset_id"].toString();
        const auto mediaId = candidate["media_id"].toString();
        const auto pair = assetId + '/' + mediaId;
        const auto hash = candidate["sha256"].toString();
        if (candidate.size() != 3 || assetId.isEmpty() || mediaId.isEmpty() || hash.isEmpty() || seen.contains(pair))
            throw Failure("资产候选缺少明确配对、哈希，或出现重复配对");
        seen.insert(pair);
        int index = 0;
        while (index < assets.size() && assets[index].toObject()["id"] != assetId) ++index;
        if (index == assets.size()) throw Failure("候选图对应的资产不存在 · " + assetId);
        auto asset = assets[index].toObject();
        const auto version = store.addImageCandidate(projectId, asset, mediaId, hash);
        assets[index] = asset;
        registered.append(Object{{"asset_id", assetId}, {"media_id", mediaId}, {"version_id", version["id"]}});
    }
    const auto saved = assets == project["assets"].toArray() ? project :
        store.save(projectId, project["revision"].toInt(), {{"assets", assets}}, "登记项目内既有图片为资产候选");
    return {{"state", "prepared"}, {"project_id", projectId}, {"revision", saved["revision"]},
        {"asset_candidates", registered}, {"network_calls", 0}};
}

int checkDirectorReadiness(QApplication &app, Store &store, DirectorReportFile &writer) {
    CloudSession cloud(store);
    Object result{{"state", "checking"}, {"paid_requests", 0}};
    auto finish = [&](const QString &state, int code) {
        result["state"] = state;
        app.exit(writer.save(result, true) ? code : 3);
    };
    QTimer::singleShot(45000, &app, [&] { finish("timeout", 2); });
    QTimer::singleShot(0, &app, [&] {
        cloud.refresh(&app, [&](QJsonValue, QString error, int status) {
            const bool signedIn = status == 200 && error.isEmpty() && cloud.signedIn();
            result["account"] = Object{{"status", status}, {"signed_in", signedIn}};
            if (!signedIn) { finish("account_unavailable", 1); return; }
            const auto scope = cloud.account()["draft_scope"].toString();
            if (QRegularExpression("^[a-f0-9]{32}$").match(scope).hasMatch()) result["pilot_scope"] = scope;
            cloud.request("GET", "/api/desktop/director/config", {}, &app, [&](QJsonValue value, QString, int configStatus) {
                Object director{{"status", configStatus}};
                if (configStatus == 200) try {
                    const auto config = ProjectBudget::validateDirectorConfig(value.toObject());
                    for (const auto key : {"model_label", "orchestration", "currency"})
                        if (config.contains(key)) director[key] = config.value(key);
                } catch (const Failure &) { director["invalid_config"] = true; }
                result["director"] = director;
                cloud.request("GET", "/api/desktop/media/catalog", {}, &app, [&](QJsonValue catalog, QString, int catalogStatus) {
                    Array routes;
                    if (catalogStatus == 200) for (const auto &entry : catalog.toObject()["models"].toArray()) {
                        const auto model = entry.toObject();
                        if (model["output"] != "video" || ModelSelection::familyForRoute(model["id"].toString(), Array{model}) != "wan3") continue;
                        Object route{{"model", model["name"]}, {"configured", model["configured"]},
                            {"price_available", model["api_price_available"]}, {"price_stale", model["api_price_stale"]}};
                        const auto price = model["price"].toObject();
                        QSet<QString> presets;
                        for (const auto &item : model["presets"].toArray()) {
                            const auto preset = item.toObject();
                            if (preset["aspect_ratio"] == "9:16" && preset["size"] == "720p") presets.insert(preset["id"].toString());
                        }
                        Array estimates;
                        for (const auto &item : price["prices"].toArray()) {
                            const auto estimate = item.toObject();
                            if (presets.contains(estimate["preset"].toString()) && estimate["seconds"] == 18)
                                estimates.append(Object{{"currency", price["currency"]}, {"amount_micros", estimate["estimated_amount_micros"]}});
                        }
                        route["estimates_18s_720p_portrait"] = estimates;
                        routes.append(route);
                    }
                    result["video_catalog"] = Object{{"status", catalogStatus}, {"wan3", routes}};
                    const auto statusReport = result["director"].toObject();
                    const bool ready = statusReport["orchestration"] == "harness-v1" && catalogStatus == 200;
                    finish(ready ? "ready_for_review" : "not_ready", ready ? 0 : 1);
                });
            });
        });
    });
    return app.exec();
}

Object resumeTarget(Store &store, const Object &request, const QString &owner) {
    if (request["prepare_only"].toBool() || request.contains("source_file") || request.contains("spec") || !request["message"].toString().trimmed().isEmpty())
        throw Failure("恢复原任务时请仅提供resume_job_id、project_id和等待选项，原请求正文继续保留");
    const auto job = store.job(request["resume_job_id"].toString());
    if (job["kind"] != "agent") throw Failure("此入口恢复已有导演对话任务");
    if (!request["project_id"].toString().isEmpty() && request["project_id"] != job["project"])
        throw Failure("原导演任务不属于本次项目");
    if (owner.isEmpty() || job["protected_account_id"] != owner)
        throw Failure("此导演任务属于其他账号，请登录原账号后恢复");
    const auto pending = job["protected_pending_request"].toObject();
    if (pending["run_id"] != job["id"] || pending["request_id"].toString().isEmpty())
        throw Failure("原导演任务没有保留可恢复的请求编号");
    return job;
}
}

void writeReportFailure(const QString &reportPath, const std::exception &failure) {
    Object output{{"passed", false}, {"error", QString::fromUtf8(failure.what())}};
    const auto fileFailure = dynamic_cast<const FileWriteFailure *>(&failure);
    if (fileFailure) output["report_io_status"] = "failed";
    const auto destination = fileFailure || QFileInfo::exists(reportPath) ? reportPath + ".error.json" : reportPath;
    if (fileFailure) output["local_file_diagnostic"] = fileFailure->diagnostic;
    try { writeBytes(destination, json(destination == reportPath ? Access::publicValue(output) : QJsonValue(output), true)); }
    catch (const std::exception &) {
        try { writeBytes(reportPath + ".error.json", json(output, true)); }
        catch (const std::exception &) { qWarning("Local failure report could not be saved"); }
    }
}

int runDirectorRequest(QApplication &app, const QString &dataRoot, const QString &appRoot,
                       const QString &skillRoot, const QString &requestPath, const QString &reportPath) {
    const auto request = readJson(requestPath);
    const bool readinessOnly = request["readiness_only"].toBool();
    if (readinessOnly && request.size() != 1) throw Failure("线路核验请求只能包含 readiness_only");
    const bool prepareOnly = request["prepare_only"].toBool();
    const bool resuming = !request["resume_job_id"].toString().isEmpty();
    const auto queuedGenerationId = request["queued_generation_job_id"].toString();
    const bool drainGeneration = request.contains("queued_generation_job_id");
    const bool exportOnly = request["export_only"].toBool();
    const bool verifyReceiptOnly = request["verify_receipt_only"].toBool();
    const bool registerCandidates = request.contains("asset_candidates");
    const bool localReview = request.contains("export_current_review");
    if (localReview && (request.size() != 2 || request["export_current_review"] != true ||
        request["project_id"].toString().isEmpty()))
        throw Failure("本机审看版导出仅需 export_current_review=true 和 project_id");
    if (registerCandidates && (!prepareOnly || request.size() != 3 || request["project_id"].toString().isEmpty()))
        throw Failure("登记已导入候选仅需 prepare_only、project_id 和 asset_candidates");
    if (drainGeneration) {
        const QSet<QString> allowed{"queued_generation_job_id", "project_id", "timeout_seconds"};
        for (auto it = request.begin(); it != request.end(); ++it)
            if (!allowed.contains(it.key())) throw Failure("已排队视频只接受原任务号、项目和等待时限");
        if (queuedGenerationId.isEmpty() || request["project_id"].toString().isEmpty())
            throw Failure("后台执行已排队视频需原视频任务号和项目");
    }
    if (request.contains("attachment_files") && (resuming || prepareOnly || exportOnly || readinessOnly || !request["attachment_files"].isArray()))
        throw Failure("本地附件仅可随一条新导演消息提交");
    const auto attachmentFiles = request["attachment_files"].toArray();
    if (attachmentFiles.size() > 16) throw Failure("每轮最多添加 16 个本地附件");
    if (verifyReceiptOnly && (!resuming || exportOnly)) throw Failure("只核对回执需要指定已有导演任务");
    if (!readinessOnly && !exportOnly && !prepareOnly && !resuming && !drainGeneration && !localReview &&
        request["message"].toString().trimmed().isEmpty()) throw Failure("缺少本次用户消息");
    const auto seconds = request["timeout_seconds"].toInt(1800);
    if (seconds < 1 || seconds > 7200) throw Failure("运行等待时间需为1–7200秒");
    std::unique_ptr<QLockFile> runtimeLock;
    if (!exportOnly) {
        runtimeLock = lockDirectorRuntime(dataRoot);
        if (!runtimeLock) {
            const auto destination = QFileInfo::exists(reportPath) ? reportPath + ".blocked.json" : reportPath;
            DirectorReportFile blockedReport(destination);
            return blockedReport.save({{"state", "blocked"}, {"code", "DIRECTOR_RUNTIME_LOCKED"},
                {"error", "当前数据目录正在由导演台窗口或制作任务使用，请先结束原操作再重试"},
                {"network_calls", 0}, {"jobs_unchanged", true}}, true) ? 4 : 3;
        }
    }
    Store store(dataRoot);
    DirectorReportFile writer(reportPath);
    if (readinessOnly) return checkDirectorReadiness(app, store, writer);
    if (exportOnly) return exportStoredReport(store, request, writer);
    if (registerCandidates)
        return writer.save(prepareAssetCandidates(store, request["project_id"].toString(),
            request["asset_candidates"]), true) ? 0 : 3;
    if (localReview) {
        const auto projectId = request["project_id"].toString();
        Engine::assembleRoughCut(store, projectId);
        const auto project = store.get(projectId);
        const auto result = exportFilm(store, project, appRoot + "/tools/ffmpeg.exe", false,
            std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        return writer.save({{"state", "completed"}, {"project_id", project["id"]},
            {"revision", project["revision"]}, {"result", result}, {"network_calls", 0}}, true) ? 0 : 3;
    }
    std::unique_ptr<Engine> engine;
    QString projectId, agentId;
    QSet<QString> originalJobs;
    QElapsedTimer elapsed;
    elapsed.start();
    QTimer monitor;
    monitor.setInterval(250);
    int settledPolls = 0;
    Array transportTrace;
    auto report = [&](const QString &state, const QString &error = QString(), bool force = false) {
        if (!writer.due(force)) return true;
        try {
            auto snapshot = reportSnapshot(store, projectId, agentId, originalJobs, state,
                elapsed.elapsed() / 1000., error, transportTrace);
            if (drainGeneration) {
                snapshot.remove("agent_job_id");
                snapshot["generation_job_id"] = queuedGenerationId;
            }
            return writer.save(snapshot, force);
        } catch (const std::exception &failure) {
            writer.snapshotFailed({{"state", state}, {"project_id", projectId}, {"agent_job_id", agentId},
                {"elapsed_seconds", elapsed.elapsed() / 1000.}}, failure);
            return false;
        }
    };
    auto finish = [&](const QString &state, const QString &error, int code) {
        const bool saved = report(state, error, true);
        app.exit(saved ? code : 3);
    };
    auto prepareProject = [&] {
        Object patch;
        if (request.contains("source_file")) {
            const auto bytes = readBytes(request["source_file"].toString());
            if (bytes.size() > 300000) throw Failure("原稿需小于300KB");
            patch["source"] = QString::fromUtf8(bytes);
        }
        if (request["spec"].isObject()) patch["spec"] = request["spec"];

        auto project = projectId.isEmpty() ? store.create(request["title"].toString("导演制作测试")) : store.get(projectId);
        projectId = project["id"].toString();
        if (!patch.isEmpty()) store.save(projectId, project["revision"].toInt(), patch, "用户导入原稿与制作规格");
        for (const auto &value : store.jobs(projectId)) originalJobs.insert(value.toObject()["id"].toString());
    };
    if (prepareOnly && !resuming && request["project_id"].toString().isEmpty()) {
        prepareProject();
        return report("prepared", {}, true) ? 0 : 3;
    }

    CloudSession cloud(store);
    auto initializeEngine = [&] {
        engine = std::make_unique<Engine>(dataRoot, appRoot, skillRoot);
        engine->limitToProject(projectId);
    };
    auto startNew = [&](const Object &config) {
        const auto requiredOrchestration = request["required_orchestration"].toString();
        if (!requiredOrchestration.isEmpty() && config["orchestration"] != requiredOrchestration)
            throw Failure("当前账号尚未启用本次试产指定的导演编排，任务未提交");
        const auto modelLabel = config.isEmpty() ? store.setting("native-llm").value("model").toString("deepseek-flash")
            : config["model_label"].toString();
        Array attachments;
        const auto existingMedia = store.media(projectId);
        for (const auto &entry : attachmentFiles) {
            const auto file = entry.toObject();
            const auto path = file["path"].toString(), displayName = file["name"].toString();
            const QFileInfo info(path);
            if (!info.isFile() || info.size() < 1 || info.size() > 20 * 1024 * 1024 ||
                !QStringList{"png", "jpg", "jpeg", "webp"}.contains(info.suffix().toLower()) || displayName.trimmed().isEmpty() || displayName.size() > 180)
                throw Failure("附件需为已有的图片文件，且带有有效名称");
            const auto hash = QString::fromLatin1(QCryptographicHash::hash(readBytes(path), QCryptographicHash::Sha256).toHex());
            if (file["sha256"].toString().toLower() != hash) throw Failure("参考附件与原记录不一致，任务未提交");
            Object medium;
            for (const auto &value : existingMedia) {
                if (value.toObject()["sha256"] == hash && value.toObject()["name"] == displayName) { medium = value.toObject(); break; }
            }
            if (medium.isEmpty()) {
                auto metadata = probeMedia(path, appRoot + "/tools/ffmpeg.exe");
                if (metadata["kind"] != "image") throw Failure("参考附件未通过图片解码");
                metadata["name"] = displayName;
                medium = store.ingest(projectId, path, metadata);
            }
            attachments.append(medium["id"]);
        }
        initializeEngine();
        const auto job = engine->startAgent(projectId, request["message"].toString(), modelLabel, attachments, config["orchestration"].toString(),
            false, {}, config.value(WorkspacePermissions::capability) == WorkspacePermissions::capabilityVersion);
        agentId = job["id"].toString();
        report("running", {}, true);
        monitor.start();
    };
    QObject::connect(&monitor, &QTimer::timeout, &app, [&] {
        if (elapsed.elapsed() >= seconds * 1000LL) {
            for (const auto &value : store.jobs(projectId)) {
                const auto job = value.toObject();
                if (!originalJobs.contains(job["id"].toString()) && QStringList{"queued", "running"}.contains(job["status"].toString()))
                    engine->cancel(job["id"].toString());
            }
            finish("timeout", "本轮等待已停止，任务和原服务编号保留", 2);
            return;
        }
        if (agentId.isEmpty()) return;
        bool active = false, failed = false;
        for (const auto &value : store.jobs(projectId)) {
            const auto job = value.toObject();
            if (!verifyReceiptOnly && request["wait_media"].toBool(true) && job["kind"] != "agent" && QStringList{"queued", "running"}.contains(job["status"].toString()))
                originalJobs.remove(job["id"].toString());
            if (originalJobs.contains(job["id"].toString())) continue;
            if (!request["wait_media"].toBool(true) && job["id"] != agentId) continue;
            active = active || QStringList{"queued", "running"}.contains(job["status"].toString());
            failed = failed || QStringList{"unknown", "failed", "cancelled"}.contains(job["status"].toString());
        }
        settledPolls = active ? 0 : settledPolls + 1;
        report(active ? "running" : failed ? "needs_attention" : "settling");
        if (settledPolls >= 4) finish(failed ? "needs_attention" : "completed", {}, failed ? 1 : 0);
    });
    QObject::connect(&cloud, &CloudSession::transportEvent, &app, [&](const QString &path, const QString &event, int status) {
        transportTrace.append(Object{{"path", path}, {"event", event}, {"status", status}, {"seconds", elapsed.elapsed() / 1000.}});
        if (transportTrace.size() > 100) transportTrace.removeFirst();
        if (agentId.isEmpty()) report(path == "/api/desktop/director/config" ? "checking_director_config" : "authenticating");
    });
    transportTrace.append(Object{{"event", "refresh_call"}, {"seconds", elapsed.elapsed() / 1000.}});
    report("authenticating");
    QTimer::singleShot(0, &app, [&] { cloud.refresh(&app, [&](QJsonValue, const QString &error, int status) {
        transportTrace.append(Object{{"event", "refresh_callback"}, {"status", status}, {"seconds", elapsed.elapsed() / 1000.}});
        try {
            if (!error.isEmpty() || status != 200 || !cloud.signedIn()) throw Failure("登录会话验证失败 · " + error);
            const auto original = resuming ? resumeTarget(store, request, store.setting("canvas-session")["account_id"].toString()) : Object{};
            projectId = resuming ? original["project"].toString() : request["project_id"].toString();
            prepareProject();
            if (prepareOnly) { finish("prepared", {}, 0); return; }
            if (drainGeneration) {
                const auto original = store.job(queuedGenerationId);
                const auto prepared = original["payload"].toObject()["protected_media"].toObject();
                const auto session = store.setting("canvas-session");
                if (original["kind"] != "generation" || original["status"] != "queued" ||
                    original["project"] != projectId || prepared["output"] != "video" ||
                    prepared["account_id"] != session["account_id"] || prepared["identity_epoch"] != session["identity_epoch"] ||
                    original["submitted"].toBool() || original["protected_media_attempted"].toBool())
                    throw Failure("只能后台执行当前账号已入队且尚未派发的原视频任务");
                initializeEngine();
                engine->limitToJob(queuedGenerationId);
                agentId = queuedGenerationId;
                originalJobs.remove(queuedGenerationId);
                report("running", {}, true);
                monitor.start();
            } else if (resuming) {
                initializeEngine();
                agentId = original["id"].toString();
                if (verifyReceiptOnly) engine->limitToJob(agentId);
                engine->resume(agentId, verifyReceiptOnly);
                originalJobs.remove(agentId);
                report("running", {}, true);
                monitor.start();
            } else if (Engine::managedDirector(store)) {
                const auto localConfig = LocalDirectorTurn::selected(store) ? LocalDirectorTurn::configuration(store) : Object{};
                if (!localConfig.isEmpty() && localConfig.value("orchestration") != "harness-shared-v1") {
                    startNew(localConfig);
                    return;
                }
                report("checking_director_config", {}, true);
                cloud.request("GET", "/api/desktop/director/config", {}, &app,
                    [&, localConfig](QJsonValue value, QString configError, int configStatus) {
                        try {
                            if ((!configError.isEmpty() || configStatus != 200) && localConfig.isEmpty())
                                throw Failure("无法确认导演引擎配置 · " + configError);
                            if (localConfig.isEmpty()) {
                                startNew(ProjectBudget::validateDirectorConfig(value.toObject()));
                                return;
                            }
                            auto config = localConfig;
                            if (configError.isEmpty() && configStatus == 200 &&
                                value.toObject().value(WorkspacePermissions::capability) == WorkspacePermissions::capabilityVersion)
                                config[WorkspacePermissions::capability] = WorkspacePermissions::capabilityVersion;
                            startNew(config);
                        } catch (const std::exception &failure) {
                            finish("failed", QString::fromUtf8(failure.what()), 1);
                        }
                    });
            } else {
                startNew({});
            }
        } catch (const std::exception &failure) {
            finish("failed", QString::fromUtf8(failure.what()), 1);
        }
    }); });
    QTimer::singleShot(45000, &app, [&] {
        if (agentId.isEmpty()) finish("failed", "登录会话或导演引擎配置验证超时", 1);
    });
    return app.exec();
}

Array productionRunTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    auto rejected = [](const std::function<void()> &run) {
        bool failed = false; try { run(); } catch (const Failure &) { failed = true; }
        if (!failed) throw Failure("恢复校验未拒绝不匹配的原任务");
    };
    QTemporaryDir directory;
    Store store(directory.path());
    const auto project = store.create("CLI原任务恢复隔离");
    const auto pid = project["id"].toString();
    auto job = store.enqueue(pid, "agent", {{"text", "原始用户消息"}});
    job["protected_account_id"] = "owner";
    job["protected_pending_request"] = Object{{"run_id", job["id"]}, {"request_id", job["id"].toString() + "-8"}, {"seq", 8}};
    job["status"] = "unknown"; store.putJob(job);
    const Object request{{"project_id", pid}, {"resume_job_id", job["id"]}};
    const auto encryptedJobBody = [&] {
        const auto connection = uid("lock-readonly");
        QByteArray body;
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
            database.setDatabaseName(directory.path() + "/production.sqlite3");
            database.setConnectOptions("QSQLITE_OPEN_READONLY");
            if (!database.open()) throw Failure("无法只读核对锁回归原任务");
            QSqlQuery query(database);
            query.prepare("SELECT body FROM jobs WHERE id=?");
            query.addBindValue(job.value("id").toString());
            if (!query.exec() || !query.next()) throw Failure("锁回归原任务记录不存在");
            body = query.value(0).toByteArray();
            database.close();
        }
        QSqlDatabase::removeDatabase(connection);
        return body;
    };
    test("已有图片候选登记核对项目与原件，整批保存、可重跑且不确认采用", [&] {
        const auto fixture = store.create("本地资产候选隔离");
        const auto fixtureId = fixture["id"].toString();
        const auto imagePath = directory.path() + "/candidate.png";
        writeBytes(imagePath, QByteArray::fromBase64(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aT1sAAAAASUVORK5CYII="));
        const auto medium = store.ingest(fixtureId, imagePath, {{"name", "既有图"}, {"kind", "image"}});
        const auto before = store.save(fixtureId, fixture["revision"].toInt(),
            {{"assets", Array{Object{{"id", "prop"}, {"title", "道具"}, {"kind", "prop"},
                {"versions", Array{}}, {"adopted", ""}}}}}, "空候选");
        const Object pair{{"asset_id", "prop"}, {"media_id", medium["id"]}, {"sha256", medium["sha256"]}};
        auto bad = pair;
        bad["sha256"] = QString(64, '0');
        rejected([&] { prepareAssetCandidates(store, fixtureId, Array{bad}); });
        bad = pair;
        bad["asset_id"] = "missing";
        rejected([&] { prepareAssetCandidates(store, fixtureId, Array{pair, bad}); });
        if (store.get(fixtureId) != before) throw Failure("失败的登记留下部分记录");
        const auto first = prepareAssetCandidates(store, fixtureId, Array{pair});
        const auto second = prepareAssetCandidates(store, fixtureId, Array{pair});
        const auto current = store.get(fixtureId);
        const auto asset = current["assets"].toArray().first().toObject();
        if (first != second || first["network_calls"] != 0 || asset["versions"].toArray().size() != 1 ||
            !asset["adopted"].toString().isEmpty() || !current["reviews"].toArray().isEmpty())
            throw Failure("候选登记重复、改写资产选择或产生审查记录");
    });
    test("原生调度领取尚无供应商回执字段的新视频任务", [&] {
        QTemporaryDir dir;
        Store isolated(dir.path());
        const auto project = isolated.create("真实队列领取隔离");
        const auto projectId = project["id"].toString();
        const auto queued = isolated.enqueue(projectId, "generation",
            {{"protected_media", Object{{"output", "video"}}}});
        const auto jobId = queued["id"].toString();
        const auto audit = Access::testNetworkAudit();
        Engine engine(dir.path(), {}, {});
        engine.limitToJob(jobId);
        QEventLoop loop;
        QObject::connect(&engine, &Engine::changed, &loop, [&] { loop.quit(); });
        QTimer::singleShot(2000, &loop, &QEventLoop::quit);
        loop.exec();
        const auto scheduled = isolated.job(jobId);
        if (!scheduled.contains("started") || scheduled["status"] == "queued" ||
            Access::testNetworkAudit() != audit)
            throw Failure("未派发的原任务未被调度领取，或未配置的夹具触发网络");
    });
    test("制作CLI先取得与窗口相同的目录锁且不提前建立Store或Engine", [&] {
        const auto fresh = directory.path() + "/new-data-directory";
        auto first = lockDirectorRuntime(fresh);
        auto second = lockDirectorRuntime(fresh);
        if (!first || second || !QFileInfo::exists(fresh + "/native-director.lock") ||
            QFileInfo::exists(fresh + "/production.sqlite3"))
            throw Failure("制作目录互斥锁未在Store建立前生效");
        first.reset();
        auto restarted = lockDirectorRuntime(fresh);
        if (!restarted) throw Failure("正常释放后无法再次取得同一运行锁");
    });
    test("活动窗口运行锁拒绝制作导入准备和原任务恢复且原加密任务字节不变", [&] {
        auto running = job; running["status"] = "running"; store.putJob(running);
        const auto before = encryptedJobBody();
        const auto beforeProject = digest(store.get(pid));
        QLockFile owner(directory.path() + "/native-director.lock"); owner.setStaleLockTime(30000);
        if (!owner.tryLock(100)) throw Failure("无法建立模拟现有窗口的同路径运行锁");
        const auto audit = Access::testNetworkAudit();
        const QList<Object> requests{{{"message", "第二个制作请求"}}, {{"prepare_only", true}}, request};
        for (int i = 0; i < requests.size(); ++i) {
            const auto input = directory.path() + QString("/locked-%1-request.json").arg(i);
            const auto report = directory.path() + QString("/locked-%1-report.json").arg(i);
            writeBytes(input, json(requests[i]));
            if (runDirectorRequest(*qApp, directory.path(), {}, {}, input, report) != 4 ||
                readJson(report)["code"] != "DIRECTOR_RUNTIME_LOCKED" || readJson(report)["network_calls"] != 0)
                throw Failure("被锁定的制作CLI未在网络与任务构造前拒绝");
        }
        if (encryptedJobBody() != before || digest(store.get(pid)) != beforeProject || Access::testNetworkAudit() != audit)
            throw Failure("第二个制作CLI修改了活动任务或启动了网络");
        store.putJob(job);
    });
    test("两个实际制作CLI与导演动作共用同一运行锁且不会取消原Main", [&] {
        auto running = job; running["status"] = "running"; store.putJob(running);
        const auto before = encryptedJobBody();
        const auto input = directory.path() + "/process-lock-request.json";
        writeBytes(input, json(request));
        auto owner = lockDirectorRuntime(directory.path());
        if (!owner) throw Failure("无法建立制作进程共享锁");
        QList<std::shared_ptr<QProcess>> children;
        for (int i = 0; i < 2; ++i) {
            auto process = std::make_shared<QProcess>();
            process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
                arguments->flags |= CREATE_NO_WINDOW;
                arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
                arguments->startupInfo->wShowWindow = SW_HIDE;
            });
            process->start(QCoreApplication::applicationFilePath(), {"--run-director", "--self-test", "--data", directory.path(),
                "--request", input, "--report", directory.path() + QString("/process-lock-%1.json").arg(i)});
            children.append(process);
        }
        for (int i = 0; i < children.size(); ++i) {
            const auto process = children[i];
            if (!process->waitForFinished(15000)) { process->kill(); process->waitForFinished(); throw Failure("被锁定制作子进程未有界退出"); }
            if (process->exitStatus() != QProcess::NormalExit || process->exitCode() != 4 ||
                readJson(directory.path() + QString("/process-lock-%1.json").arg(i))["code"] != "DIRECTOR_RUNTIME_LOCKED")
                throw Failure("实际制作子进程未被已有目录锁拒绝");
        }
        QProcess actions;
        actions.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
            arguments->flags |= CREATE_NO_WINDOW; arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            arguments->startupInfo->wShowWindow = SW_HIDE;
        });
        const auto actionReport = directory.path() + "/process-action-lock.json";
        actions.start(QCoreApplication::applicationFilePath(), {"--director-actions", input, "--data", directory.path(), "--report", actionReport});
        if (!actions.waitForFinished(15000)) { actions.kill(); actions.waitForFinished(); throw Failure("被锁定导演动作未有界退出"); }
        if (actions.exitStatus() != QProcess::NormalExit || actions.exitCode() != 1 ||
            !readJson(actionReport)["error"].toString().contains("客户端正在运行") || encryptedJobBody() != before)
            throw Failure("导演动作没有遵守同一锁或改变了原Main");
        store.putJob(job);
    });
    test("运行锁只读导出并发保留原报告且崩溃残留锁可重新取得", [&] {
        const auto before = encryptedJobBody();
        auto owner = lockDirectorRuntime(directory.path());
        if (!owner) throw Failure("无法建立导出并发运行锁");
        const auto input = directory.path() + "/locked-export-request.json", report = directory.path() + "/locked-export-report.json";
        writeBytes(input, json(Object{{"export_only", true}, {"project_id", pid}, {"existing_job_id", job["id"]}}));
        if (runDirectorRequest(*qApp, directory.path(), {}, {}, input, report) != 0 || readJson(report)["network_calls"] != 0 ||
            encryptedJobBody() != before)
            throw Failure("并发只读导出被错误加锁或改变原任务");
        writeBytes(input, json(request));
        const auto previousReport = readBytes(report);
        if (runDirectorRequest(*qApp, directory.path(), {}, {}, input, report) != 4 || readBytes(report) != previousReport ||
            readJson(report + ".blocked.json")["code"] != "DIRECTOR_RUNTIME_LOCKED")
            throw Failure("锁冲突覆盖了已有完整报告");
        const auto lockPath = directory.path() + "/native-director.lock";
        const auto lockBytes = readBytes(lockPath);
        owner.reset();
        auto lines = lockBytes.split('\n'); lines[0] = "2147483647";
        writeBytes(lockPath, lines.join('\n'));
        QFile stale(lockPath);
        if (!stale.open(QIODevice::ReadWrite) || !stale.setFileTime(QDateTime::currentDateTime().addSecs(-60), QFileDevice::FileModificationTime))
            throw Failure("无法建立真实Qt格式崩溃残留锁");
        stale.close();
        auto restarted = lockDirectorRuntime(directory.path());
        if (!restarted || encryptedJobBody() != before) throw Failure("崩溃残留锁无法安全恢复或改变了原任务");
    });
    writeBytes(QCoreApplication::applicationDirPath() + "/acceptance/production-lock-tests.json",
        json(Object{{"schema", "production-runtime-lock-tests/1"}, {"checks", checks},
            {"network_audit", Access::testNetworkAudit()}, {"actual_project_accessed", false}}, true));
    test("CLI恢复定位原导演任务且保持原run请求与项目字节", [&] {
        const auto before = digest(store.job(job["id"].toString()));
        const auto projectBefore = digest(store.get(pid));
        const auto original = resumeTarget(store, request, "owner");
        if (original["id"] != job["id"] || original["protected_pending_request"] != job["protected_pending_request"] ||
            digest(store.job(job["id"].toString())) != before || digest(store.get(pid)) != projectBefore || store.jobs(pid).size() != 1)
            throw Failure("恢复定位修改了原请求或新建任务");
    });
    test("CLI恢复拒绝更换项目账号与消息正文", [&] {
        auto mismatch = request; mismatch["project_id"] = "other-project";
        rejected([&] { resumeTarget(store, mismatch, "owner"); });
        rejected([&] { resumeTarget(store, request, "other-owner"); });
        mismatch = request; mismatch["message"] = "替换原指令";
        rejected([&] { resumeTarget(store, mismatch, "owner"); });
        mismatch = request; mismatch["source_file"] = "changed-script";
        rejected([&] { resumeTarget(store, mismatch, "owner"); });
    });
    test("CLI恢复拒绝其他任务类型与缺少原请求的记录", [&] {
        auto other = store.enqueue(pid, "generation", {}); other["protected_account_id"] = "owner"; store.putJob(other);
        auto mismatch = request; mismatch["resume_job_id"] = other["id"];
        rejected([&] { resumeTarget(store, mismatch, "owner"); });
        auto missing = job; missing.remove("protected_pending_request"); store.putJob(missing);
        rejected([&] { resumeTarget(store, request, "owner"); });
        store.putJob(job);
    });
    test("原子文件写入失败提供实际Qt阶段且不泄露原始诊断到错误摘要", [&] {
        const auto blocked = directory.path() + "/blocked";
        writeBytes(blocked, "parent-is-a-file");
        try {
            writeBytes(blocked + "/report.json", "replacement");
            throw Failure("错误父目录仍写入成功");
        } catch (const FileWriteFailure &error) {
            if (error.diagnostic["stage"] != "directory" || !error.diagnostic["qt_error"].isNull() ||
                error.diagnostic["expected_bytes"] != 11 || QString::fromUtf8(error.what()).contains(blocked))
                throw Failure("父目录诊断缺少阶段或公开了原始路径");
        }
        const auto targetDirectory = directory.path() + "/directory-target";
        QDir().mkpath(targetDirectory);
        try {
            writeBytes(targetDirectory, "replacement");
            throw Failure("目录被替换为报告文件");
        } catch (const FileWriteFailure &error) {
            if (error.diagnostic["stage"] != "open" || !error.diagnostic["qt_error"].isDouble() ||
                error.diagnostic["qt_error"].toInt() == int(QFileDevice::NoError) ||
                error.diagnostic["qt_error_string"].toString().isEmpty())
                throw Failure("QSaveFile打开错误缺少实际Qt错误值或错误文本");
        }
    });
    test("报告进度节流并在终态强制原子保存", [&] {
        const auto report = directory.path() + "/throttled.json";
        int attempts = 0;
        DirectorReportFile writer(report, [&](const QString &path, const QByteArray &bytes) {
            ++attempts; writeBytes(path, bytes);
        });
        writer.save({{"state", "running"}});
        for (int i = 0; i < 20; ++i) writer.save({{"state", "running"}, {"iteration", i}});
        if (attempts != 1) throw Failure("一个进度周期重复保存完整报告");
        if (!writer.save({{"state", "completed"}}, true) || attempts != 2 || readJson(report)["state"] != "completed")
            throw Failure("终态报告被节流跳过");
    });
    test("瞬态报告替换失败仅有界重试且保留同一快照", [&] {
        const auto report = directory.path() + "/transient.json";
        writeBytes(report, json(Object{{"state", "old-valid"}}));
        int attempts = 0;
        QByteArray intended;
        DirectorReportFile writer(report, [&](const QString &path, const QByteArray &bytes) {
            ++attempts;
            if (intended.isEmpty()) intended = bytes;
            if (intended != bytes) throw Failure("重试改变了待保存快照");
            if (attempts < 3) throw FileWriteFailure({{"stage", "commit"}, {"qt_error", int(QFileDevice::RenameError)},
                {"qt_error_string", "injected transient atomic-replace failure"}});
            writeBytes(path, bytes);
        });
        if (!writer.save({{"state", "completed"}}, true) || attempts != 3 || readJson(report)["state"] != "completed")
            throw Failure("有界重试未恢复原快照");
    });
    test("Windows拒绝删除共享锁保留旧报告并记录实际原子提交错误", [&] {
        const auto report = directory.path() + "/locked-report.json";
        writeBytes(report, json(Object{{"state", "old-valid"}, {"marker", "keep-original"}}));
        const auto before = readBytes(report);
        const auto raw = CreateFileW(reinterpret_cast<const wchar_t *>(report.utf16()), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE) throw Failure("无法建立禁止FILE_SHARE_DELETE的真实Windows文件锁");
        std::unique_ptr<void, decltype(&CloseHandle)> lock(raw, &CloseHandle);
        DirectorReportFile writer(report);
        if (writer.save({{"state", "completed"}, {"project_id", pid}, {"agent_job_id", job["id"]}}, true))
            throw Failure("禁止删除共享锁未阻止原子替换");
        const auto diagnostic = readJson(writer.diagnosticPath());
        const auto detail = diagnostic["diagnostic"].toObject();
        if (readBytes(report) != before || diagnostic["attempts"] != 3 || diagnostic["report_io_status"] != "failed" ||
            detail["stage"] != "commit" || detail["qt_error"].toInt() == int(QFileDevice::NoError) ||
            detail["qt_error_string"].toString().isEmpty() || writer.due(false))
            throw Failure("真实共享锁错误未保留旧文件、提交诊断或失败后的节流");
        lock.reset();
        if (!writer.save({{"state", "completed"}}, true) || readJson(report)["state"] != "completed" ||
            readJson(report)["report_io_status"] != "recovered" || readJson(writer.diagnosticPath())["report_io_status"] != "recovered")
            throw Failure("解除共享锁后未恢复终态报告");
    });
    test("全局错误回退保留已有完整报告并使用独立sidecar", [&] {
        const auto report = directory.path() + "/preserve-error.json";
        writeBytes(report, json(Object{{"state", "completed"}, {"project", store.get(pid)}}));
        const auto before = readBytes(report);
        writeReportFailure(report, Failure("本地报告保存受阻"));
        if (readBytes(report) != before || readJson(report + ".error.json")["error"] != "本地报告保存受阻")
            throw Failure("全局错误回退覆盖了完整原报告");
        const auto blocked = directory.path() + "/blocked-fallback.json";
        writeBytes(blocked, json(Object{{"state", "old-valid"}}));
        QDir().mkpath(blocked + ".error.json");
        writeReportFailure(blocked, Failure("sidecar同样受阻"));
        if (readJson(blocked)["state"] != "old-valid") throw Failure("sidecar失败波及原报告");
    });
    test("终态任务报告失败不改任务并可只读重新导出同一持久结果", [&] {
        auto completed = job;
        completed["status"] = "succeeded";
        completed["result"] = Object{{"summary", "持久制作已完成"}};
        store.putJob(completed);
        const auto beforeJob = digest(store.job(job["id"].toString()));
        const auto beforeProject = digest(store.get(pid));
        const auto beforeCount = store.jobs(pid).size();
        const auto report = directory.path() + "/export-persisted.json";
        writeBytes(report, json(Object{{"state", "running"}, {"marker", "old-snapshot"}}));
        const auto originalReport = readBytes(report);
        const auto raw = CreateFileW(reinterpret_cast<const wchar_t *>(report.utf16()), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE) throw Failure("无法建立导出报告共享锁");
        std::unique_ptr<void, decltype(&CloseHandle)> lock(raw, &CloseHandle);
        const Object exportRequest{{"export_only", true}, {"project_id", pid}, {"existing_job_id", job["id"]}};
        DirectorReportFile writer(report);
        if (exportStoredReport(store, exportRequest, writer) != 3 || readBytes(report) != originalReport ||
            readJson(writer.diagnosticPath())["state"] != "completed")
            throw Failure("报告失败错误改判制作终态或覆盖旧快照");
        lock.reset();
        const auto requestFile = directory.path() + "/export-request.json";
        writeBytes(requestFile, json(exportRequest));
        const auto networkBefore = Access::testNetworkAudit();
        if (runDirectorRequest(*qApp, directory.path(), {}, {}, requestFile, report) != 0 || readJson(report)["state"] != "completed" ||
            readJson(report)["network_calls"] != 0 || !readJson(report)["export_only"].toBool() ||
            digest(store.job(job["id"].toString())) != beforeJob || digest(store.get(pid)) != beforeProject ||
            store.jobs(pid).size() != beforeCount || Access::testNetworkAudit() != networkBefore)
            throw Failure("重新导出启动、重投或修改了已持久任务");
        auto invalid = exportRequest; invalid["project_id"] = "foreign-project";
        rejected([&] { exportStoredReport(store, invalid, writer); });
        invalid = exportRequest; invalid["message"] = "重新创作";
        rejected([&] { exportStoredReport(store, invalid, writer); });
        auto running = completed; running["status"] = "running"; store.putJob(running);
        const auto runningBefore = digest(store.job(job["id"].toString()));
        if (runDirectorRequest(*qApp, directory.path(), {}, {}, requestFile, report) != 0 || readJson(report)["state"] != "running" ||
            digest(store.job(job["id"].toString())) != runningBefore)
            throw Failure("只读导出运行中任务改变了任务状态");
        store.putJob(job);
    });
    return checks;
}
