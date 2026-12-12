#include "production-input-review.h"
#include "direction-review.h"
#include "direction-design.h"
#include "native-protected-director.h"
#include "native-protected-generation.h"
#include "canvas.h"
#include "access.h"
#include <QtGui/QImageReader>
#include <algorithm>
#include <cmath>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object find(const Array &items, const QString &id) {
    for (const auto &value : items) if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
QString sha(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
QJsonValue purified(const QJsonValue &value) {
    if (value.isArray()) {
        Array output;
        for (const auto &item : value.toArray()) output.append(purified(item));
        return output;
    }
    if (!value.isObject()) return value;
    Object output;
    const auto object = value.toObject();
    for (auto field = object.begin(); field != object.end(); ++field) {
        if (QStringList{"review", "reviews", "direction_review", "production_input_review", "service_usage",
            "versions", "adopted", "production_status", "generation_status", "generation_job_id", "last_job_id"}.contains(field.key())) continue;
        output[field.key()] = purified(field.value());
    }
    return output;
}
QJsonValue substantive(const QJsonValue &value) {
    if (value.isArray()) {
        Array output;
        for (const auto &item : value.toArray()) output.append(substantive(item));
        return output;
    }
    if (!value.isObject()) return value;
    Object output;
    const auto object = value.toObject();
    for (auto field = object.begin(); field != object.end(); ++field) {
        if (QStringList{"request_basis", "image_url"}.contains(field.key())) continue;
        output[field.key()] = substantive(field.value());
    }
    return output;
}
Object preview(const QString &file, const QString &id, const Object &source, qsizetype &budget) {
    const auto bytes = readBytes(file);
    need(sha(bytes) == source["sha256"], "实际输入审查原件与已归档SHA不符");
    QImageReader reader(file);
    reader.setAutoTransform(true);
    const auto original = reader.size();
    need(original.isValid() && qint64(original.width()) * original.height() <= 64000000,
         "实际参考图超过6400万像素或无法解码");
    reader.setScaledSize(original.width() > 1280 || original.height() > 1280
        ? original.scaled(1280, 1280, Qt::KeepAspectRatio) : original);
    auto image = reader.read();
    need(!image.isNull(), "实际参考图无法读取像素");
    QByteArray encoded;
    int quality = 85;
    do {
        encoded.clear(); QBuffer buffer(&encoded); buffer.open(QIODevice::WriteOnly);
        need(image.save(&buffer, "JPEG", quality), "审查预览无法编码");
        if (encoded.size() <= 512 * 1024) break;
        if (quality > 55) quality -= 15;
        else image = image.scaled(image.size() * .8, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    } while (image.width() > 64 && image.height() > 64);
    const auto imageUrl = "data:image/jpeg;base64," + QString::fromLatin1(encoded.toBase64());
    need(encoded.size() <= 512 * 1024 && budget + imageUrl.toUtf8().size() <= 4 * 1024 * 1024,
         "实际输入图片审查预览超过4MiB总预算，请缩小本次审查组");
    budget += imageUrl.toUtf8().size();
    return {{"id", id}, {"media_id", source["id"]}, {"source_sha256", source["sha256"]},
        {"original_width", original.width()}, {"original_height", original.height()}, {"original_bytes", bytes.size()},
        {"width", image.width()}, {"height", image.height()}, {"preview_bytes", encoded.size()},
        {"preview_sha256", sha(encoded)}, {"image_url", imageUrl},
        {"transform", Object{{"method", "contain_resize"}, {"max_edge", 1280}, {"format", "jpeg"},
            {"quality", quality}, {"auto_orientation", true}, {"original_preserved", true}}}};
}
Array referenceAssociations(const Object &project, const Object &document, const Object &mapping,
                            const QString &mediaId, const QString &sourceNode) {
    Array associations;
    for (const auto &value : project["assets"].toArray()) {
        const auto asset = value.toObject();
        for (const auto &version : asset["versions"].toArray()) {
            if (version.toObject()["media_id"] != mediaId) continue;
            associations.append(Object{{"asset_id", asset["id"]}, {"entity_id", asset["entity_id"]},
                {"title", asset["title"]}, {"kind", asset["kind"]}, {"description", asset["description"]}});
            break;
        }
    }
    for (const auto &value : document["nodes"].toArray()) {
        const auto node = value.toObject(), data = node["data"].toObject();
        const auto alias = data["media"].toObject()["id"].toString();
        if (node["id"] != sourceNode && mapping[alias] != mediaId) continue;
        Object item{{"source_node_id", node["id"]}};
        for (const auto key : {"name", "note", "entity_id", "entity_ids", "asset_id", "asset_ids", "description"})
            if (data.contains(key)) item[key] = data[key];
        associations.append(item);
    }
    return associations;
}
Object previousShot(const Object &project, const Object &plan) {
    const auto ids = plan["shot_ids"].toArray();
    if (ids.isEmpty()) return {};
    const auto shots = DirectionDesign::orderedShots(project, false);
    int first = int(shots.size());
    for (int index = 0; index < shots.size(); ++index) if (ids.contains(shots[index].toObject()["id"])) first = qMin(first, index);
    if (first <= 0 || first >= shots.size()) return {};
    return shots[first - 1].toObject();
}
Array predecessorSources(Store &store, const Object &project, const Object &plan) {
    const auto prior = previousShot(project, plan)["id"].toString();
    if (prior.isEmpty()) return {};
    Array result;
    auto append = [&](const QString &mediaId, double out, const QString &origin) {
        if (mediaId.isEmpty()) return;
        const auto medium = store.medium(mediaId, project["id"].toString());
        if (medium["kind"] != "video") return;
        need(qIsFinite(out) && out > 0 && out <= medium["duration"].toDouble() + .001,
             "前段采用出点不在实际视频范围内，请修复采用区间");
        result.append(Object{{"shot_id", prior}, {"media_id", mediaId}, {"source_sha256", medium["sha256"]},
            {"actual_out_seconds", out}, {"adoption_source", origin}});
    };
    for (const auto &value : project["timeline"].toArray()) {
        const auto clip = value.toObject();
        if (clip["track"] == "video" && clip["shot_id"] == prior)
            append(clip["media_id"].toString(), clip["out"].toDouble(), "timeline");
    }
    if (!result.isEmpty()) return result;
    for (const auto &value : project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray()) {
        const auto clip = value.toObject(), binding = clip["source_binding"].toObject();
        if (clip["shot_id"] == prior && !binding.isEmpty())
            append(binding["media_id"].toString(), binding["out"].toDouble(), "edit_plan_source_binding");
    }
    if (!result.isEmpty()) return result;
    for (const auto &value : project["assets"].toArray()) {
        const auto asset = value.toObject();
        if (asset["shot_id"] != prior) continue;
        const auto version = find(asset["versions"].toArray(), asset["adopted"].toString());
        if (version.isEmpty()) continue;
        const auto medium = store.medium(version["media_id"].toString(), project["id"].toString());
        append(medium["id"].toString(), version["out"].toDouble(medium["duration"].toDouble()), "adopted_asset");
    }
    // A generated canvas group can be reused without first being assembled into the timeline.
    if (result.isEmpty()) {
        const auto canvas = store.canvas(project["id"].toString()), doc = canvas["document"].toObject();
        for (const auto &value : project["bible"].toObject()["generation_groups"].toArray()) {
            const auto group = value.toObject();
            auto groupShots = group["shot_ids"].toArray();
            if (groupShots.isEmpty()) groupShots = group["shots"].toArray();
            if (!groupShots.contains(prior)) continue;
            const auto nodeId = group["video_canvas_node"].toString(group["id"].toString());
            const auto data = CanvasCore::node(doc, nodeId)["data"].toObject();
            const auto alias = data["media"].toObject()["id"].toString();
            const auto mid = canvas["local_media"].toObject()[alias].toString();
            if (!mid.isEmpty()) append(mid, store.medium(mid, project["id"].toString())["duration"].toDouble(), "canvas_group");
        }
    }
    return result;
}
Object predecessorBinding(Store &store, const Object &project, const Object &plan, const Array &sources) {
    const auto prior = previousShot(project, plan);
    if (prior.isEmpty()) return {{"status", "planned_boundary_only"}, {"candidates", Array{}}, {"reason", "当前范围前没有摄影镜，按当前设计核入点"}};
    if (!sources.isEmpty()) return {{"shot_id", prior["id"]}, {"status", "bound"}, {"candidates", Array{}}, {"reason", "使用已明确关联的实际原件与采用出点"}};
    QSet<QString> producerNodes;
    for (const auto &value : project["bible"].toObject()["generation_groups"].toArray()) {
        const auto group = value.toObject();
        if (group["shot_ids"].toArray().contains(prior["id"]) || group["shots"].toArray().contains(prior["id"]))
            producerNodes.insert(group["video_canvas_node"].toString(group["id"].toString()));
    }
    const auto canvas = store.canvas(project["id"].toString());
    Array candidates;
    QSet<QString> seen;
    auto append = [&](const QString &mid, const QString &node, const QString &origin) {
        if (mid.isEmpty() || seen.contains(mid)) return;
        const auto medium = store.medium(mid, project["id"].toString());
        if (medium["kind"] != "video") return;
        candidates.append(Object{{"media_id", mid}, {"source_sha256", medium["sha256"]}, {"source_node_id", node}, {"origin", origin}});
        seen.insert(mid);
    };
    for (const auto &value : canvas["document"].toObject()["nodes"].toArray()) {
        const auto node = value.toObject(), data = node["data"].toObject();
        if (!producerNodes.contains(data["generated_from"].toString())) continue;
        const auto alias = data["media"].toObject()["id"].toString();
        append(canvas["local_media"].toObject()[alias].toString(), node["id"].toString(), "canvas_candidate");
    }
    for (const auto &value : project["assets"].toArray()) {
        const auto asset = value.toObject(); if (asset["shot_id"] != prior["id"]) continue;
        for (const auto &version : asset["versions"].toArray()) append(version.toObject()["media_id"].toString(), {}, "asset_candidate");
    }
    return {{"shot_id", prior["id"]}, {"status", candidates.isEmpty() ? "planned_boundary_only" : "needs_adoption_binding"},
        {"reason", candidates.isEmpty() ? "前段尚无可用实际原片，按计划边界审查" : "前段已有未采用候选，当前未关联采用原件与实际出点。请按本镜真实接续职责判断是否需要前段状态，需复用时依已有真实选择补关联"},
        {"candidates", candidates}};
}
QJsonValue pointer(const Object &root, const QString &path) {
    if (!path.startsWith('/')) return QJsonValue(QJsonValue::Undefined);
    const bool predecessorStatus = path == "/predecessor_binding/status";
    const auto first = path.mid(1).section('/', 0, 0);
    if (!QStringList{"design", "request", "group", "available_entities", "predecessor_observations", "predecessor_binding", "reference_images", "shot_ids", "execution_policy"}.contains(first))
        return QJsonValue(QJsonValue::Undefined);
    QJsonValue value = root;
    for (auto part : path.mid(1).split('/')) {
        part.replace("~1", "/"); part.replace("~0", "~");
        if (part == "status" && !predecessorStatus) return QJsonValue(QJsonValue::Undefined);
        if (QStringList{"review", "reviews", "conclusion", "conclusions", "service_usage", "image_url", "checks", "verdict",
            "direction_review", "production_input_review", "content_review", "__proto__", "constructor", "prototype"}.contains(part)) return QJsonValue(QJsonValue::Undefined);
        if (value.isObject()) value = value.toObject().value(part);
        else if (value.isArray()) {
            if (!QRegularExpression("^(0|[1-9][0-9]*)$").match(part).hasMatch()) return QJsonValue(QJsonValue::Undefined);
            bool valid = false; const auto index = part.toInt(&valid); const auto array = value.toArray();
            if (!valid || index < 0 || index >= array.size()) return QJsonValue(QJsonValue::Undefined);
            value = array[index];
        } else return QJsonValue(QJsonValue::Undefined);
    }
    if (predecessorStatus && (!value.isString() || !QStringList{
        "first_input", "planned_boundary_only", "needs_adoption_binding", "bound"}.contains(value.toString())))
        return QJsonValue(QJsonValue::Undefined);
    return value;
}
bool evidenceValid(const Object &input, const Array &evidence) {
    if (evidence.isEmpty()) return false;
    for (const auto &entry : evidence) {
        const auto item = entry.toObject();
        const auto value = pointer(input, item["path"].toString());
        if (value.isUndefined() || value.isNull()) return false;
        const auto imageId = item["image_id"].toString();
        if (!imageId.isEmpty()) {
            auto picture = value.toObject();
            if (picture["id"] != imageId || picture["image_url"].toString().isEmpty()) return false;
        } else if (value.isString()) {
            const auto quote = item["quote"].toString();
            if (quote.isEmpty() || !value.toString().contains(quote)) return false;
            if (item["path"] == "/predecessor_binding/status" && quote != value.toString()) return false;
        } else if (value.isArray()) {
            if (!value.toArray().isEmpty()) return false;
        } else if (!value.isDouble() && !value.isBool()) return false;
    }
    return true;
}
QString cacheKey(Store &store, const Object &input) {
    return "production-input-review-" + digest(Array{store.setting("canvas-session")["account_id"], input["project_id"], input["target_id"], input["request_basis"]});
}
bool budgetRetryReady(Store &store, const Object &record, const Object &input) {
    const auto diagnostic = record["diagnostic"].toObject();
    const bool budgetRejected = diagnostic["status"] == "unverified" && diagnostic["error_status"].toInt() == 402 &&
        (diagnostic["http_status"].toInt() == 402 || diagnostic["http_status"].toInt() == 503);
    if (record["status"] != "unverified" || diagnostic["dispatch_state"] != "not_dispatched" ||
        !budgetRejected || diagnostic["uncertain"].toBool() ||
        !QStringList{"API_BUDGET_REQUIRED", "API_BUDGET_EXCEEDED"}.contains(diagnostic["code"].toString()) ||
        !diagnostic["service_usage"].toArray().isEmpty()) return false;
    // Legacy cap refusals are safe to retry only when they prove that nothing was
    // dispatched. Fee recording no longer depends on a project budget revision.
    const auto owner = store.setting("canvas-session")["account_id"].toString();
    return !owner.isEmpty() && record["owner"] == owner && record["input"] == input;
}
}

QString ProductionInputReview::protocol() { return "production-input-review/1"; }
Array ProductionInputReview::requiredChecks() {
    return {"source_alignment", "reference_identity", "reference_roles", "prompt_consistency", "action_performance",
        "spatial_camera", "timing_handoff", "model_feasibility"};
}
bool ProductionInputReview::required(const Object &plan) {
    // 用户原则：不自动跑审查也不用审查拦路；需要时由用户/导演显式发起。
    Q_UNUSED(plan);
    return false;
}
bool ProductionInputReview::storyboardImage(Store &store, const Object &plan) {
    if (plan["purpose"] == "storyboard" || plan["storyboard_image"].toBool()) return true;
    if (!plan["canvas"].toBool() || plan["media_type"] != "image") return false;
    const auto data = CanvasCore::node(store.canvas(plan["project_id"].toString())["document"].toObject(),
        plan["target_id"].toString())["data"].toObject();
    return data["purpose"] == "storyboard" || !data["shot_id"].toString().isEmpty() || !data["shot_ids"].toArray().isEmpty() ||
        !plan["shot_ids"].toArray().isEmpty();
}
QString ProductionInputReview::basis(const Object &input) { return digest(substantive(input)); }

Object ProductionInputReview::input(Store &store, const Object &plan, const QString &ffmpeg, const Cancel &cancel) {
    const auto pid = plan["project_id"].toString(), target = plan["target_id"].toString();
    need(!pid.isEmpty() && !target.isEmpty() && !plan["prompt"].toString().trimmed().isEmpty(), "实际请求缺少项目、目标或完整正文");
    const auto project = store.get(pid), canvas = store.canvas(pid), doc = canvas["document"].toObject();
    const auto mapping = canvas["local_media"].toObject();
    auto ids = plan["shot_ids"].toArray();
    if (ids.isEmpty() && plan["purpose"] == "video") ids.append(target);
    auto design = DirectionReview::input(project, ids);
    Object group;
    const auto groups = project["bible"].toObject()["generation_groups"].toArray();
    for (int index = 0; index < groups.size(); ++index) {
        const auto current = groups[index].toObject();
        bool matches = current["id"] == target || current["video_canvas_node"] == target;
        for (const auto &id : ids) matches = matches || current["shots"].toArray().contains(id) || current["shot_ids"].toArray().contains(id);
        if (!matches) continue;
        group["current"] = purified(current);
        if (index > 0) group["previous_plan"] = purified(groups[index - 1]);
        if (index + 1 < groups.size()) group["next_plan"] = purified(groups[index + 1]);
        break;
    }
    Array references, pictures;
    qsizetype imageBudget = 0;
    need(plan["references"].toArray().size() <= 16, "实际输入审查一次最多16份参考，请按真实制作组拆分");
    for (const auto &value : plan["references"].toArray()) {
        need(!cancel || !cancel->load(), "实际输入审查已停止");
        const auto original = value.toObject(), medium = original["media"].toObject();
        const auto mid = medium["id"].toString();
        Object item;
        for (const auto key : {"role", "roles", "source_node_id", "name", "note", "title", "asset_id", "asset_ids", "entity_id", "entity_ids", "source_bindings"})
            if (original.contains(key)) item[key] = original[key];
        for (const auto key : {"role", "source_node_id", "name", "note"}) item[key] = item[key].toString();
        item["index"] = references.size() + 1; item["media_id"] = mid;
        item["source_sha256"] = medium["sha256"]; item["kind"] = medium["kind"];
        if (medium["kind"] != "image") item["observation_scope"] = "metadata_only";
        item["width"] = medium["width"]; item["height"] = medium["height"];
        if (item["name"].toString().isEmpty()) item["name"] = medium["name"].toString();
        if (!item.contains("roles")) item["roles"] = Array{original["role"]};
        const auto associations = referenceAssociations(project, doc, mapping, mid, original["source_node_id"].toString());
        item["source_associations"] = associations;
        Array entityIds = item["entity_ids"].toArray();
        for (const auto &association : associations) {
            const auto data = association.toObject();
            if (!data["entity_id"].toString().isEmpty() && !entityIds.contains(data["entity_id"])) entityIds.append(data["entity_id"]);
            for (const auto &id : data["entity_ids"].toArray()) if (!entityIds.contains(id)) entityIds.append(id);
        }
        item["entity_ids"] = entityIds;
        references.append(purified(item));
        const auto file = store.mediaPath(mid, pid);
        if (medium["kind"] == "image") {
            auto picture = preview(file, "reference-" + QString::number(references.size()), medium, imageBudget);
            picture["reference_index"] = references.size(); pictures.append(picture);
        } else need(sha(readBytes(file)) == medium["sha256"], "实际参考媒体SHA已变化");
    }
    Object model{{"route", plan["model_route"]}, {"label", plan["model_label"]}};
    for (const auto &value : plan["review_model_catalog"].toArray()) {
        const auto item = value.toObject(); if (item["id"] != plan["model_route"]) continue;
        for (const auto key : {"family", "capabilities", "seconds", "max_references", "presets"})
            if (item.contains(key)) model[key] = item[key];
    }
    Array predecessors;
    auto predecessorPlan = plan; predecessorPlan["shot_ids"] = ids;
    const auto sources = predecessorSources(store, project, predecessorPlan);
    for (const auto &value : sources) {
        auto source = value.toObject();
        const auto mid = source["media_id"].toString(), file = store.mediaPath(mid, pid);
        need(sha(readBytes(file)) == source["source_sha256"], "前段实际原件SHA已变化");
        const auto cache = "production-input-frame-" + digest(source);
        auto frame = store.setting(cache);
        if (frame.isEmpty()) {
            try {
                const auto medium = store.medium(mid, pid);
                const double out = source["actual_out_seconds"].toDouble();
                const double sampleTime = qMax(0., out - 2. / qMax(1., medium["fps"].toDouble(30)));
                QTemporaryDir temporary;
                const auto observation = sampleMedia(file, ffmpeg, temporary.path(), Object{{"start", 0}, {"end", out}, {"times", Array{sampleTime}}}, cancel);
                const auto path = observation["sheet_path"].toString();
                QImage decoded(path);
                const auto sourceSize = QSize(medium["width"].toInt(), medium["height"].toInt());
                if (sourceSize.isValid() && (decoded.width() > sourceSize.width() || decoded.height() > sourceSize.height())) {
                    decoded = decoded.scaled(sourceSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    need(decoded.save(path, "PNG"), "前段帧受限预览无法保存");
                }
                const Object sampled{{"id", mid}, {"sha256", sha(readBytes(path))}};
                qsizetype localBudget = 0;
                frame = preview(path, "frame", sampled, localBudget);
                frame["source_sha256"] = source["source_sha256"]; frame["source_media_id"] = mid;
                frame["original_bytes"] = QFileInfo(file).size();
                frame["original_width"] = medium["width"]; frame["original_height"] = medium["height"];
                const auto sample = observation["samples"].toArray().first().toObject();
                frame["time_seconds"] = sample["time_seconds"]; frame["requested_time_seconds"] = sample["requested_time_seconds"];
                auto transform = frame["transform"].toObject(); transform["method"] = "decoded_frame_then_contain_resize"; frame["transform"] = transform;
                store.setSetting(cache, frame);
            } catch (const std::exception &error) {
                if (cancel && cancel->load()) throw;
                source["sampling_error"] = Access::publicText(QString::fromUtf8(error.what()));
            }
        }
        if (!frame.isEmpty()) {
            imageBudget += frame["image_url"].toString().toUtf8().size();
            need(imageBudget <= 4 * 1024 * 1024, "实际输入含前段帧的预览超过4MiB预算");
            frame["id"] = "predecessor-" + QString::number(predecessors.size() + 1) + "-frame-1";
            source["frames"] = Array{frame};
        } else source["frames"] = Array{};
        predecessors.append(source);
    }
    auto mode = plan["mode"].toString();
    if (mode.isEmpty() || mode == "auto") mode = references.isEmpty() ? "text" : "reference";
    Object parameters;
#if FBWX_DEVELOPER_BUILD
    if (plan["model_route"] == "director-video") {
        const auto config = plan["review_parameters"].isObject() ? plan["review_parameters"].toObject() : store.setting("wan-api");
        const auto actualMode = plan["canvas"].toBool() ? (mode == "text" ? QString("t2v") : mode == "image" ? QString("i2v") : QString("r2v"))
            : config["mode"].toString("r2v");
        mode = actualMode == "t2v" ? "text" : actualMode == "i2v" ? "image" : "reference";
        parameters = {{"model", config["model"].toString("wan3.0")}, {"mode", actualMode},
            {"resolution", config["resolution"].toString("720p")}, {"aspect_ratio", plan["preset"].toString()},
            {"generate_audio", config["generate_audio"].toBool(true)}};
    }
#endif
    Object input{{"schema", "production-input-review-input/1"}, {"scope", "prepared_input"}, {"project_id", pid},
        {"target_id", target}, {"shot_ids", ids}, {"design_basis", digest(design)}, {"design", purified(design)},
        {"request", Object{{"prompt", plan["prompt"]}, {"mode", mode}, {"parameters", parameters},
            {"model", model}, {"seconds", plan["duration"]}, {"preset", plan["preset"].toString()}, {"project_spec", project["spec"]}, {"references", references}}},
        {"group", group}, {"available_entities", purified(project["assets"])}, {"predecessor_observations", predecessors}, {"reference_images", pictures}};
    input["execution_policy"] = Object{{"storyboard_images", store.storyboardImagePolicy()},
        {"effective_storyboard_input", store.storyboardInputState(project)}};
    input["predecessor_binding"] = predecessorBinding(store, project, predecessorPlan, sources);
    input["request_basis"] = basis(input);
    return input;
}

Object ProductionInputReview::verdict(const Object &input, const Object &response) {
    Object output = response;
    output["schema"] = "production-input-review-result/1"; output["scope"] = "prepared_input";
    output["request_basis"] = input["request_basis"];
    Array problems, checks;
    if (response["schema"] != "production-input-review-result/1" || response["scope"] != "prepared_input" ||
        response["request_basis"] != input["request_basis"] ||
        !QStringList{"passed", "needs_revision", "unverified"}.contains(response["status"].toString())) problems.append("实际请求审查协议或request_basis不匹配");
    if (!evidenceValid(input, response["evidence"].toArray())) problems.append("实际请求总体依据缺失");
    QSet<QString> seen;
    bool failed = false, unverified = !problems.isEmpty();
    for (const auto &value : response["checks"].toArray()) {
        auto check = value.toObject(); const auto id = check["check_id"].toString();
        if (!requiredChecks().contains(id) || seen.contains(id)) { unverified = true; problems.append("审查分项重复或未知 · " + id); continue; }
        seen.insert(id);
        const auto status = check["status"].toString();
        const auto evidence = check["evidence"].toArray();
        bool valid = QStringList{"passed", "failed", "unverified"}.contains(status) &&
            !check["observed"].toString().trimmed().isEmpty() && check["repair"].isString() &&
            (status == "passed" ? check["repair"].toString().isEmpty() : !check["repair"].toString().trimmed().isEmpty()) &&
            (status == "unverified" && evidence.isEmpty() || evidenceValid(input, evidence));
        bool imageReferences = false;
        for (const auto &reference : input["request"].toObject()["references"].toArray()) imageReferences |= reference.toObject()["kind"] == "image";
        if (status == "passed" && (id == "reference_identity" || id == "reference_roles") && imageReferences) {
            bool pixel = false, requestEvidence = false;
            for (const auto &entry : evidence) {
                const auto item = entry.toObject(); pixel |= !item["image_id"].toString().isEmpty();
                requestEvidence |= item["path"].toString().startsWith("/request/");
            }
            valid &= pixel && requestEvidence;
        }
        if (status == "passed" && id == "timing_handoff") {
            const auto predecessors = input["predecessor_observations"].toArray();
            if (input["predecessor_binding"].toObject()["status"] == "bound" && predecessors.isEmpty()) valid = false;
            for (int index = 0; index < predecessors.size(); ++index) {
                bool pixel = false;
                for (const auto &entry : evidence) {
                    const auto item = entry.toObject();
                    pixel |= !item["image_id"].toString().isEmpty() && item["path"].toString().startsWith(
                        "/predecessor_observations/" + QString::number(index) + "/frames/");
                }
                valid &= pixel && !predecessors[index].toObject()["frames"].toArray().isEmpty();
            }
        }
        if (!valid) { check["status"] = "unverified"; check["validation_error"] = "观察、具体修复或真实输入证据缺失"; unverified = true; }
        else { failed = failed || status == "failed"; unverified = unverified || status == "unverified"; }
        checks.append(check);
    }
    for (const auto &id : requiredChecks()) if (!seen.contains(id.toString())) { unverified = true; problems.append("缺少实际请求审查项 · " + id.toString()); }
    const auto computed = failed ? QString("needs_revision") : unverified ? QString("unverified") : QString("passed");
    const bool inconsistent = response["status"] != computed;
    if (inconsistent) { problems.append("总体与逐项审查状态不一致"); output["recorded_status"] = response["status"]; output["computed_status"] = computed; }
    output["checks"] = checks; output["validation_problems"] = problems;
    output["status"] = inconsistent ? "unverified" : failed ? "needs_revision" : unverified ? "unverified" : "passed";
    return output;
}
Object ProductionInputReview::state(Store &store, const Object &input) {
    const auto saved = store.setting(cacheKey(store, input));
    const auto result = saved["result"].toObject();
    if (result["request_basis"] == input["request_basis"] && saved["protocol"] == protocol()) return result;
    return {{"status", "unverified"}, {"scope", "prepared_input"}, {"request_basis", input["request_basis"]}};
}

Object Engine::inspectProductionInput(Store &store, const QString &pid, const QString &target,
                                      const Cancel &cancel, const QString &parentJob, const Object &queuedPlan) {
    auto plan = queuedPlan;
    if (plan.isEmpty()) {
        const auto doc = store.canvas(pid)["document"].toObject();
        if (!CanvasCore::node(doc, target).isEmpty()) plan = prepareCanvas(store, pid, target);
        else {
            plan = prepareGeneration(store, pid, target, "video");
            ProtectedGeneration::bindVideoRoute(plan, store.get(pid), canvasModels(store));
        }
    }
    plan["review_model_catalog"] = canvasModels(store);
    const auto input = ProductionInputReview::input(store, plan, ffmpeg(), cancel);
    const auto key = cacheKey(store, input);
    QDir().mkpath(store.root() + "/production-input-review-locks");
    QLockFile lock(store.root() + "/production-input-review-locks/" + digest(key) + ".lock");
    need(lock.tryLock(0), "当前实际输入正在独立审查，请沿当前目标继续读取");
    auto current = ProductionInputReview::state(store, input);
    if (current["status"] == "passed" || current["status"] == "needs_revision" || current.contains("checks")) return current;
    auto record = store.setting(key);
    const auto owner = store.setting("canvas-session")["account_id"].toString();
    if (queuedPlan.isEmpty() && !record.isEmpty() && budgetRetryReady(store, record, input)) {
        const auto attempt = record["attempt"].toInt() + 1;
        store.setSetting(key + "-attempt-" + QString::number(attempt - 1), record);
        record = {{"protocol", ProductionInputReview::protocol()}, {"run_id", uid("prepared-input")}, {"attempt", attempt},
            {"owner", owner}, {"input", input}, {"parent_job_id", parentJob}, {"previous_attempt_key", key + "-attempt-" + QString::number(attempt - 1)}};
        store.setSetting(key, record);
    }
    if (record.isEmpty()) {
        record = {{"protocol", ProductionInputReview::protocol()}, {"run_id", uid("prepared-input")},
            {"owner", owner}, {"input", input}, {"parent_job_id", parentJob}};
        store.setSetting(key, record);
    }
    need(record["owner"] == owner && record["input"] == input, "实际输入审查原账号或冻结输入已变化");
    const auto project = store.get(pid);
    const Object request{{"stage", "P5"}, {"current_project", Object{{"id", pid}, {"spec", project["spec"]},
        {"bible", Object{{"video_model_selection", project["bible"].toObject()["video_model_selection"]}}}}},
        {"prepared_input", input}, {"required_checks", ProductionInputReview::requiredChecks()}};
    try {
        const auto response = ProtectedDirector::review(store, record["run_id"].toString(), "production_input_review", request, cancel, protectedTransport_);
        auto text = response["content"].toString().trimmed();
        if (text.startsWith("```")) { text = text.mid(text.indexOf('\n') + 1).trimmed(); if (text.endsWith("```")) text.chop(3); }
        QJsonParseError parseError;
        const auto parsed = QJsonDocument::fromJson(text.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !parsed.isObject())
            throw ServiceFailure("实际请求审查JSON响应无法解析，原回执保留", 200, false,
                {{"service_usage", response["service_usage"]}, {"source_receipt_key", response["source_receipt_key"]}});
        auto result = ProductionInputReview::verdict(input, parsed.object());
        result["service_usage"] = response["service_usage"]; result["source_receipt_key"] = response["source_receipt_key"];
        result["run_id"] = record["run_id"]; result["target_id"] = target;
        record["result"] = result; record["status"] = result["status"]; store.setSetting(key, record);
        return result;
    } catch (const ServiceFailure &failure) {
        record["status"] = failure.uncertain ? "unknown" : "unverified";
        auto diagnostic = failure.diagnostic; diagnostic["http_status"] = failure.status; diagnostic["uncertain"] = failure.uncertain;
        record["last_error"] = Access::publicText(QString::fromUtf8(failure.what())); record["diagnostic"] = diagnostic;
        store.setSetting(key, record); throw;
    }
}

Object Engine::requireProductionInputReview(Store &store, const QString &pid, const Object &plan,
                                            Object &job, const Cancel &cancel) {
    if (!ProductionInputReview::required(plan) || job["submitted"].toBool() || job["status"] == "unknown") return {};
    Object result;
    try { result = inspectProductionInput(store, pid, plan["target_id"].toString(), cancel, job["id"].toString(), plan); }
    catch (const ServiceFailure &failure) {
        ProtectedDirector::mergeUsage(job, failure.diagnostic["service_usage"].toArray());
        // 用户决定：这项独立输入审查在反复因服务端技术故障误拦时不再阻塞已确认的提交。
        // 真实错误与花费照原样记录，资产像素审查与成片音画检查不变。
        auto payload = job["payload"].toObject(), savedPlan = payload["plan"].toObject();
        savedPlan["production_input_review_unavailable"] = failure.diagnostic.isEmpty()
            ? Object{{"error", QString::fromUtf8(failure.what())}}
            : Object{{"error", QString::fromUtf8(failure.what())}, {"diagnostic", failure.diagnostic}};
        payload["plan"] = savedPlan; job["payload"] = payload;
        if (!job["id"].toString().isEmpty()) store.putJob(job);
        return {};
    }
    ProtectedDirector::mergeUsage(job, result["service_usage"].toArray());
    auto payload = job["payload"].toObject(), savedPlan = payload["plan"].toObject();
    savedPlan["production_input_review"] = result; payload["plan"] = savedPlan; job["payload"] = payload;
    if (!job["id"].toString().isEmpty()) store.putJob(job);
    // 只有真实给出失败结论的审查才阻止提交；未核验或技术故障保留记录但不拦截。
    need(result["status"] != "needs_revision", "实际输入内容审查需修订 · " + QString::fromUtf8(json(result)));
    return result;
}

Object Engine::requireCachedProductionInputReview(Store &store, const Object &plan) {
    if (!ProductionInputReview::required(plan)) return {};
    auto actual = plan; actual["review_model_catalog"] = canvasModels(store);
    const auto input = ProductionInputReview::input(store, actual, ffmpeg());
    const auto review = ProductionInputReview::state(store, input);
    need(review["status"] != "needs_revision", "当前实际输入未通过独立内容审查，需按具体问题修订 · " + QString::fromUtf8(json(review)));
    return review;
}
