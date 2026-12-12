#include "engine.h"
#include "native-protected-media.h"
#include "native-protected-generation.h"
#include "native-protected-director.h"
#include "local-director-media.h"
#include "local-director-turn.h"
#include "model-selection.h"
#include "direction-review.h"
#include "production-input-review.h"
#include "direction-trial.h"
#include "video-submission.h"
#include "image-production.h"
#include "canvas.h"
#include <QtGui/QImageReader>
#include <numeric>
#include <windows.h>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object find(const Array &items, const QString &id) {
    for (const auto &value : items) if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
QString ratio(int width, int height) {
    need(width > 0 && height > 0, "项目像素尺寸必须为正数");
    const auto divisor = std::gcd(width, height);
    return QString("%1:%2").arg(width / divisor).arg(height / divisor);
}
bool roundedVideoAspect(const QString &aspect, int width, int height) {
    // Only named common formats allow at most one long-edge pixel of rounding, never nearest-ratio selection.
    static const struct { const char *name; int width; int height; } formats[] = {
        {"16:9", 16, 9}, {"9:16", 9, 16}, {"4:3", 4, 3}, {"3:4", 3, 4},
        {"3:2", 3, 2}, {"2:3", 2, 3}, {"1:1", 1, 1}
    };
    for (const auto &format : formats) {
        if (aspect != QLatin1String(format.name)) continue;
        if ((width > height && format.width < format.height) ||
            (width < height && format.width > format.height)) return false;
        const qint64 numerator = qMax(format.width, format.height), denominator = qMin(format.width, format.height);
        return qAbs(qint64(qMax(width, height)) * denominator - qint64(qMin(width, height)) * numerator) <= denominator;
    }
    return false;
}
QString fileSha(const QString &path, const Cancel &cancel) {
    QFile file(path);
    need(file.open(QIODevice::ReadOnly), "无法读取已归档原件");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        need(!cancel || !cancel->load(), "媒体归档核对已停止");
        hash.addData(file.read(4 * 1024 * 1024));
        need(file.error() == QFileDevice::NoError, "已归档原件读取失败");
    }
    return QString::fromLatin1(hash.result().toHex());
}
Array executableModels(Store &store, const Cancel &cancel = {}, const ProtectedMedia::Transport &transport = {}) {
    auto models = ProtectedMedia::cachedCatalog(store);
    if (models.isEmpty() && (!QCoreApplication::instance() || QThread::currentThread() != QCoreApplication::instance()->thread()))
        models = ProtectedMedia::catalog(store, cancel, transport);
    Array configured;
    for (const auto &value : models) if (value.toObject()["configured"].toBool()) configured.append(value);
    return configured;
}
int imageRouteRank(const Object &model) {
    const auto id = model["id"].toString();
    if (id.contains("minimax-h3-image")) return 0;
    if (id.contains("image25")) return 1;
    if (id.contains("nano-banana-21")) return 2;
    if (id.contains("nano-banana")) return 3;
    return 4;
}
Object chooseImage(const Array &models, const QString &purpose, const QString &requested = {}) {
    Array choices, defaults;
    for (const auto &value : models) {
        const auto model = value.toObject();
        if (!requested.isEmpty() && model["id"] == requested) {
            need(model["output"] == "image" && model["configured"].toBool(), "所选路线不是当前已配置图像模型");
            need(!Engine::retiredImageRoute(model), "所选图像线路已停用");
            return model;
        }
        if (model["output"] != "image") continue;
        if (Engine::retiredImageRoute(model)) continue;
        choices.append(model);
        if (model["default_for"] == purpose || model["default_for"].toArray().contains(purpose)) defaults.append(model);
    }
    need(requested.isEmpty(), "所选图像路线未配置，请从当前图像目录选择实际线路");
    const auto &usable = defaults.isEmpty() ? choices : defaults;
    need(!usable.isEmpty(), "当前用途没有可用的图像模型");
    const auto best = std::min_element(usable.begin(), usable.end(), [](const auto &left, const auto &right) {
        return imageRouteRank(left.toObject()) < imageRouteRank(right.toObject());
    });
    return (*best).toObject();
}
Object choosePreset(const Object &model, const Object &plan, bool required = true) {
    const auto spec = plan["project_spec"].toObject(), options = plan["generation"].toObject();
    const bool video = plan["purpose"] == "video";
    const auto aspect = plan["purpose"] == "asset" ? options["content_ratio"].toString(options["aspect_ratio"].toString("1:1")) :
        ratio(spec["width"].toInt(), spec["height"].toInt());
    const auto size = QString::number(qMin(spec["width"].toInt(), spec["height"].toInt())) + "p";
    Array compatible, rounded;
    for (const auto &value : model["presets"].toArray()) {
        const auto preset = value.toObject();
        const bool exact = preset["aspect_ratio"] == aspect;
        if (!exact && (!video || preset["id"].toString().trimmed().isEmpty() ||
            !roundedVideoAspect(preset["aspect_ratio"].toString(), spec["width"].toInt(), spec["height"].toInt()))) continue;
        if (!video || preset["size"] == size ||
            (preset["width"] == spec["width"] && preset["height"] == spec["height"])) {
            if (exact) compatible.append(preset); else rounded.append(preset);
        }
    }
    if (compatible.isEmpty()) compatible = rounded;
    for (const auto &value : compatible)
        if (!plan["preset"].toString().isEmpty() && value.toObject()["id"] == plan["preset"]) return value.toObject();
    for (const auto &value : compatible) {
        const auto preset = value.toObject();
        if (preset["default_for"] == plan["purpose"] || preset["default_for"].toArray().contains(plan["purpose"])) return preset;
    }
    if (!compatible.isEmpty()) return compatible.first().toObject();
    if (!required) return {};
    throw Failure("当前模型没有与项目尺寸和画幅相符的预设，请核对服务目录和项目设置");
}
Array referenceBasis(const Object &plan) {
    Array result;
    for (const auto &value : plan["references"].toArray()) {
        const auto reference = value.toObject(), medium = reference["media"].toObject();
        result.append(Object{{"role", reference["role"]}, {"id", medium["id"]}, {"sha256", medium["sha256"]}});
    }
    return result;
}
void fullDecode(const QString &ffmpeg, const QString &file, const Cancel &cancel) {
    QProcess process;
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) { arguments->flags |= CREATE_NO_WINDOW; });
    process.start(ffmpeg, {"-v", "error", "-xerror", "-i", file, "-f", "null", "-"});
    need(process.waitForStarted(10000), "媒体解码检查无法启动");
    QElapsedTimer deadline;
    deadline.start();
    while (!process.waitForFinished(50)) {
        if ((cancel && cancel->load()) || deadline.elapsed() >= 300000) {
            process.kill(); process.waitForFinished(5000);
            throw Failure("媒体解码检查已停止，原文件与任务编号已保留");
        }
    }
    need(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && process.readAllStandardError().trimmed().isEmpty(),
         "实际媒体完整解码失败，已保留原文件供核对");
}
}

