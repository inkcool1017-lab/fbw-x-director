#include "direction-design.h"
#include "access.h"
#include "direction-contract.h"
#include "direction-review.h"
#include "engine.h"
#include "model-selection.h"
#include "native-protected-director.h"
#include <cmath>

namespace {
void need(bool value, const QString &message) {
    if (!value)
        throw Failure(message);
}
Object find(const Array &items, const QString &id) {
    for (const auto &item : items)
        if (item.toObject()["id"] == id)
            return item.toObject();
    return {};
}
bool positive(const QJsonValue &value) {
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() > 0;
}
Array clips(const Object &project) {
    return project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray();
}
Object clean(Object item) {
    item.remove("review");
    item.remove("reviews");
    if (item.value("direction").isObject()) {
        auto direction = item.value("direction").toObject();
        direction.remove("review");
        direction.remove("reviews");
        item["direction"] = direction;
    }
    return item;
}
Array clocked(const Array &items) {
    Array result;
    double time = 0;
    for (auto item : items) {
        auto clip = item.toObject();
        clip["start"] = time;
        time += clip["duration"].toDouble();
        clip["end"] = time;
        result.append(clip);
    }
    return result;
}
Object stagedDesign(Store &store, const QString &pid, const Object &draft) {
    auto project = store.get(pid);
    const auto patch = draft["patch"].toObject();
    for (auto field = patch.begin(); field != patch.end(); ++field) {
        if (QStringList{"analysis", "bible"}.contains(field.key())) {
            auto merged = project[field.key()].toObject();
            const auto value = field.value().toObject();
            for (auto item = value.begin(); item != value.end(); ++item)
                merged[item.key()] = item.value();
            project[field.key()] = merged;
        } else
            project[field.key()] = field.value();
    }
    if (patch["bible"].toObject()["direction_plan_contract"].toObject()["complete"] == true &&
        !patch.contains("shots"))
        project["shots"] = Array{};
    auto result = DirectionReview::input(project, {});
    result["scenes"] = result["project_continuity"].toObject()["scenes"];
    result["analysis"] = clean(project["analysis"].toObject());
    result["bible"] = clean(result["bible"].toObject());
    result["assets"] = DirectionDesign::projectInput(store, pid)["assets"];
    return result;
}
} // namespace

Object DirectionDesign::projectInput(Store &store, const QString &pid) {
    const auto project = store.get(pid);
    auto design = DirectionReview::input(project, {});
    design["scenes"] = design["project_continuity"].toObject()["scenes"];
    design["schema"] = "direction-design-input/1";
    design["analysis"] = clean(project["analysis"].toObject());
    design["bible"] = clean(design["bible"].toObject());
    Array assets;
    for (const auto &value : project["assets"].toArray()) {
        auto asset = clean(value.toObject());
        const auto version = find(asset["versions"].toArray(), asset["adopted"].toString());
        asset.remove("versions");
        asset.remove("adopted");
        asset.remove("selection");
        if (!version["media_id"].toString().isEmpty()) {
            const auto medium = store.medium(version["media_id"].toString(), pid);
            Object adopted;
            for (const auto key : {"id", "sha256", "kind", "width", "height"})
                adopted[key] = medium[key];
            asset["adopted_media"] = adopted;
        }
        assets.append(Access::publicValue(asset));
    }
    design["assets"] = assets;
    return design;
}

double DirectionDesign::plannedDuration(const Object &project) {
    const auto edit = project["bible"].toObject()["edit_plan"].toObject();
    double duration = 0;
    if (edit["schema"] == "direction-edit-plan/1") {
        for (const auto &value : edit["clips"].toArray()) {
            const auto clip = value.toObject();
            if (clip["kind"] != "scene")
                duration += clip["duration"].toDouble();
        }
        return duration;
    }
    for (const auto &value : project["shots"].toArray())
        duration += value.toObject()["duration"].toDouble();
    return duration;
}

