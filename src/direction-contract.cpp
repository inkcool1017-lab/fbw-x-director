#include "direction-contract.h"

DirectionContract::MissingAsset::MissingAsset(const QString &shot,const QString &field,const QString &missing,const QSet<QString> &available)
    : Failure("镜头 "+shot+" 的 "+field+" 引用不存在的资产 "+missing+"。可沿原任务修正镜头并再次保存。") {
    auto ids=available.values(); ids.sort();
    repair={{"code","SHOT_ASSET_REFERENCE_MISSING"},{"shot_id",shot},{"field",field},{"missing_id",missing},
        {"available_asset_ids",QJsonArray::fromStringList(ids.mid(0,60))},{"available_count",ids.size()},
        {"next_step","自行按创作意图修复后重试原保存。文字生成且无需引用素材时，用空 asset_ids 并保留画面描述；需要一致性素材时，用现有 ID 或先用 define_asset 建立设定，读取最新 revision 后再保存。建立设定本身不产生媒体订单。"}};
}

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
QString shotLabel(const Object &shot) { return "镜头 " + shot["id"].toString("（缺编号）"); }
Array references(const Object &shot, const QString &field, const QSet<QString> &available, bool strict) {
    if (!strict && !shot[field].isArray()) return Array{shot[field]};
    need(shot[field].isArray(), shotLabel(shot) + " 的 " + field + " 需为资产编号列表");
    Array ids;
    for (const auto &value : shot[field].toArray()) {
        if (strict) need(value.isString() && !value.toString().isEmpty(), shotLabel(shot) + " 的 " + field + " 含不明确的资产引用，请使用现有资产 id");
        if (strict && !available.contains(value.toString()))
            throw DirectionContract::MissingAsset(shot["id"].toString(),field,value.toString(),available);
        if (!ids.contains(value)) ids.append(value);
    }
    return ids;
}
QString combined(const Object &shot, const QList<QPair<QString, QString>> &fields, bool strict) {
    QStringList lines;
    for (const auto &field : fields) {
        if (!shot.contains(field.first)) continue;
        if (!strict && !shot[field.first].isString()) continue;
        need(shot[field.first].isString(), shotLabel(shot) + " 的 " + field.first + " 需为文字");
        const auto text = shot[field.first].toString().trimmed();
        if (!text.isEmpty()) lines.append(field.second + " · " + text);
    }
    return lines.join('\n');
}
}

Object DirectionContract::mergeShot(const Object &previous, const Object &incoming) {
    auto merged = previous;
    for (auto field = incoming.begin(); field != incoming.end(); ++field)
        merged[field.key()] = field.value();
    const QList<QPair<QString, QStringList>> aliases{
        {"intent", {"why_now"}},
        {"camera", {"shot_size", "lens", "angle", "movement", "frame"}},
        {"continuity", {"continuity_in", "continuity_out"}},
        {"asset_ids", {"assets", "characters", "props"}}};
    for (const auto &group : aliases) {
        if (incoming.contains(group.first)) continue;
        for (const auto &field : group.second) {
            if (incoming.contains(field)) {
                // The caller still knows which fields were supplied. Rebuild the
                // derived value from all merged legacy components on normalization.
                merged.remove(group.first);
                break;
            }
        }
    }
    return merged;
}

Object DirectionContract::normalizePatch(const Object &project, const Object &patch, bool strict) {
    if (!patch.contains("shots")) return patch;
    need(patch["shots"].isArray(), "shots 需为镜头列表");
    const auto assets = patch.contains("assets") ? patch["assets"].toArray() : project["assets"].toArray();
    QSet<QString> available;
    for (const auto &value : assets) available.insert(value.toObject()["id"].toString());
    Array shots;
    for (const auto &value : patch["shots"].toArray()) {
        if (!strict && !value.isObject()) { shots.append(value); continue; }
        need(value.isObject(), "shots 中的镜头需为对象");
        auto shot = value.toObject();
        if (!shot.contains("intent") && shot.contains("why_now") && (strict || shot["why_now"].isString())) {
            need(shot["why_now"].isString(), shotLabel(shot) + " 的 why_now 需为文字");
            shot["intent"] = shot.value("why_now");
        }
        if (!shot.contains("camera")) {
            const auto camera = combined(shot, {{"shot_size", "景别"}, {"lens", "焦距"}, {"angle", "角度"}, {"movement", "摄影机运动"}, {"frame", "构图"}}, strict);
            if (!camera.isEmpty()) shot["camera"] = camera;
        }
        // Only the documented entry/exit shape has a lossless textual equivalent.
        // Unknown members or non-text values stay intact and are diagnosed, never dropped.
        if (shot.value("continuity").isObject()) {
            const auto states = shot.value("continuity").toObject();
            bool lossless = !states.isEmpty(), hasText = false;
            for (auto field = states.begin(); field != states.end(); ++field) {
                lossless = lossless && (field.key() == "entry" || field.key() == "exit") && field.value().isString();
                hasText = hasText || !field.value().toString().trimmed().isEmpty();
            }
            if (lossless && hasText) {
                QStringList lines;
                for (const auto &field : {QString("entry"), QString("exit")})
                    if (states.contains(field)) lines.append((field == "entry" ? QString("入点 · ") : QString("出点 · ")) + states[field].toString());
                shot["continuity"] = lines.join('\n');
            }
        }
        if (!shot.contains("continuity")) {
            const auto continuity = combined(shot, {{"continuity_in", "入点"}, {"continuity_out", "出点"}}, strict);
            if (!continuity.isEmpty()) shot["continuity"] = continuity;
        }
        if (shot.contains("asset_ids")) references(shot, "asset_ids", available, strict);
        else {
            Array ids;
            bool hasReferences = false;
            for (const auto &field : {"reference_asset_ids", "assets", "characters", "props"}) {
                if (!shot.contains(field)) continue;
                hasReferences = true;
                for (const auto &id : references(shot, field, available, strict)) if (!ids.contains(id)) ids.append(id);
            }
            if (hasReferences) shot["asset_ids"] = ids;
        }
        shots.append(shot);
    }
    auto normalized = patch; normalized["shots"] = shots;
    return normalized;
}