Object ProtectedGeneration::imageRoute(const Array &models, const Object &plan) {
    Array available;
    for (const auto &value : models) if (value.toObject()["configured"].toBool()) available.append(value);
    if (available.isEmpty()) return {};
    const auto model = chooseImage(available, plan["purpose"].toString(), plan["generation"].toObject()["provider_model"].toString());
    return {{"model_route", model["id"]}, {"preset", choosePreset(model, plan)["id"]}};
}

bool ProtectedGeneration::supportsVideoSpec(const Object &model, const Object &spec) {
    if (spec["width"].toInt() <= 0 || spec["height"].toInt() <= 0) return false;
    return !choosePreset(model, {{"purpose", "video"}, {"project_spec", spec}}, false).isEmpty();
}

Object ProtectedGeneration::bindVideoRoute(Object &plan, const Object &project, const Array &models) {
    const auto route = ModelSelection::resolveRoute(project, models);
    const auto model = find(models, route);
    need(!model.isEmpty(), "视频模型目录尚未就绪，请按当前实际线路准备审查");
    plan["model_route"] = route; plan["model_label"] = model["name"];
    plan["project_spec"] = project["spec"]; plan["media_type"] = "video";
    plan["mode"] = plan["references"].toArray().isEmpty() ? "text" : "reference";
#if FBWX_DEVELOPER_BUILD
    if (model["configured"].toBool()) plan["preset"] = choosePreset(model, plan)["id"];
    else if (route == "director-video") {
        const auto spec = project["spec"].toObject();
        plan["preset"] = ratio(spec["width"].toInt(), spec["height"].toInt());
    } else if (route == "comfy-video") plan["preset"] = "";
    else {
        const auto spec = project["spec"].toObject();
        Object preset;
        for (const auto &value : model["presets"].toArray()) {
            const auto candidate = value.toObject();
            if (candidate["aspect_ratio"] == ratio(spec["width"].toInt(), spec["height"].toInt()) &&
                candidate["size"] == QString::number(qMin(spec["width"].toInt(), spec["height"].toInt())) + "p") preset = candidate;
        }
        need(!preset.isEmpty(), "所选视频线路没有当前项目尺寸与画幅的预设");
        plan["preset"] = preset["id"];
    }
#else
    plan["preset"] = choosePreset(model, plan)["id"];
#endif
    plan["video_model_selection"] = ModelSelection::state(project);
    if (plan["video_model_selection"].toObject()["family"] == "sd2.5") {
        const double editedDuration = plan["duration"].toDouble();
        if (editedDuration > 30)
            throw ServiceFailure("SD2.5 单次最长生成 30 秒，请按原创作意图拆分为连续镜头。", 422, false,
                {{"code", "VIDEO_PREPARATION_REQUIRED"}, {"target_id", plan["target_id"]}});
        if (editedDuration > 0) plan["generation_seconds"] = qMax(4, int(std::ceil(editedDuration)));
    }
    return model;
}