Array DirectionDesign::orderedShots(const Object &project, bool complete) {
    const auto shots = project["shots"].toArray();
    if (project["bible"].toObject()["edit_plan"].toObject()["schema"] != "direction-edit-plan/1")
        return shots;
    Array result;
    QSet<QString> seen;
    for (const auto &value : clips(project)) {
        const auto clip = value.toObject();
        if (clip["kind"] != "shot")
            continue;
        const auto shot = find(shots, clip["shot_id"].toString());
        need(!complete || (!shot.isEmpty() && !seen.contains(clip["shot_id"].toString())),
             "完整剪辑计划需唯一对应每条实际摄影镜");
        if (shot.isEmpty() || seen.contains(shot["id"].toString()))
            continue;
        seen.insert(shot["id"].toString());
        result.append(shot);
    }
    need(!complete || result.size() == shots.size(), "剪辑计划尚未覆盖完整摄影镜表");
    if (!complete)
        for (const auto &value : shots)
            if (!seen.contains(value.toObject()["id"].toString()))
                result.append(value);
    return result;
}

Object DirectionDesign::shotRanges(const Object &project) {
    Object result;
    if (project["bible"].toObject()["edit_plan"].toObject()["schema"] != "direction-edit-plan/1")
        return result;
    double time = 0;
    for (const auto &value : clips(project)) {
        const auto clip = value.toObject();
        const auto duration = clip["duration"].toDouble();
        if (clip["kind"] == "shot")
            result[clip["shot_id"].toString()] =
                Object{{"start", time}, {"end", time + duration}, {"clock", "project_seconds"}};
        time += duration;
    }
    return result;
}

Object DirectionDesign::moveShotPatch(const Object &project, const QString &shotId, int step) {
    need(step == -1 || step == 1, "摄影镜头移动方向无效");
    auto shots = orderedShots(project, false);
    int from = -1;
    for (int index = 0; index < shots.size(); ++index)
        if (shots[index].toObject()["id"] == shotId)
            from = index;
    need(from >= 0, "待移动的摄影镜头不存在");
    const auto to = from + step;
    if (to < 0 || to >= shots.size())
        return {};
    const QJsonValue neighbor = shots.at(to);
    const QJsonValue moving = shots.at(from);
    shots[to] = moving;
    shots[from] = neighbor;
    Object patch{{"shots", shots}};
    auto bible = project["bible"].toObject();
    auto plan = bible["edit_plan"].toObject();
    if (plan["schema"] != "direction-edit-plan/1")
        return patch;
    auto items = plan["clips"].toArray();
    int first = -1, second = -1;
    for (int index = 0; index < items.size(); ++index) {
        const auto clip = items[index].toObject();
        if (clip["kind"] != "shot")
            continue;
        if (clip["shot_id"] == shotId)
            first = index;
        if (clip["shot_id"] == neighbor.toObject()["id"])
            second = index;
    }
    if (first >= 0 && second >= 0) {
        const QJsonValue firstClip = items.at(first);
        const QJsonValue secondClip = items.at(second);
        items[first] = secondClip;
        items[second] = firstClip;
        plan["clips"] = clocked(items);
        bible["edit_plan"] = plan;
        patch["bible"] = bible;
    }
    return patch;
}

