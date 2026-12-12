#include "canvas.h"
#include "engine.h"
#include "direction-review.h"
#include "canvas-providers.h"
#include "model-selection.h"
#include "native-protected-media.h"
#include "local-director-media.h"
#include "local-director-turn.h"
#include "native-protected-generation.h"
#include <cmath>
namespace {
void need(bool ok, QString message) {
    if (!ok)
        throw Failure(message);
}
} // namespace
bool isVideoGeneration(const Object &job) {
    const auto payload = job["payload"].toObject(), plan = payload["plan"].toObject();
    return job["kind"] == "generation" &&
        (plan["media_type"] == "video" || plan["purpose"] == "video" ||
         payload["canvas_provider"].toObject()["output"] == "video" || payload.contains("wan_api"));
}
QByteArray CanvasCore::preserveMask(const QByteArray &generated, const QString &sourceFile,
                                    const QString &maskFile) {
    auto source = QImage(sourceFile).convertToFormat(QImage::Format_ARGB32),
         mask = QImage(maskFile).convertToFormat(QImage::Format_ARGB32),
         result = QImage::fromData(generated).convertToFormat(QImage::Format_ARGB32);
    need(!source.isNull() && !mask.isNull() && !result.isNull() && source.size() == mask.size() &&
             source.size() == result.size(),
         "局部重绘结果尺寸不一致；原始生成结果已保存到素材库");
    for (int y = 0; y < result.height(); ++y) {
        auto out = reinterpret_cast<QRgb *>(result.scanLine(y));
        auto original = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        auto coverage = reinterpret_cast<const QRgb *>(mask.constScanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            int a = qAlpha(coverage[x]);
            if (a == 255)
                out[x] = original[x];
            else if (a) {
                auto p = out[x], s = original[x];
                out[x] = qRgba((qRed(s) * a + qRed(p) * (255 - a) + 127) / 255,
                               (qGreen(s) * a + qGreen(p) * (255 - a) + 127) / 255,
                               (qBlue(s) * a + qBlue(p) * (255 - a) + 127) / 255,
                               (qAlpha(s) * a + qAlpha(p) * (255 - a) + 127) / 255);
            }
        }
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    need(result.save(&buffer, "PNG"), "局部重绘合成保存失败");
    return bytes;
}
Array Engine::canvasModels(Store &store) const {
    Array models;
#if !FBWX_DEVELOPER_BUILD
    const auto catalog = ProtectedMedia::cachedCatalog(store);
    for (const auto &value : catalog) {
        const auto model = value.toObject();
        if (!model["configured"].toBool()) continue;
        if (retiredImageRoute(model)) continue; // KIE 图像线路已停用
        models.append(model);
    }
    return models;
#endif
    for(auto v:CanvasProviders::models(appRoot_)){
        auto source=v.toObject();Object safe;
        for(auto key:{"id","name","output","family","model_family","presets","formats","seconds","max_references","capabilities","price_cny","default_for"})safe[key]=source[key];
        safe["name"]=Access::publicText(safe["name"].toString());models.append(safe);
    }
    auto image = store.setting("image-api"), video = store.setting("wan-api");
    if (image["enabled"].toBool())
        models.append(Object{{"id", "director-image"},
                             {"name", image["model"].toString("导演图像服务")},
                             {"output", "image"},
                             {"presets", Array{Object{{"id", image["size"].toString("auto")},
                                                      {"label", image["size"].toString("自动尺寸")}}}},
                             {"formats", Array{"provider"}}});
    if (video["enabled"].toBool()) {
        Array presets;
        for (auto ratio : {"16:9", "9:16", "1:1", "4:3", "3:4"})
            presets.append(Object{{"id", ratio},
                                  {"label", QString(ratio) + " · " + video["resolution"].toString("720p")}});
        models.append(Object{{"id", "director-video"},
                             {"name", video["model"].toString("导演视频服务")},
                             {"output", "video"},
                             {"presets", presets},
                             {"formats", Array{"provider"}}});
    }
    for (auto type : {"image", "video"}) {
        auto config = store.setting(QString(type) == "video" ? "generation" : "generation-asset");
        if (!config.isEmpty())
            models.append(Object{{"id", QString("comfy-") + type},
                                 {"name", QString(type) == "video" ? "本地视频工作流" : "本地图像工作流"},
                                 {"output", type},
                                 {"presets", Array{Object{{"id", ""}, {"label", "工作流规格"}}}},
                                 {"formats", Array{"provider"}}});
    }
    return models;
}
Array Engine::canvasShotIds(Store &store, const QString &pid, const QString &id) const {
    const auto project = store.get(pid);
    const auto node = CanvasCore::node(store.canvas(pid)["document"].toObject(), id);
    const auto data = node["data"].toObject();
    Array ids;
    for (const auto &shot : data["shot_ids"].toArray()) if (!ids.contains(shot)) ids.append(shot);
    if (!data["shot_id"].toString().isEmpty() && !ids.contains(data["shot_id"])) ids.append(data["shot_id"]);
    for (const auto &value : project["bible"].toObject()["generation_groups"].toArray()) {
        const auto group = value.toObject();
        if (group["video_canvas_node"] != id && group["id"] != id) continue;
        for (const auto &shot : group["shots"].toArray()) if (!ids.contains(shot)) ids.append(shot);
        for (const auto &shot : group["shot_ids"].toArray()) if (!ids.contains(shot)) ids.append(shot);
    }
    return ids;
}
Object Engine::prepareCanvas(Store &store, const QString &pid, const QString &id) const {
    auto state = store.canvas(pid), doc = state["document"].toObject(), node = CanvasCore::node(doc, id),
         data = node["data"].toObject();
    need(node["type"] == "image" || node["type"] == "video", "请选择图像或视频生成节点");
    QStringList prompts;
    Array references;
    QSet<QString> visited, mediaSeen;
    auto mapping = state["local_media"].toObject();
    std::function<void(QString)> collect = [&](QString nid) {
        if (visited.contains(nid))
            return;
        visited.insert(nid);
        auto n = CanvasCore::node(doc, nid);
        auto d = n["data"].toObject();
        for (auto edge : doc["edges"].toArray()) {
            auto e = edge.toObject();
            if (e["target"] != nid)
                continue;
            auto source = CanvasCore::node(doc, e["source"].toString());
            auto sourceData = source["data"].toObject();
            if (source["type"] == "prompt")
                collect(e["source"].toString());
            else {
                auto alias = sourceData["media"].toObject()["id"].toString();
                need(!alias.isEmpty() && mapping.contains(alias), "有参考节点尚未关联本机媒体");
                auto mid = mapping[alias].toString();
                auto roles = e["reference_roles"].toArray();
                if (roles.isEmpty()) roles.append("general");
                const Object binding{{"source_node_id", source["id"]}, {"target_node_id", nid}, {"roles", roles},
                    {"name", sourceData["name"]}, {"note", sourceData["note"]}, {"entity_id", sourceData["entity_id"]},
                    {"entity_ids", sourceData["entity_ids"]}, {"asset_id", sourceData["asset_id"]}, {"asset_ids", sourceData["asset_ids"]}};
                if (!mediaSeen.contains(mid)) {
                    references.append(Object{{"role", roles.first()}, {"roles", roles},
                                             {"source_node_id", source["id"]}, {"name", sourceData["name"]},
                                             {"note", sourceData["note"]}, {"entity_ids", sourceData["entity_ids"].toArray()},
                                             {"source_bindings", Array{binding}},
                                             {"media", store.medium(mid, pid)}});
                    mediaSeen.insert(mid);
                } else {
                    for (int index = 0; index < references.size(); ++index) {
                        auto reference = references[index].toObject();
                        if (reference["media"].toObject()["id"] != mid) continue;
                        auto allRoles = reference["roles"].toArray(), bindings = reference["source_bindings"].toArray();
                        for (const auto &role : roles) if (!allRoles.contains(role)) allRoles.append(role);
                        bindings.append(binding); reference["roles"] = allRoles; reference["source_bindings"] = bindings;
                        references[index] = reference;
                    }
                }
            }
        }
        if (!d["text"].toString().trimmed().isEmpty())
            prompts << d["text"].toString().trimmed();
    };
    CanvasCore::validate(doc);
    collect(id);
    need(!prompts.isEmpty(), "请先填写创作提示或连接提示词节点");
    auto mode = data["generation_mode"].toString("auto");
    // Older canvas nodes (and some director tool calls) still use legacy
    // vocabulary such as "image_to_video". The service accepts the current
    // enum only, so normalize legacy values before building the submission.
    if (mode == "image_to_video" || mode == "i2v") {
        bool frameRoles = false;
        for (const auto &value : references) {
            const auto reference = value.toObject();
            for (const auto &role : reference["roles"].toArray())
                if (role == "first_frame" || role == "last_frame") frameRoles = true;
            if (reference["role"] == "first_frame" || reference["role"] == "last_frame") frameRoles = true;
        }
        mode = frameRoles ? "image" : "reference";
    } else if (mode == "text_to_video" || mode == "t2v") {
        mode = "text";
    } else if (mode == "reference_to_video" || mode == "r2v") {
        mode = "reference";
    }
    need(mode != "text" || references.isEmpty(), "文生模式不能连接参考素材");
    need(!QStringList{"image", "reference"}.contains(mode) || !references.isEmpty(),
         "当前生成方式需要参考素材");
    const auto models = canvasModels(store);
    Object selected;
    for (auto m : models)
        if (m.toObject()["id"] == data["provider_model"])
            selected = m.toObject();
    need(!selected.isEmpty() && selected["output"] == node["type"], "该节点尚未选择导演台已配置的生成工具");
    const bool wanVideo = node["type"] == "video" && ModelSelection::familyForRoute(selected["id"].toString(), models) == "wan3";
    if (wanVideo && mode == "image") {
        const bool supportsFrames = selected["capabilities"].toObject()["modes"].toArray().contains("image");
        need(!references.isEmpty() && references.size() <= (supportsFrames ? 2 : 1),
             supportsFrames ? "Wan3 图生模式需要一张首帧，可再接一张尾帧，按连接顺序绑定" : "当前 Wan3 线路仅声明单张首帧能力");
        for (int index = 0; index < references.size(); ++index) {
            auto reference = references[index].toObject();
            need(reference["media"].toObject()["kind"] == "image", "Wan3 首尾帧模式仅接受图片参考");
            reference["role"] = index == 0 ? "first_frame" : "last_frame";
            auto roles = reference["roles"].toArray();
            if (!roles.contains(reference["role"])) roles.prepend(reference["role"]);
            reference["roles"] = roles;
            references[index] = reference;
        }
    }
    auto basis = CanvasCore::snapshot(doc, id);
    Object plan{{"project_id", pid},
                {"target_id", id},
                {"output_name", data["name"].toString("生成结果")},
                {"purpose", "canvas"},
                {"media_type", node["type"]},
                {"canvas", true},
                {"canvas_basis", digest(basis)},
                {"canvas_revision", state["revision"]},
                {"prompt", prompts.join("\n\n")},
                {"references", references},
                {"duration", data["seconds"].toInt(5)},
                {"model_label", selected["name"]},
                {"estimated_cost_cny", selected["price_cny"]},
                {"model_route", selected["id"]},
                {"preset", data["preset"]},
                {"mode", mode}};
    if (data["video_prompt_rule_proof"].isObject()) plan["protected_rule_proof"] = data["video_prompt_rule_proof"];
    plan["shot_ids"] = canvasShotIds(store, pid, id);
    plan["storyboard_image"] = node["type"] == "image" &&
        (!plan["shot_ids"].toArray().isEmpty() || data["purpose"] == "storyboard");
    if (node["type"] == "video" && !plan["shot_ids"].toArray().isEmpty()) {
        const auto project = store.get(pid);
        ModelSelection::requireRoute(project, selected["id"].toString(), models);
        plan["video_model_selection"] = ModelSelection::state(project);
        need(data["video_prompt_selection_id"] == plan["video_model_selection"].toObject()["selection_id"],
             "当前视频节点尚未按设计阶段所选模型整理正文，请在导演聊天中重新保存当前模型请求");
        if (plan["video_model_selection"].toObject()["family"] != "wan3")
            need(data["video_prompt_basis"] == digest(basis), "视频节点正文或参考已修改，请按当前模型重新核对保存正文");
    }
    auto mask = data["edit_mask"].toObject();
    if (!mask.isEmpty()) {
        auto mid = mapping[mask["id"].toString()].toString();
        need(!mid.isEmpty(), "蒙版尚未关联本机素材");
        auto m = store.medium(mid, pid);
        need(m["width"].toInt() * qint64(m["height"].toInt()) <= 8000000, "局部重绘最多 800 万像素");
        need(references.size() == 1 && m["mime"] == "image/png", "局部重绘需要一张原图和 PNG 蒙版");
        auto source = references[0].toObject()["media"].toObject();
        need(source["width"] == m["width"] && source["height"] == m["height"], "原图与蒙版尺寸必须一致");
        plan["mask"] = m;
        plan["preserve_outside_mask"] = data["preserve_outside_mask"].toBool(true);
    }
    for(auto v:CanvasProviders::models(appRoot_))if(v.toObject()["id"]==selected["id"])
        plan["provider_plan"]=CanvasProviders::prepare(v.toObject(),node,references,plan["prompt"].toString());
    if (wanVideo &&
        (!plan["shot_ids"].toArray().isEmpty() || (Access::developmentBuild() && selected["id"] == "director-video"))) {
        need(data["seconds"].isDouble() && data["seconds"].toDouble() == std::floor(data["seconds"].toDouble()) &&
                 plan["duration"].toInt() >= 2 && plan["duration"].toInt() <= 30, "当前导演视频工具支持整数 2–30 秒");
        need(data["text"].toString().startsWith("【核心任务】") && data["text"].toString().contains("【情节概要】") &&
                 data["wan_prompt_basis"] == digest(CanvasCore::wanSnapshot(doc, id)),
             "请在导演对话中按当前节点与参考整理 Wan3 请求，save_wan3_prompt 的 target_id 可填写此视频节点编号");
#if FBWX_DEVELOPER_BUILD
        const auto skillHash = QString::fromLatin1(QCryptographicHash::hash(Rules(skillRoot_).wanSkill().toUtf8(), QCryptographicHash::Sha256).toHex());
#else
        const auto skillHash = data["video_prompt_rule_proof"].toObject()["wan_skill_hash"].toString();
        need(QRegularExpression("^[a-fA-F0-9]{64}$").match(skillHash).hasMatch(), "Wan3 请求尚无当前服务规则凭据");
#endif
        need(data["wan_skill_sha256"] == skillHash, "请按当前官方模板重新保存此视频节点的 Wan3 请求");
        int images = 0, videos = 0, audios = 0;
        for (const auto &reference : references) {
            const auto kind = reference.toObject()["media"].toObject()["kind"].toString();
            images += kind == "image";
            videos += kind == "video";
            audios += kind == "audio";
        }
        need(images <= 10 && videos <= 3 && audios <= 5, "Wan3 节点的参考数量超出此线路范围");
        plan["prompt_format"] = "wan3";
    }
    plan["sha256"] = digest(plan);
    return plan;
}
Object Engine::prepareCanvasForQueue(Store &store, const QString &pid, const QString &id, bool manual) {
    auto plan = prepareCanvas(store, pid, id);
    const auto nodeData = CanvasCore::node(store.canvas(pid)["document"].toObject(), id)["data"].toObject();
    if (plan["media_type"] == "image" && (!canvasShotIds(store, pid, id).isEmpty() || nodeData["purpose"] == "storyboard"))
        store.requireStoryboardImageProduction();
    const auto project = store.get(pid);
    const bool unbound = plan["shot_ids"].toArray().isEmpty();
    const bool standalone = plan["media_type"] == "video" && unbound && nodeData["standalone_clip"].toBool();
    const bool manualNode = manual && unbound;
    plan["automatic_director"] = !manual && !standalone;
    plan["source"] = manualNode ? "manual_canvas" : standalone ? "standalone_canvas" : "director";
    plan["project_spec"] = project["spec"];
    if (plan["media_type"] == "video" && !manualNode && !standalone) {
        const auto selected = ModelSelection::state(project);
        ModelSelection::requireRoute(project, plan["model_route"].toString(), canvasModels(store));
        need(project["shots"].toArray().isEmpty() || !plan["shot_ids"].toArray().isEmpty(),
             "导演视频节点尚未关联本项目摄影镜头或制作组，请先保存真实镜号关联");
        const auto data = CanvasCore::node(store.canvas(pid)["document"].toObject(), id)["data"].toObject();
        need(data["video_prompt_selection_id"] == selected["selection_id"], "请先按当前所选模型保存此导演节点的生成正文");
        if (selected["family"] == "wan3")
            need(data["wan_prompt_basis"] == digest(CanvasCore::wanSnapshot(store.canvas(pid)["document"].toObject(), id)),
                 "导演节点的正文或参考已修改，请按当前Wan3规则重新核对保存");
        else need(data["video_prompt_basis"] == plan["canvas_basis"], "导演节点的正文或参考已修改，请按当前模型重新核对保存");
        plan["video_model_selection"] = selected;
#if !FBWX_DEVELOPER_BUILD
        const auto proof = plan["protected_rule_proof"].toObject();
        need(proof["selection_id"] == selected["selection_id"] && proof["family"] == selected["family"] && proof["coverage"].toBool(),
             "此导演节点尚未具备当前模型的受保护规则凭据");
#endif
    }
    if (plan["media_type"] == "video") {
        if (!manual && !standalone)
            store.requireAutomaticProduction(store.get(pid), id, "video", plan["shot_ids"].toArray());
        else store.requireStoryboardReviews(store.get(pid), plan["shot_ids"].toArray());
        plan["direction_review"] = DirectionReview::snapshot(store.get(pid), plan["shot_ids"].toArray());
        if (!manual && !standalone) plan["production_input_review"] = requireCachedProductionInputReview(store, plan);
        plan.remove("sha256");
        plan["sha256"] = digest(plan);
    }
    return plan;
}
Object Engine::enqueueCanvas(Store &store, const QString &pid, const QString &id, bool manual, const QString &originAgentJob) {
    auto plan = prepareCanvasForQueue(store, pid, id, manual);
    if (plan["media_type"] == "video") plan["video_submission_mode"] = "direct";
    plan.remove("sha256");
    plan["sha256"] = digest(plan);
    Object payload{{"plan", plan}};
    auto route = plan["model_route"].toString();
#if !FBWX_DEVELOPER_BUILD
    auto prepared = ProtectedMedia::prepare(pid, plan, route);
    const auto session = store.setting("canvas-session");
    prepared["identity_epoch"] = session["identity_epoch"];
    prepared["account_id"] = session["account_id"];
    payload["protected_media"] = prepared;
    if (LocalDirectorTurn::selected(store)) {
        const auto local = LocalDirectorMedia::binding(store, route);
        if (!local.isEmpty()) payload["local_media"] = local;
    }
    auto job = store.enqueue(pid, "generation", payload, originAgentJob);
    emit changed(pid);
    return job;
#else
    Object nativeModel;for(auto v:CanvasProviders::models(appRoot_))if(v.toObject()["id"]==route)nativeModel=v.toObject();
    if(!nativeModel.isEmpty())payload["canvas_provider"]=nativeModel;
    else if (route == "director-image") {
        auto config = store.setting("image-api");
        need(QFileInfo::exists(credentialPath("image")), "导演台图像凭据尚未配置");
        if (!plan["preset"].toString().isEmpty())
            config["size"] = plan["preset"];
        payload["image_api"] = config;
    } else if (route == "director-video") {
        auto config = store.setting("wan-api");
        need(QFileInfo::exists(credentialPath("wan")) || !wanCredential(store).isEmpty(), "导演台视频凭据尚未配置");
        auto mode = plan["mode"].toString();
        config["mode"] = mode == "text"                           ? "t2v"
                         : mode == "image"                        ? "i2v"
                         : mode == "reference"                    ? "r2v"
                         : plan["references"].toArray().isEmpty() ? "t2v"
                                                                  : "r2v";
        if (!plan["preset"].toString().isEmpty())
            config["aspect_ratio"] = plan["preset"];
        Object parameters;
        for (const auto key : {"model", "mode", "resolution", "aspect_ratio", "generate_audio"})
            if (config.contains(key)) parameters[key] = config[key];
        plan["review_parameters"] = parameters;
        plan.remove("sha256"); plan["sha256"] = digest(plan); payload["plan"] = plan;
        payload["wan_api"] = config;
    } else {
        need(!plan.contains("mask"), "当前本地工作流没有绑定蒙版槽位");
        payload["profile"] = store.setting(plan["media_type"] == "video" ? "generation" : "generation-asset");
    }
    auto job = store.enqueue(pid, "generation", payload, originAgentJob);
    emit changed(pid);
    return job;
#endif
}
Object Engine::enqueueCanvasBatch(Store &store, const QString &pid, const QStringList &ids, bool manual, const QString &originAgentJob) {
    need(!ids.isEmpty() && ids.size() <= 100, "请选择 1–100 个画布视频节点");
    Array items;
    QSet<QString> seen;
    int queued = 0, reused = 0, rejected = 0;
    for (const auto &id : ids) {
        if (seen.contains(id))
            continue;
        seen.insert(id);
        auto existing = [&]() -> Object {
            for (const auto &value : store.jobs(pid)) {
                const auto job = value.toObject(), plan = job["payload"].toObject()["plan"].toObject();
                if (plan["canvas"].toBool() && plan["target_id"] == id && isVideoGeneration(job) &&
                    QStringList{"queued", "running", "unknown"}.contains(job["status"].toString()))
                    return job;
            }
            return {};
        };
        Object job = existing();
        QString error;
        bool created = false;
        if (job.isEmpty()) {
            try {
                need(CanvasCore::node(store.canvas(pid)["document"].toObject(), id)["type"] == "video",
                     "批量视频排产需要实际的视频节点");
                job = enqueueCanvas(store, pid, id, manual, originAgentJob);
                created = true;
            } catch (const std::exception &failure) {
                job = existing();
                error = Access::publicText(QString::fromUtf8(failure.what()));
            }
        }
        Object item{{"node_id", id}};
        if (job.isEmpty()) {
            ++rejected;
            item["status"] = "rejected";
            item["error"] = error;
        } else {
            if (created) ++queued;
            else ++reused;
            const auto plan = job["payload"].toObject()["plan"].toObject();
            item["status"] = created ? "queued" : "existing";
            item["job_id"] = job["id"];
            item["job_status"] = job["status"];
            item["model_label"] = plan["model_label"];
            item["duration"] = plan["duration"];
        }
        items.append(item);
    }
    return {{"items", items}, {"queued", queued}, {"reused", reused}, {"rejected", rejected}};
}
Object Engine::retryGeneration(const QString &id) {
    Store store(dataRoot_);
    const auto previous = store.job(id);
    need(previous["kind"] == "generation" &&
         QStringList{"failed", "cancelled"}.contains(previous["status"].toString()) &&
         !previous["submitted"].toBool(), "请先找回或核对已经提交的原任务结果");
    const auto plan = previous["payload"].toObject()["plan"].toObject();
    const auto pid = previous["project"].toString(), target = plan["target_id"].toString();
    auto job = plan["canvas"].toBool() ? enqueueCanvas(store, pid, target)
        : enqueueGeneration(store, pid, target, plan["purpose"].toString());
    job["retry_of"] = id;
    store.putJob(job);
    return job;
}