Object Engine::enqueueProtectedGeneration(Store &store, const QString &pid, const QString &target,
                                          const QString &purpose, bool automatic, const QString &originAgentJob) {
    if (purpose == "storyboard") store.requireStoryboardImageProduction();
    if (automatic) store.requireAutomaticProduction(store.get(pid), target, purpose,
        purpose == "video" ? Array{target} : Array{});
    auto plan = prepareGeneration(store, pid, target, purpose);
    const auto models = executableModels(store, {}, protectedMediaTransport_);
    Object model;
    if (purpose == "video") model = ProtectedGeneration::bindVideoRoute(plan, store.get(pid), models);
    else model = chooseImage(models, purpose, plan["generation"].toObject()["provider_model"].toString());
    need(!model.isEmpty(), "媒体模型目录尚未就绪，请稍后重试");
    plan["media_type"] = purpose == "video" ? "video" : "image";
    plan["automatic_director"] = automatic;
    plan["model_route"] = model["id"];
    plan["model_label"] = model["name"];
    plan["output_name"] = find(store.get(pid)[purpose == "asset" ? "assets" : "shots"].toArray(), target)["title"].toString(target);
    if (purpose == "video") {
        plan["video_model_selection"] = ModelSelection::state(store.get(pid));
        plan["video_submission_mode"] = "direct";
    } else plan["preset"] = choosePreset(model, plan)["id"];
    const auto local = LocalDirectorTurn::selected(store) ? LocalDirectorMedia::binding(store, model["id"].toString()) : Object{};
    if (automatic && purpose == "video") plan["production_input_review"] = requireCachedProductionInputReview(store, plan);
    plan.remove("sha256"); plan["sha256"] = digest(plan);
    auto prepared = ProtectedMedia::prepare(pid, plan, model["id"].toString());
    const auto session = store.setting("canvas-session");
    prepared["identity_epoch"] = session["identity_epoch"];
    prepared["account_id"] = session["account_id"];
    Object payload{{"plan", plan}, {"protected_media", prepared}};
    if (!local.isEmpty()) payload["local_media"] = local;
    return store.enqueue(pid, "generation", payload, originAgentJob);
}