QStringList DirectionDesign::productionIssues(const Object &project, bool complete) {
    QStringList errors;
    const auto scenes = project["scenes"].toArray(), shots = project["shots"].toArray();
    const auto plan = project["bible"].toObject()["edit_plan"].toObject();
    const bool canonical = plan["schema"] == "direction-edit-plan/1";
    QMap<QString, double> sceneTimes, shotTimes;
    QMap<QString, int> shotCounts;
    for (const auto &value : shots) {
        const auto shot = value.toObject(), scene = find(scenes, shot["scene_id"].toString());
        if (!scenes.isEmpty() && scene.isEmpty())
            errors.append("摄影镜 " + shot["id"].toString() + " 缺少真实场次归属");
        sceneTimes[shot["scene_id"].toString()] += shot["duration"].toDouble();
    }
    if (plan["clips"].isArray()) {
        sceneTimes.clear();
        QSet<QString> ids;
        for (const auto &value : plan["clips"].toArray()) {
            const auto clip = value.toObject();
            const auto id = clip["id"].toString();
            if (id.isEmpty() || ids.contains(id))
                errors.append("剪辑计划条目需要唯一id");
            ids.insert(id);
            const auto kind = clip["kind"].toString(clip.contains("shot_id") ? "shot" : "");
            if (kind == "scene") {
                if (complete)
                    errors.append("场次 " + clip["scene_id"].toString() + " 尚未完成逐镜设计");
                continue;
            }
            if (!positive(clip["duration"]))
                errors.append("剪辑计划 " + id + " 缺少有效时长");
            if (canonical && !QStringList{"shot", "title", "black"}.contains(kind))
                errors.append("剪辑计划 " + id + " 类型无效");
            if (canonical && kind == "title" && clip["text"].toString().trimmed().isEmpty())
                errors.append("题卡 " + id + " 缺少实际文字");
            auto sceneId = clip["scene_id"].toString();
            if (kind == "shot") {
                const auto shot = find(shots, clip["shot_id"].toString());
                if (shot.isEmpty())
                    errors.append("剪辑计划 " + id + " 引用了不存在的摄影镜 " + clip["shot_id"].toString());
                else {
                    if (canonical &&
                        (sceneId != shot["scene_id"].toString() ||
                         std::abs(clip["duration"].toDouble() - shot["duration"].toDouble()) > .001))
                        errors.append("剪辑计划 " + id + " 与摄影镜归属或时长不一致");
                    sceneId = shot["scene_id"].toString();
                    shotTimes[shot["id"].toString()] += clip["duration"].toDouble();
                    ++shotCounts[shot["id"].toString()];
                }
            }
            if (!sceneId.isEmpty() && find(scenes, sceneId).isEmpty())
                errors.append("剪辑计划 " + id + " 的场次不存在");
            sceneTimes[sceneId] += clip["duration"].toDouble();
        }
        if (complete)
            for (const auto &value : shots) {
                const auto shot = value.toObject();
                if (std::abs(shotTimes.value(shot["id"].toString()) - shot["duration"].toDouble()) > .001)
                    errors.append("剪辑计划未完整对应摄影镜 " + shot["id"].toString());
                if (canonical && shotCounts.value(shot["id"].toString()) != 1)
                    errors.append("摄影镜需在完整剪辑计划中唯一对应 " + shot["id"].toString());
            }
    }
    if (complete)
        for (const auto &value : scenes) {
            const auto scene = value.toObject();
            if (positive(scene["duration"]) &&
                std::abs(sceneTimes.value(scene["id"].toString()) - scene["duration"].toDouble()) > .001)
                errors.append("场次 " + scene["id"].toString() + " 声明时长与实际声画计划不一致");
        }
    return errors;
}