Object DirectionContract::projectView(const Object &project) {
    if (!project["shots"].isArray()) return project;
    auto result = project;
    result["shots"] = normalizePatch(project, {{"shots", project["shots"]}}, false)["shots"];
    return result;
}

Object DirectionContract::withoutSourceBindings(const Object &original) {
    const auto plan = original["edit_plan"].toObject();
    if (!plan["clips"].isArray()) return original;
    Array clips; bool changed = false;
    for (const auto &value : plan["clips"].toArray()) {
        auto clip = value.toObject();
        if (clip.contains("source_binding")) { clip.remove("source_binding"); changed = true; clips.append(clip); }
        else clips.append(value);
    }
    if (!changed) return original;
    auto bible = original; auto edit = plan; edit["clips"] = clips; bible["edit_plan"] = edit; return bible;
}

Array DirectionContract::nextActions(const Object &design, const QString &purpose) {
    Array actions;
    const auto pending = issues(design, purpose);
    for (const auto &value : pending) {
        const auto issue = value.toObject();
        actions.append(Object{{"tool", "save_direction"}, {"shot_id", issue["shot_id"]},
            {"scope", "existing_design_only"}, {"requires_user_authorization_for_production", true},
            {"fields", issue["fields"]}, {"invalid_asset_ids", issue["invalid_asset_ids"]},
            {"reason", "继续补齐本镜原生设计；已有镜头使用merge_arrays=true，保存不代表制作已就绪"}});
    }
    if (!pending.isEmpty()) return actions;
    const auto family = design["bible"].toObject()["video_model_selection"].toObject()["family"].toString();
    for (const auto &value : design["shots"].toArray()) {
        const auto shot = value.toObject();
        const auto promptField = family == "wan3" ? QString("wan_prompt") : QString("video_prompt");
        actions.append(Object{{"tool", shot[promptField].toString().trimmed().isEmpty() ? "save_video_prompt" : "compile_shot"},
            {"shot_id", shot["id"]}, {"scope", "existing_design_only"},
            {"requires_user_authorization_for_production", true}, {"requires_current_model_rules", true},
            {"reason", "核对所选模型规则与实际正文，再编译检查；direction不是实际生成正文，独立审查与制作授权另行核验"}});
    }
    return actions;
}

Array DirectionContract::issues(const Object &design, const QString &purpose) {
    QSet<QString> assets;
    for (const auto &value : design["assets"].toArray()) assets.insert(value.toObject()["id"].toString());
    Array output;
    for (const auto &value : design["shots"].toArray()) {
        const auto shot = value.toObject();
        Array missing, invalidReferences;
        QStringList required{"intent", "action", "camera"};
        // Video compilation does not schedule a storyboard image. In text-only /
        // paused-image mode it must not add a frozen-frame design prerequisite.
        if (purpose != "video_prompt_only") required.append("geometry_prompt");
        if (purpose != "storyboard") required.append({"sound", "continuity"});
        for (const auto &field : required)
            if (!shot[field].isString() || shot[field].toString().trimmed().isEmpty()) missing.append(field);
        if (!shot["asset_ids"].isArray()) missing.append("asset_ids");
        else for (const auto &id : shot["asset_ids"].toArray())
            if (!id.isString() || !assets.contains(id.toString())) invalidReferences.append(id);
        if (missing.isEmpty() && invalidReferences.isEmpty()) continue;
        QStringList names;
        for (const auto &field : missing) names.append(field.toString());
        auto evidence = shotLabel(shot) + " 的原生制作字段待补齐";
        if (!names.isEmpty()) evidence += " · " + names.join("、");
        if (!invalidReferences.isEmpty()) evidence += " · asset_ids 含不存在或不明确的引用 " + QString::fromUtf8(json(invalidReferences));
        output.append(Object{{"check_id", "native_contract_" + shot["id"].toString()}, {"shot_id", shot["id"]},
            {"status", "unverified"}, {"fields", missing}, {"invalid_asset_ids", invalidReferences},
            {"observed", evidence}, {"evidence", evidence},
            {"repair", "按镜号保存明确的原生制作字段与现有资产 id，geometry_prompt 写本镜入点冻结状态，保留已成立的导演设计"}});
    }
    return output;
}