Object Engine::generateProtected(Store &store, Object &job, const Cancel &cancel, const Progress &progress) {
    auto payload = job["payload"].toObject(), plan = payload["plan"].toObject();
    const auto pid = job["project"].toString(), target = plan["target_id"].toString(), purpose = plan["purpose"].toString();
    const auto ids = plan["shot_ids"].toArray();
    const bool local = LocalDirectorMedia::isLocal(job);
    const auto archived = ProtectedMedia::archivedResult(store, job, cancel);
    if (!archived.isEmpty()) {
        need(store.setting("canvas-session")["account_id"] == job.value("protected_media_account_id"), "请登录原账号后恢复媒体任务");
        ProtectedMedia::acknowledge(store, job, cancel, protectedMediaTransport_);
        return archived;
    }
    auto currentInput = [&] {
        const auto project = store.get(pid);
        if (plan["automatic_director"].toBool())
            store.requireAutomaticProduction(project, target,
                plan["media_type"] == "video" ? "video" : purpose, ids);
        const auto spec = project["spec"].toObject(), oldSpec = plan["project_spec"].toObject();
        if (purpose == "video" || purpose == "storyboard" || plan["media_type"] == "video")
            for (const auto key : {"width", "height", "fps"})
                need(!oldSpec.contains(key) || oldSpec[key] == spec[key], "项目制作规格已修改，请按当前规格重新排产");
        if (plan["canvas"].toBool()) {
            need(digest(CanvasCore::snapshot(store.canvas(pid)["document"].toObject(), target)) == plan["canvas_basis"], "画布输入已修改，本次生成未提交");
            if (plan["media_type"] == "video") need(canvasShotIds(store, pid, target) == ids, "视频分组已修改，请按当前分组重新准备");
        } else {
            const auto fresh = prepareGeneration(store, pid, target, purpose);
            if (purpose == "video") need(fresh["basis"] == plan["basis"] && fresh["prompt"] == plan["prompt"], "导演设计或生成正文已修改，本次生成未提交");
            else need(fresh["creative_basis"] == plan["creative_basis"] && referenceBasis(fresh) == referenceBasis(plan), "图像设定或参考已修改，本次生成未提交");
        }
        if (plan["media_type"] == "video" && !ids.isEmpty()) {
            ModelSelection::requireRoute(project, plan["model_route"].toString(), executableModels(store));
            store.requireStoryboardReviews(project, ids);
        }
    };
    auto currentReview = [&] {
        if (job["submitted"].toBool() || job["protected_media_attempted"].toBool() || job["status"] == "unknown") return;
        currentInput();
        if (ProductionInputReview::storyboardImage(store, plan)) store.requireStoryboardImageProduction();
        if (ProductionInputReview::required(plan)) {
            auto currentPlan = plan; currentPlan["review_model_catalog"] = canvasModels(store);
            const auto input = ProductionInputReview::input(store, currentPlan, ffmpeg(), cancel);
            // 同样策略：输入审查仅作记录与披露，真实 needs_revision 才拦。
            const auto reviewState = ProductionInputReview::state(store, input);
            if (reviewState["status"] == "needs_revision")
                need(false, "实际输入内容审查需修订 · " + QString::fromUtf8(json(reviewState)));
            if (reviewState["status"] != "passed" || plan["production_input_review"].toObject()["request_basis"] != input["request_basis"]) {
                plan["production_input_review_unavailable"] = Object{{"status", reviewState["status"]},
                    {"disclosure", "输入审查未完成或依据已变化，按用户已确认的批次继续"}};
                if (local) {
                    plan.remove("sha256"); plan["sha256"] = digest(plan);
                    payload["plan"] = plan; job["payload"] = payload;
                    store.putJob(job);
                }
            }
        }
    };
    if (!job["submitted"].toBool() && !job["protected_media_attempted"].toBool() && job["status"] != "unknown") {
        VideoSubmission::authorizeRequest(store, job);
        if (ProductionInputReview::storyboardImage(store, plan)) store.requireStoryboardImageProduction();
        currentInput();
        if (plan["media_type"] == "video" && !ids.isEmpty()) {
            Object review;
            try { review = requireDirectionReview(store, pid, ids, cancel, target, job["id"].toString()); }
            catch (const ServiceFailure &failure) {
                ProtectedDirector::mergeUsage(job, failure.diagnostic["service_usage"].toArray());
                store.putJob(job);
                throw;
            }
            ProtectedDirector::mergeUsage(job, review["service_usage"].toArray());
            auto receipt = plan["direction_review"].toObject();
            for (auto it = review.begin(); it != review.end(); ++it) receipt[it.key()] = it.value();
            plan["direction_review"] = receipt;
            if (review.contains("production_trial")) plan["production_trial"] = review["production_trial"];
            plan.remove("sha256"); plan["sha256"] = digest(plan);
            payload["plan"] = plan; job["payload"] = payload;
            store.putJob(job);
        }
        if (!local && ProductionInputReview::required(plan)) {
            plan["production_input_review"] = requireProductionInputReview(store, pid, plan, job, cancel);
            plan.remove("sha256"); plan["sha256"] = digest(plan);
            payload["plan"] = plan; job["payload"] = payload; store.putJob(job);
        }
    }
    if (local) {
        currentReview();
        const auto items = LocalDirectorMedia::run(store, job, cancel, progress);
        const auto files = ingestProtectedCandidates(store, job, plan, items, cancel);
        need(!files.isEmpty() && files.size() == items.size(), "供应商原任务已返回，部分本机归档尚待恢复");
        return attachGenerationResults(store, job, plan, files, files.size() == 1);
    }
    Object result;
    try { result = ProtectedMedia::run(store, job, cancel, progress, protectedMediaTransport_, currentReview); }
    catch (...) {
        const auto failure = std::current_exception();
        try {
            const auto files = ingestProtectedCandidates(store, job, plan, job["protected_media_candidate_items"].toArray(), cancel);
            if (!files.isEmpty()) {
                job["partial_result"] = attachGenerationResults(store, job, plan, files,
                    job["protected_media_results"].toArray().size() == 1);
                store.putJob(job);
            }
        } catch (const std::exception &error) {
            job["partial_ingest_error"] = Access::publicText(QString::fromUtf8(error.what()));
            store.putJob(job);
        }
        std::rethrow_exception(failure);
    }
    const auto items = result["items"].isArray() ? result["items"].toArray() : Array{result};
    const auto files = ingestProtectedCandidates(store, job, plan, items, cancel);
    need(files.size() == items.size(), "本次服务返回的候选尚未完整归档，请沿原任务继续恢复");
    const auto delivered = attachGenerationResults(store, job, plan, files, items.size() == 1);
    ProtectedMedia::recordLocalDelivery(store, job, delivered, cancel);
    ProtectedMedia::acknowledge(store, job, cancel, protectedMediaTransport_);
    return delivered;
}