Object DirectionDesign::proposal(const Object &input, const Object &response) {
    const auto scope = input["scope"].toObject(), binding = response["binding"].toObject();
    need(response["schema"] == "direction-design-result/1" && response["scope"] == scope &&
             response["unresolved"].isArray() &&
             binding["project_id"] == input["current_project"].toObject()["id"] &&
             binding["design_basis"] == digest(input["design"]) && binding["input_basis"] == digest(input),
         "独立设计提案与冻结输入不匹配");
    need(response["proposal"].isObject() && json(response["proposal"]).size() <= 512 * 1024,
         "独立设计提案缺失或超出本场输出范围，请分场设计");
    auto patch = response["proposal"].toObject();
    need(!patch.isEmpty(), "独立设计提案没有阶段内容");
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        need(QStringList{"analysis", "bible", "scenes", "shots"}.contains(it.key()),
             "独立提案不能修改 " + it.key());
        need(QStringList{"scenes", "shots"}.contains(it.key()) ? it.value().isArray() : it.value().isObject(),
             "独立提案字段类型不成立 · " + it.key());
    }
    const bool full = scope["complete"].toBool(true), global = scope["kind"] == "global";
    need(!global || !patch.contains("shots"), "全局设计需先确定场次与声画计划，再逐场设计摄影镜");
    QSet<QString> sceneIds;
    for (const auto &value : patch.value("scenes").toArray()) {
        const auto scene = value.toObject();
        const auto id = scene["id"].toString();
        need(value.isObject() && !id.isEmpty() && !sceneIds.contains(id), "提案场次需要唯一id");
        need(global || id == scope["scene_id"], "逐场提案包含本次范围外场次");
        need(!full || positive(scene["duration"]), "完整场次需声明有效时长");
        sceneIds.insert(id);
    }
    need(!full || (patch.value("scenes").isArray() && (global || !sceneIds.isEmpty())),
         "完整制作提案缺少场次列表");
    const auto design = input["design"].toObject();
    patch = DirectionContract::normalizePatch(design, patch);
    QSet<QString> shotIds;
    for (const auto &value : patch.value("shots").toArray()) {
        const auto shot = value.toObject();
        const auto id = shot["id"].toString();
        need(value.isObject() && !id.isEmpty() && !shotIds.contains(id), "提案摄影镜需要唯一id");
        shotIds.insert(id);
        need((!full && !shot.contains("scene_id")) || shot["scene_id"] == scope["scene_id"],
             "提案摄影镜未归属当前场次");
        need(!full || positive(shot["duration"]), "完整摄影镜缺少有效duration");
    }
    if (full && !global) {
        auto projected = design;
        projected["scenes"] = patch["scenes"];
        projected["shots"] = patch["shots"];
        projected["bible"] = patch["bible"];
        need(patch.value("shots").isArray() && DirectionContract::issues(projected).isEmpty(),
             "逐场提案缺少完整原生摄影字段");
        const auto issues = productionIssues(projected);
        need(issues.isEmpty(), issues.join("；"));
    }
    const auto edit = patch.value("bible").toObject()["edit_plan"].toObject();
    need(!full || (edit["schema"] == "direction-edit-plan/1" && edit["clips"].isArray() &&
                   !edit["clips"].toArray().isEmpty()),
         "完整制作提案缺少结构化剪辑计划");
    if (full && global) {
        QSet<QString> covered, clipIds;
        double total = 0;
        for (const auto &value : edit["clips"].toArray()) {
            const auto clip = value.toObject();
            const auto kind = clip["kind"].toString();
            need(!clip["id"].toString().isEmpty() && !clipIds.contains(clip["id"].toString()),
                 "全局计划条目需要唯一id");
            clipIds.insert(clip["id"].toString());
            need(positive(clip["duration"]) && QStringList{"scene", "title", "black"}.contains(kind),
                 "全局声画计划条目类型或时长无效");
            need(kind != "title" || !clip["text"].toString().trimmed().isEmpty(), "全局题卡缺少实际文字");
            if (kind == "scene") {
                const auto scene = find(patch["scenes"].toArray(), clip["scene_id"].toString());
                need(!scene.isEmpty() && !covered.contains(scene["id"].toString()) &&
                         std::abs(scene["duration"].toDouble() - clip["duration"].toDouble()) < .001,
                     "全局场次占位与场次声明不一致");
                covered.insert(scene["id"].toString());
            } else
                need(clip["scene_id"].toString().isEmpty(),
                     "全局图文/黑场需独立于待展开场次，本场内容放逐场提案");
            total += clip["duration"].toDouble();
        }
        need(covered == sceneIds, "全局声画计划缺少场次覆盖");
        need(!positive(scope["target_duration"]) ||
                 std::abs(total - scope["target_duration"].toDouble()) < .001,
             "全局提案总钟与本次既定交付时长不一致");
    }
    if (full && !global && positive(scope["target_duration"]))
        need(std::abs(find(patch["scenes"].toArray(), scope["scene_id"].toString())["duration"].toDouble() -
                      scope["target_duration"].toDouble()) < .001,
             "本场提案时长与全局分配不一致");
    return patch;
}

