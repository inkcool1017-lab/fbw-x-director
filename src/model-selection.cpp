#include "model-selection.h"
#include "native-protected-generation.h"
#include "native-protected-media.h"

namespace {
void need(bool value, const QString &message) {
    if (!value) throw Failure(message);
}
Object designBible(Object value) {
    for (const auto key : {"video_model_selection", "production_status", "review", "version"}) value.remove(key);
    for (const auto &key : value.keys()) {
        const auto item = value[key];
        if (item.isNull() || item.isUndefined() || (item.isString() && item.toString().trimmed().isEmpty()) ||
            (item.isObject() && item.toObject().isEmpty()) || (item.isArray() && item.toArray().isEmpty())) value.remove(key);
    }
    return value;
}
Array designItems(const Array &items, bool shots) {
    Array result;
    for (const auto &item : items) {
        auto value = item.toObject();
        for (const auto &key : value.keys())
            if (key.startsWith("wan_") || key.startsWith("video_prompt") || QStringList{"versions", "adopted", "selection", "footage", "storyboard",
                "storyboard_review", "imageReview"}.contains(key)) value.remove(key);
        if (shots || !value.isEmpty()) result.append(value);
    }
    return result;
}
}

QString ModelSelection::family(const QString &value) {
    auto normalized = value.trimmed().toLower();
    normalized.remove(' ');
    normalized.remove('-');
    normalized.remove('_');
    if (normalized.contains("wan3")) return "wan3";
    if (normalized.contains("seedance2.5") || normalized.contains("sd2.5") || normalized.startsWith("sd25")) return "sd2.5";
    if (normalized.contains("h3")) return "h3";
    return {};
}

QString ModelSelection::familyForRoute(const QString &route, const Array &models) {
    if (route == "director-video") return "wan3";
    if (route == "comfy-video") return "h3";
    for (const auto &item : models) {
        const auto model = item.toObject();
        if (model["id"] != route || model["output"] != "video") continue;
        for (const auto key : {"family", "model_family", "model", "id", "name"}) {
            const auto result = family(model[key].toString());
            if (!result.isEmpty()) return result;
        }
    }
    return {};
}

Object ModelSelection::state(const Object &project) {
    auto selected = project["bible"].toObject()["video_model_selection"].toObject();
    if (family(selected["family"].toString()).isEmpty() || selected["selection_id"].toString().isEmpty())
        return {{"status", "unselected"}, {"family", ""}, {"route", ""},
                {"message", "请先在导演设计阶段选择制作模型"}};
    selected["status"] = "selected";
    selected["route_status"] = selected["route"].toString().isEmpty() ? "unselected" : "selected";
    return selected;
}