Array Engine::ingestProtectedCandidates(Store &store, Object &job, const Object &plan, const Array &items, const Cancel &cancel) {
    const auto pid = job["project"].toString(), target = plan["target_id"].toString();
    Array files;
    for (const auto &entry : items) {
        const auto result = entry.toObject();
        const auto remoteId = result["media_id"].toString();
        const auto retrieved = job["retrieved_media"].toObject()[remoteId].toObject();
        QString archivedOriginal;
        if (retrieved["source_sha256"] == result["sha256"] && !retrieved["media_id"].toString().isEmpty()) {
            const auto medium = store.medium(retrieved["media_id"].toString(), pid);
            const auto bytes = readBytes(store.mediaPath(medium["id"].toString(), pid));
            need(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == medium["sha256"],
                 "已归档媒体文件已改变，请核对本机原文件后沿原任务恢复");
            bool framingCurrent = true;
            if (medium["kind"] == "image" && plan["generation"].toObject()["letterbox"].toBool()) {
                const auto sourceId = medium["source_media_id"].toString(medium["id"].toString());
                const auto original = store.medium(sourceId, pid);
                const auto originalBytes = readBytes(store.mediaPath(sourceId, pid));
                need(original["sha256"] == result["sha256"] &&
                    QString::fromLatin1(QCryptographicHash::hash(originalBytes, QCryptographicHash::Sha256).toHex()) == result["sha256"],
                    "本地适配需要与服务候选摘要一致的原始图片");
                Object metadata;
                const auto expected = ImageProduction::frame(originalBytes, plan["generation"].toObject(), metadata);
                framingCurrent = QString::fromLatin1(QCryptographicHash::hash(expected, QCryptographicHash::Sha256).toHex()) == medium["sha256"];
                if (!framingCurrent) archivedOriginal = store.mediaPath(sourceId, pid);
            }
            if (framingCurrent) { files.append(medium); continue; }
        }
        const auto source = archivedOriginal.isEmpty() ? result["file"].toString() : archivedOriginal;
        QFile sourceFile(source);
        need(sourceFile.open(QIODevice::ReadOnly), "无法读取已下载的原始媒体");
        QCryptographicHash sourceHash(QCryptographicHash::Sha256);
        need(sourceHash.addData(&sourceFile) && QString::fromLatin1(sourceHash.result().toHex()) == result.value("sha256").toString(), "下载原件与服务交付摘要不一致");
        sourceFile.close();
        const auto extension = ProtectedGeneration::canonicalMediaSuffix(source);
        need(QStringList{"png", "jpg", "jpeg", "webp", "mp4", "mov", "mkv", "webm"}.contains(extension), "媒体服务交付了当前项目不支持的文件格式");
        const auto candidate = QString::number(result["candidate_index"].toInt(files.size()));
        const auto normalized = store.root() + "/work/" + job["id"].toString() + "-" + candidate + "." + extension;
        if (QFileInfo::exists(normalized)) need(QFile::remove(normalized), "原有媒体工作文件无法更新");
        need(QFile::copy(source, normalized), "下载媒体无法转存本机工作目录");
        auto metadata = probeMedia(normalized, ffmpeg(), cancel);
        need(metadata["kind"] == plan["media_type"], "实际媒体类型与本次制作目标不一致");
        fullDecode(ffmpeg(), normalized, cancel);
        metadata["server_media_id"] = result["media_id"];
        metadata["server_project_id"] = pid;
        metadata["server_owner_scope"] = job["protected_media_account_id"];
        metadata["server_candidate_index"] = result["candidate_index"].toInt(files.size());
        metadata["server_source_sha256"] = result["sha256"];
        const bool temporaryTransport = job["payload"].toObject()["protected_media"].toObject().value("transport_version").toInt(1) == 2;
        if (temporaryTransport) metadata["server_transport_version"] = 2;
        metadata["name"] = plan["output_name"].toString(target) + " · 候选 " + QString::number(files.size() + 1) + "." + extension;
        Object medium;
        for (const auto &value : store.media(pid)) {
            const auto existing = value.toObject();
            if (existing["server_media_id"] == result["media_id"] && existing["server_source_sha256"] == result["sha256"] &&
                existing["server_owner_scope"] == job["protected_media_account_id"]) {
                if (temporaryTransport) {
                    if (existing["server_transport_version"] != 2 || !QFileInfo::exists(store.mediaPath(existing["id"].toString(), pid))) continue;
                    need(fileSha(store.mediaPath(existing["id"].toString(), pid), cancel) == result["sha256"], "已归档原件发生变化，请核对本机原件后沿原任务恢复");
                }
                medium = existing; break;
            }
        }
        if (medium.isEmpty()) medium = store.ingest(pid, normalized, metadata);
        need(medium["sha256"] == result["sha256"], "本机媒体与服务交付摘要不一致");
        QFile::remove(normalized);
        if (plan["media_type"] == "image" && !plan["generation"].toObject().isEmpty()) {
            Object framedMetadata;
            const auto bytes = ImageProduction::frame(readBytes(store.mediaPath(medium["id"].toString(), pid)), plan["generation"].toObject(), framedMetadata);
            if (!framedMetadata.isEmpty()) {
                const auto framed = store.root() + "/work/" + job["id"].toString() + "-" + candidate + "-framed.png";
                writeBytes(framed, bytes);
                auto delivered = probeMedia(framed, ffmpeg(), cancel);
                for (auto it = framedMetadata.begin(); it != framedMetadata.end(); ++it) delivered[it.key()] = it.value();
                delivered["source_media_id"] = medium["id"];
                delivered["name"] = plan["output_name"].toString(target) + ".png";
                medium = store.ingest(pid, framed, delivered);
                QFile::remove(framed);
            }
        }
        auto archived = job["retrieved_media"].toObject();
        archived[remoteId] = Object{{"media_id", medium["id"]}, {"source_sha256", result["sha256"]}};
        job["retrieved_media"] = archived;
        store.putJob(job);
        files.append(medium);
    }
    return files;
}