Object DirectionDesign::stagePatch(Store &store, const QString &pid, const QString &planId,
                                   const Object &draft, const Object &request) {
    const auto plan = store.setting("direction-design-plan-" + planId);
    need(plan["project_id"] == pid && plan["status"] == "completed" &&
             plan["owner_scope"] == store.setting("canvas-session")["account_id"],
         "提案尚未完成或不属于当前账号项目");
    const auto input = plan["input"].toObject();
    need(plan["design_basis"] == digest(projectInput(store, pid)) && plan["input_basis"] == digest(input),
         "提案依据已变化，请保留原提案并按当前设计重新规划");
    auto patch = proposal(input, plan["response"].toObject());
    const auto scope = input["scope"].toObject();
    auto bible = patch.value("bible").toObject();
    if (scope["kind"] == "global") {
        bible["direction_plan_contract"] = Object{{"schema", "direction-production-plan/1"},
                                                  {"global_plan_id", planId},
                                                  {"complete", scope["complete"]},
                                                  {"target_duration", scope["target_duration"]}};
    } else {
        const auto staged = draft["patch"].toObject(), priorBible = staged["bible"].toObject();
        need(priorBible["direction_plan_contract"].toObject()["global_plan_id"] ==
                 input["foundation"].toObject()["plan_id"],
             "请先将对应全局plan_id暂存到同一草稿");
        const auto scene = scope["scene_id"].toString();
        Array merged;
        bool replaced = false;
        for (const auto &value : clips(staged)) {
            if (value.toObject()["scene_id"] != scene) {
                merged.append(value);
                continue;
            }
            if (!replaced) {
                for (const auto &item : clips(patch))
                    merged.append(item);
                replaced = true;
            }
        }
        need(replaced, "全局声画计划中没有当前场次占位");
        auto edit = priorBible["edit_plan"].toObject();
        edit["clips"] = clocked(merged);
        bible["edit_plan"] = edit;
        for (const auto &value : patch["shots"].toArray()) {
            const auto shot = value.toObject(),
                       previous = find(staged["shots"].toArray(), shot["id"].toString());
            need(previous.isEmpty() || previous["scene_id"] == shot["scene_id"],
                 "当前摄影镜id已用于另一场次，请使用唯一id");
        }
    }
    if (bible.value("edit_plan").isObject()) {
        auto edit = bible.value("edit_plan").toObject();
        edit["clips"] = clocked(edit["clips"].toArray());
        bible["edit_plan"] = edit;
    }
    patch["bible"] = bible;
    const auto foundation = input["foundation"].toObject();
    if (foundation.contains("draft_id")) {
        const auto requestHash = digest(Object{{"revision", request["revision"]},
                                               {"draft_revision", request["draft_revision"]},
                                               {"patch", patch},
                                               {"expected_counts", request["expected_counts"].toObject()},
                                               {"expected_duration", request["expected_duration"].toDouble()},
                                               {"note", request["note"].toString()}});
        const bool repeated = draft["draft_revision"].toInt() == request["draft_revision"].toInt(-1) + 1 &&
                              draft["last_request_hash"] == requestHash;
        need(foundation["draft_id"] == draft["draft_id"] &&
                 (repeated || (foundation["draft_revision"] == draft["draft_revision"] &&
                               foundation["staged_basis"] == digest(stagedDesign(store, pid, draft)))),
             "逐场提案依据的暂存方案已变化，请基于当前同稿继续设计，原提案保留");
    }
    return patch;
}