Object ModelSelection::choose(Store &store, const QString &pid, int revision, const QString &requestedFamily,
                              const QString &route, const Object &evidence) {
    auto project = store.get(pid);
    need(project["revision"].toInt() == revision, "项目已更新，请读取当前版本后选择模型");
    const auto selectedFamily = family(requestedFamily);
    need(!selectedFamily.isEmpty(), "请选择 Wan3、SD2.5 或当前 H3 模型");
    const auto sourceId = evidence["source_job_id"].toString();
    const auto quote = evidence["quote"].toString().trimmed();
    const auto current = state(project);
    const bool proposal = evidence["actor"] == "director_proposal";
    Object userConstraint;
    QString actor = "user_interface";
    if (proposal) {
        need(!sourceId.isEmpty(), "总导演技术模型提议需绑定当前原生真人消息");
        const auto job = store.job(sourceId);
        const auto source = store.setting("native-human-source/" + sourceId);
        const auto session = store.setting("canvas-session");
        need(job["kind"] == "agent" && job["project"] == pid && job["payload"].toObject()["actor"] != "codex" &&
            !source["id"].toString().isEmpty() && source == job["native_human_source"].toObject() &&
            source["origin"] == "native_start_agent" && source["source_job_id"] == sourceId && source["project_id"] == pid &&
            !source["text"].toString().trimmed().isEmpty() &&
            !source["account_id"].toString().isEmpty() && source["account_id"] == session["account_id"] &&
            !source["identity_epoch"].toString().isEmpty() && source["identity_epoch"] == session["identity_epoch"],
            "总导演技术模型提议缺少当前账号、项目与身份版本的不可变真人来源");
        // Older runners may materialize an absent pause as null through operator[].
        // Only absence/null/an actually empty object mean no pause; malformed values
        // must not turn into false through permissive JSON conversions.
        const auto budgetPause = job.value("budget_pause");
        const bool noBudgetPause = budgetPause.isUndefined() || budgetPause.isNull() ||
            (budgetPause.isObject() && budgetPause.toObject().isEmpty());
        need((!job.contains("protected_account_id") || job["protected_account_id"] == source["account_id"]) &&
            (!job.contains("protected_identity_epoch") || job["protected_identity_epoch"] == source["identity_epoch"]) &&
            !QStringList{"cancelled", "unknown", "paused"}.contains(job["status"].toString()) &&
            noBudgetPause && !job["paused"].toBool() && !job["production_task"].toObject()["paused"].toBool(),
            "当前原生导演任务身份已变更、暂停或结果待核对，不能提议技术模型");
        need(!route.trimmed().isEmpty(), "总导演技术模型提议需使用当前已配置视频线路");
        bool configured = false;
        const auto catalog = ProtectedMedia::cachedCatalog(store);
        for (const auto &value : catalog) {
            const auto model = value.toObject();
            const auto declaredFamily = family(model["family"].toString(model["model_family"].toString()));
            if (model["id"] == route && model["output"] == "video" && model["configured"].toBool() &&
                (declaredFamily.isEmpty() || declaredFamily == selectedFamily) &&
                familyForRoute(route, Array{model}) == selectedFamily) configured = true;
        }
        need(configured, "总导演提议的视频线路未配置、身份目录过期或与模型不一致");
        if (current["actor"] == "user_chat" || current["actor"] == "user_interface")
            userConstraint = {{"family", current["family"]}, {"route", current["route"]}};
        else if (current["actor"] == "director_proposal") userConstraint = current["user_constraint"].toObject();
        need(userConstraint.isEmpty() || (userConstraint["family"] == selectedFamily &&
            (userConstraint["route"].toString().isEmpty() || userConstraint["route"] == route)),
            "总导演技术模型提议不能更改用户已明确的模型或线路约束");
        actor = "director_proposal";
    } else if (!sourceId.isEmpty()) {
        const auto source = store.job(sourceId);
        const auto payload = source["payload"].toObject();
        const auto owner = source["protected_account_id"].toString();
        const auto text = payload["text"].toString();
        need(source["project"] == pid && source["kind"] == "agent" && payload["actor"].toString() != "codex" &&
            (owner.isEmpty() || owner == store.setting("canvas-session")["account_id"]) && !text.trimmed().isEmpty(),
            "模型选择需关联当前账号的本项目用户消息");
        need(quote.isEmpty() || text.contains(quote), "模型选择的引用与原消息不一致，可省略引用并保留消息来源");
        // The director interprets the conversation. This only verifies the recorded source.
        actor = "user_chat";
    } else need(evidence["actor"] == "user_interface", "模型选择需要用户聊天依据或界面明确选择");
    if (current["status"] == "selected" && current["family"] == selectedFamily && current["route"] == route)
        return project;
    Object selected{{"family", selectedFamily}, {"route", route}, {"selection_id", uid("model")},
                    {"actor", actor}, {"at", nowSeconds()}};
    if (!sourceId.isEmpty()) {
        selected["source_job_id"] = sourceId;
        if (!quote.isEmpty() && !proposal) selected["quote"] = quote;
    }
    if (proposal) {
        selected["selection_scope"] = "planning_only_not_video_submission_authorization";
        selected["requires_video_fee_confirmation"] = true;
        if (!userConstraint.isEmpty()) selected["user_constraint"] = userConstraint;
    }
    auto bible = project["bible"].toObject();
    bible["video_model_selection"] = selected;
    return store.save(pid, revision, {{"bible", bible}}, proposal ? "总导演技术模型提议" : "用户选择制作模型");
}

bool ModelSelection::needsDesign(const Object &project, const Object &patch) {
    bool changed = patch.contains("bible") && designBible(patch["bible"].toObject()) != designBible(project["bible"].toObject());
    changed |= patch.contains("scenes") && patch["scenes"] != project["scenes"];
    for (const auto key : {"shots"})
        changed |= patch.contains(key) && designItems(patch[key].toArray(), QString(key) == "shots") !=
            designItems(project[key].toArray(), QString(key) == "shots");
    return changed;
}

void ModelSelection::requireDesign(const Object &project, const Object &patch) {
    need(state(project)["status"] == "selected" || !needsDesign(project, patch),
         "导演设计尚未选择制作模型。请先在聊天或设计页选择 Wan3 / SD2.5，再按对应规则继续设计");
}

void ModelSelection::requireRoute(const Object &project, const QString &route, const Array &models) {
    const auto selected = state(project);
    need(selected["status"] == "selected", "请先在导演设计阶段选择制作模型");
    need(selected["family"] == familyForRoute(route, models), "实际生成线路与设计阶段选择的模型不一致，请先确认切换并复核受影响设计");
    need(selected["route"].toString().isEmpty() || selected["route"] == route,
         "实际生成线路与已选线路不一致，请先确认线路变更并复核输入");
    bool available = false;
    for (const auto &item : models) available |= item.toObject()["id"] == route && item.toObject()["output"] == "video";
    need(available, "所选视频线路当前未配置，请先配置同模型的实际生成线路");
}

QString ModelSelection::resolveRoute(const Object &project, const Array &models) {
    const auto selected = state(project);
    need(selected["status"] == "selected", "请先在导演设计阶段选择制作模型");
    auto route = selected["route"].toString();
    if (route.isEmpty()) {
        QStringList matches, compatible;
        const auto spec = project["spec"].toObject();
        for (const auto &item : models) {
            const auto model = item.toObject();
            const auto id = model["id"].toString();
            if (model["output"] != "video" || familyForRoute(id, models) != selected["family"]) continue;
            matches.append(id);
            if (ProtectedGeneration::supportsVideoSpec(model, spec)) compatible.append(id);
        }
        if (matches.size() > 1 && compatible.size() == 1) matches = compatible;
        need(matches.size() == 1, matches.isEmpty() ? "当前模型尚无已配置的视频线路，设计可继续，生成前请配置线路" :
             "当前模型有多条可用线路，请在设计页或聊天中明确本次生成线路");
        route = matches.first();
    }
    requireRoute(project, route, models);
    return route;
}