Array Engine::repairAssetFraming(Store &store, const QString &pid, bool apply) {
    Array repairs;
    for (const auto &value : store.jobs(pid)) {
        auto job = value.toObject();
        const auto plan = job["payload"].toObject()["plan"].toObject();
        const auto options = plan["generation"].toObject();
        if (job["kind"] != "generation" || plan["purpose"] != "asset" || !options["letterbox"].toBool()) continue;
        const auto project = store.get(pid);
        const auto asset = find(project["assets"].toArray(), plan["target_id"].toString());
        if (asset.isEmpty() || asset["generation"] != plan["generation"]) continue;
        const auto fresh = prepareGeneration(store, pid, asset["id"].toString(), "asset");
        if (fresh["creative_basis"] != plan["creative_basis"]) continue;
        Array items;
        for (const auto &entry : job["protected_media_candidate_items"].toArray()) {
            const auto item = entry.toObject();
            const auto retrieved = job["retrieved_media"].toObject()[item["media_id"].toString()].toObject();
            if (retrieved["media_id"].toString().isEmpty()) continue;
            const auto delivered = store.medium(retrieved["media_id"].toString(), pid);
            const auto sourceId = delivered["source_media_id"].toString(delivered["id"].toString());
            const auto original = store.medium(sourceId, pid);
            const auto bytes = readBytes(store.mediaPath(sourceId, pid));
            need(original["sha256"] == item["sha256"] &&
                QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == item["sha256"],
                "本地适配原件与原生成回执不一致");
            Object framing;
            const auto framed = ImageProduction::frame(bytes, options, framing);
            const auto sha = QString::fromLatin1(QCryptographicHash::hash(framed, QCryptographicHash::Sha256).toHex());
            if (sha == delivered["sha256"]) continue;
            const auto size = QImage::fromData(framed).size();
            Object repair{{"job_id", job["id"]}, {"asset_id", asset["id"]}, {"old_media_id", delivered["id"]},
                {"source_media_id", sourceId}, {"sha256", sha}, {"width", size.width()}, {"height", size.height()},
                {"framing", framing}, {"applied", apply}};
            repairs.append(repair); items.append(item);
        }
        if (apply && !items.isEmpty()) {
            const auto files = ingestProtectedCandidates(store, job, plan, items, {});
            const auto result = attachGenerationResults(store, job, plan, files, false);
            auto history = job["local_framing_repairs"].toArray(); history.append(result);
            job["local_framing_repairs"] = history; store.putJob(job);
        }
    }
    return repairs;
}