Object Engine::planDirection(Store &store, const QString &pid, const Object &arguments, const Cancel &cancel,
                             const QString &parentJob) {
    QLockFile lock(store.root() + "/direction-design-" + pid + ".lock");
    while (!lock.tryLock(0)) {
        need(!cancel || !cancel->load(), "独立方向设计已停止");
        need(lock.error() == QLockFile::LockFailedError, "设计提案同步文件无法读取");
        QThread::msleep(25);
    }
    need(!cancel || !cancel->load(), "独立方向设计已停止");
    const auto owner = store.setting("canvas-session")["account_id"].toString();
    need(!owner.isEmpty(), "独立高推理设计按账号原币账本计费，请先登录");
    const auto activeKey = "active-direction-design-" + pid;
    auto active = store.setting(activeKey);
    const auto requestedPlan = arguments["plan_id"].toString();
    if (!requestedPlan.isEmpty()) {
        const auto saved = store.setting("direction-design-plan-" + requestedPlan);
        need(saved["owner_scope"] == owner && saved["project_id"] == pid, "提案不属于当前账号项目");
        if (saved["status"] == "completed") {
            auto result = saved["receipt"].toObject();
            result["current_design_matches"] =
                saved["design_basis"] == digest(DirectionDesign::projectInput(store, pid));
            result["reused"] = true;
            if (!arguments["repair_notes"].toString().trimmed().isEmpty())
                result["instruction"] = "已读回已有提案，未重新调用独立导演。局部问题先暂存原提案，再读取受影响条目，按原 ID 局部修正，并核对场内时间与声画衔接。";
            return result;
        }
        if (saved["status"] == "unverified") {
            auto result = saved["receipt"].toObject();
            result["terminal"] = true;
            result["recovery_instruction"] = "原回执已读取。该提案为终态未核验。继续修正请省略plan_id，"
                                             "以repair_notes引用实际问题创建新提案。";
            return result;
        }
        need(active["plan_id"] == requestedPlan, "该提案没有可恢复的原请求，请查看其实际回执");
    }
    const auto originalInput = active.value("input").toObject();
    const auto originalScope = originalInput["scope"].toObject();
    const auto originalFoundation = originalInput["foundation"].toObject();
    const auto requestedScope = arguments["scope"].toString();
    const bool assignedSceneDuration = requestedScope == "scene" && positive(find(
        originalFoundation["proposal"].toObject()["scenes"].toArray(), originalScope["scene_id"].toString())["duration"]);
    const bool conflicts = !requestedScope.isEmpty() && (originalScope["kind"] != requestedScope ||
        (arguments.contains("scene_id") && originalScope["scene_id"] != arguments["scene_id"]) ||
        (!assignedSceneDuration && arguments.contains("target_duration") && originalScope["target_duration"] != arguments["target_duration"]) ||
        (arguments.contains("complete") && originalScope["complete"] != arguments["complete"]) ||
        (arguments.contains("foundation_plan_id") && originalFoundation["plan_id"] != arguments["foundation_plan_id"]) ||
        (arguments.contains("draft_id") && originalFoundation["draft_id"] != arguments["draft_id"]) ||
        (arguments.contains("repair_notes") && originalInput["design_request"].toString() != arguments["repair_notes"].toString()));
    if (!active.isEmpty() && requestedPlan.isEmpty() && conflicts) {
        need(active["owner_scope"] == owner && active["project_id"] == pid &&
             active["input_basis"] == digest(originalInput), "原设计提案账号或冻结输入无法核对");
        return {{"status", "scope_conflict"}, {"plan_id", active["plan_id"]}, {"scope", originalScope},
            {"requested_scope", requestedScope}, {"dispatch_state", "not_dispatched"}, {"production_ready", false},
            {"instruction", "已有独立设计正在等待原结果。其范围与本次请求不同。按原plan_id核对原提案，保留已有草稿，当前范围可由主导演继续局部设计。"}};
    }
    if (active.isEmpty()) {
        need(!arguments["complete"].toBool(true) ||
                 ModelSelection::state(store.get(pid))["status"] == "selected",
             "完整制作设计需先选择当前视频模型");
        const auto kind = arguments["scope"].toString();
        need(QStringList{"global", "scene"}.contains(kind), "设计范围请选择global或scene");
        Object scope{{"kind", kind}, {"complete", arguments["complete"].toBool(true)}};
        if (arguments.contains("target_duration")) {
            need(positive(arguments["target_duration"]), "既定片长需为正有限秒数");
            scope["target_duration"] = arguments["target_duration"];
        }
        auto design = DirectionDesign::projectInput(store, pid);
        const auto context = DirectionReview::reviewContext(store, pid, {}, parentJob);
        Object input{{"stage", "P4"},
                     {"current_project",
                      Object{{"id", pid},
                             {"spec", design["spec"]},
                             {"bible", Object{{"video_model_selection",
                                               design["bible"].toObject()["video_model_selection"]}}}}},
                     {"scope", scope},
                     {"design", design},
                     {"trusted_review_brief", context["trusted_review_brief"]}};
        const auto notes = arguments["repair_notes"].toString();
        need(notes.size() <= 4000, "返修定位超过4000字符，请只引用本次实际问题");
        if (!notes.isEmpty())
            input["design_request"] = notes;
        if (kind == "scene") {
            const auto foundationId = arguments["foundation_plan_id"].toString(),
                       sceneId = arguments["scene_id"].toString();
            const auto foundation = store.setting("direction-design-plan-" + foundationId);
            need(foundation["owner_scope"] == owner && foundation["project_id"] == pid &&
                     foundation["status"] == "completed" &&
                     foundation["input"].toObject()["scope"].toObject()["kind"] == "global" &&
                     foundation["design_basis"] == digest(design),
                 "请先取得当前设计依据下的全局plan_id");
            const auto scene = find(foundation["proposal"].toObject()["scenes"].toArray(), sceneId);
            need(!scene.isEmpty(), "全局提案中不存在当前场次");
            scope["scene_id"] = sceneId;
            // The recorded global allocation is authoritative. A copied whole-film
            // duration in a scene call must neither change it nor create a new order.
            if (positive(scene["duration"]))
                scope["target_duration"] = scene["duration"];
            input["scope"] = scope;
            Object context{{"plan_id", foundationId},
                           {"design_basis", foundation["design_basis"]},
                           {"proposal", foundation["proposal"]}};
            const auto draftId = arguments["draft_id"].toString();
            need(!scope["complete"].toBool() || !draftId.isEmpty(),
                 "完整逐场设计请提供已暂存全局方案的draft_id");
            if (!draftId.isEmpty()) {
                const auto draft = store.directionDraft(pid, draftId);
                need(draft["status"] == "draft" && draft["patch"]
                                                           .toObject()["bible"]
                                                           .toObject()["direction_plan_contract"]
                                                           .toObject()["global_plan_id"] == foundationId,
                     "逐场设计需引用同一全局提案的活动草稿");
                const auto staged = stagedDesign(store, pid, draft);
                context["draft_id"] = draftId;
                context["draft_revision"] = draft["draft_revision"];
                context["staged_design"] = staged;
                context["staged_basis"] = digest(staged);
            }
            input["foundation"] = context;
        }
        need(json(input).size() <= 1024 * 1024,
             "完整设计提案输入超过1MB，请选取当前分集或制作范围，原稿不会截断");
        const auto cacheKey = "completed-direction-design-" + pid + "-" +
                              digest(Object{{"owner_scope", owner}, {"input_basis", digest(input)}});
        const auto cached = store.setting(cacheKey);
        if (cached["owner_scope"] == owner && cached["project_id"] == pid &&
            cached["input_basis"] == digest(input)) {
            auto result = cached["receipt"].toObject();
            result["reused"] = true;
            if (result["status"] == "unverified") {
                result["terminal"] = true;
                result["instruction"] = "已保留相同冻结输入的原回执。先在主导演会话沿当前草稿修复实际缺项；确实需要再委派时，缩小返修范围并说明有证据的改动。";
            }
            return result;
        }
        active = {{"plan_id", uid("plan")},         {"project_id", pid},  {"owner_scope", owner},
                  {"parent_job", parentJob},        {"input", input},     {"input_basis", digest(input)},
                  {"design_basis", digest(design)}, {"status", "pending"}};
        active["run_id"] = "design-" + active["plan_id"].toString();
        need(store.compareSetSetting(activeKey, {}, active), "独立设计提案已在另一处开始，请恢复原请求");
    }
    need(active["owner_scope"] == owner && active["input_basis"] == digest(active["input"]) &&
             active["design_basis"] == digest(active["input"].toObject()["design"]),
         "原设计提案账号或冻结输入无法核对");
    const auto input = active["input"].toObject();
    const auto planId = active["plan_id"].toString();
    Object receipt{{"plan_id", planId},
                   {"status", "pending"},
                   {"phase", "running"},
                   {"production_ready", false},
                   {"server_run_id", active["run_id"]},
                   {"design_basis", active["design_basis"]},
                   {"scope", input["scope"]}};
    bool terminal = false;
    try {
        const auto result = ProtectedDirector::review(store, active["run_id"].toString(), "direction_design",
                                                      input, cancel, protectedTransport_);
        receipt["service_usage"] = result["service_usage"];
        active["raw_content"] = result["content"];
        active["source_receipt_key"] = result["source_receipt_key"];
        QJsonParseError error;
        const auto response = QJsonDocument::fromJson(result["content"].toString().toUtf8(), &error);
        need(error.error == QJsonParseError::NoError && response.isObject(), "独立设计提案JSON尚未核对");
        active["response"] = response.object();
        active["proposal"] = DirectionDesign::proposal(input, response.object());
        active["status"] = "completed";
        receipt["status"] = "completed";
        receipt["phase"] = "complete";
        receipt["summary"] = Access::publicText(response.object()["summary"].toString());
        receipt["proposal_fields"] = QJsonArray::fromStringList(active["proposal"].toObject().keys());
        Array scenePlan;
        for (const auto &value : active["proposal"].toObject()["scenes"].toArray()) {
            const auto scene = value.toObject();
            Object entry;
            for (const auto key : {"id", "title", "duration"})
                if (scene.contains(key))
                    entry[key] = scene[key];
            scenePlan.append(entry);
        }
        receipt["scene_plan"] = scenePlan;
        receipt["shot_count"] = active["proposal"].toObject()["shots"].toArray().size();
        receipt["production_ready"] = false;
        receipt["instruction"] = "方案已保存为待采用提案。stage_direction传plan_"
                                 "id精确暂存，再完成其余场次及commit/readback，独立审查仍需真实执行。";
        terminal = true;
    } catch (const std::exception &failure) {
        const auto service = dynamic_cast<const ServiceFailure *>(&failure);
        terminal = !(service && service->uncertain) && !(cancel && cancel->load());
        if (service) {
            active["service_diagnostic"] = service->diagnostic;
            receipt["service_usage"] = service->diagnostic["service_usage"];
            if (!service->uncertain && service->diagnostic["code"] == "API_BUDGET_EXCEEDED" &&
                service->diagnostic["error_status"] == 402 &&
                (!service->diagnostic.contains("billing") || service->diagnostic.value("billing").isNull())) {
                receipt["code"] = "API_BUDGET_EXCEEDED";
                receipt["error_status"] = 402;
                receipt["dispatch_state"] = "not_dispatched";
                receipt["recovery_instruction"] = "独立设计在模型派发前收到历史费用限制，原请求键与plan_id已保留。核对服务状态与真实报价后，从原任务恢复本次设计。";
            }
        }
        receipt["error"] = Access::publicText(QString::fromUtf8(failure.what()));
        if (terminal) {
            receipt["status"] = "unverified";
            receipt["phase"] = "complete";
            active["status"] = "unverified";
        }
    }
    active["receipt"] = receipt;
    store.setSetting("direction-design-plan-" + planId, active);
    if (terminal) {
        if (active["status"] == "completed" || active.contains("raw_content") ||
            (!receipt["service_usage"].toArray().isEmpty() && receipt["dispatch_state"] != "not_dispatched"))
            store.setSetting(
                "completed-direction-design-" + pid + "-" +
                    digest(Object{{"owner_scope", owner}, {"input_basis", active["input_basis"]}}),
                {{"owner_scope", owner},
                 {"project_id", pid},
                 {"input_basis", active["input_basis"]},
                 {"receipt", receipt}});
        const auto saved = store.setting(activeKey);
        need(saved["plan_id"] == planId && store.compareSetSetting(activeKey, saved, {}),
             "原提案状态同期变化，请读取当前回执");
    } else
        store.setSetting(activeKey, active);
    emit changed(pid);
    return receipt;
}
