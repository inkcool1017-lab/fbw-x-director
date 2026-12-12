#include "production-overview.h"
#include "access.h"
#include <QRegularExpression>

namespace ProductionOverview {
namespace {
QString recoveryText(const QString &text) {
    static const QRegularExpression ending(QStringLiteral("[。！!？?\\s]+$"));
    auto normalized = text.trimmed();
    normalized.remove(ending);
    return normalized;
}
}

bool originalContinuationIntent(const QString &text) {
    static const QStringList phrases{
        "继续刚刚中断的任务", "继续刚才中断的任务", "继续上次中断的任务",
        "恢复刚刚中断的任务", "恢复原导演会话", "恢复原导演任务"};
    return phrases.contains(recoveryText(text));
}

bool simpleContinuationIntent(const QString &text) {
    return recoveryText(text) == "继续";
}

bool originalReceiptIntent(const QString &text) {
    return originalContinuationIntent(text) || recoveryText(text) == "核对原导演回执";
}

Object latestDirectorJob(const Array &jobs, const QString &projectId) {
    Object latest;
    for (const auto &value : jobs) {
        const auto job = value.toObject();
        if (job["kind"] != "agent" || job["project"] != projectId || job["id"].toString().isEmpty() ||
            job["payload"].toObject()["local_answer"].toBool()) continue;
        if (latest.isEmpty() || job["created"].toDouble() > latest["created"].toDouble()) latest = job;
    }
    return latest;
}

bool hasOriginalPending(const Object &job) {
    const auto pending = job["protected_pending_request"].toObject();
    const auto seq = pending["seq"].toInt(-1);
    const auto id = job["id"].toString();
    const auto project = job["project"].toString();
    return job["kind"] == "agent" && !id.isEmpty() && !project.isEmpty() && pending["role"] == "main" && seq >= 0 &&
           pending["run_id"] == id && pending["request_id"] == id + "-" + QString::number(seq) &&
           job["protected_seq"].toInt(0) == seq &&
           pending["input"].toObject()["current_project"].toObject()["id"] == project;
}

bool hasVerifiedOriginal(const Object &job) {
    if (!hasOriginalPending(job) || !QStringList{"unknown", "failed", "cancelled"}.contains(job["status"].toString())) return false;
    const auto pending = job["protected_pending_request"].toObject();
    const auto receipt = job["protected_native_receipts"].toObject();
    const auto response = receipt["response"].toObject();
    const auto calls = response["tool_calls"].toArray();
    return receipt["request_id"] == pending["request_id"] && receipt["request_hash"] == digest(pending) &&
        response["status"] == "completed" && response["run_id"] == pending["run_id"] && response["seq"] == pending["seq"] &&
        (!response.contains("request_id") || response["request_id"] == pending["request_id"]) && response["tool_calls"].isArray() &&
        (calls.isEmpty() ? response["finish_reason"] == "stop" || response["continue_required"].toBool()
                         : response["finish_reason"] == "tool_calls");
}

bool awaitsVideoUserDecision(const QString &reply) {
    return reply.contains("等你确认") || reply.contains("需要你确认") ||
           reply.contains("请你确认") || reply.contains("等你提供");
}

bool reportsOngoingVideoWork(const QString &reply) {
    if (awaitsVideoUserDecision(reply)) return false;
    static const QRegularExpression upcoming(
        "(?:正在|接下来|现在|我将|我会|我先|然后|随后)[^。！？\\r\\n]{0,40}"
        "(?:补齐|补充|保存|编写|提交|安排|排产)[^。！？\\r\\n]{0,24}"
        "(?:镜头|提示词|视频|生成任务|制作队列)");
    static const QRegularExpression saving("^\\s*(?:我)?正在保存[.。…\\s]*$");
    return upcoming.match(reply).hasMatch() || saving.match(reply).hasMatch();
}

static bool canContinueVideoWork(const Object &job) {
    if (job["kind"] != "agent" || job["protected_seq"].toInt() < 1 ||
        !job["protected_pending_request"].toObject().isEmpty() ||
        job["workspace_approval"].toObject()["state"] == "waiting" || job["stop_source"] == "user") return false;
    const auto task = job["production_task"].toObject();
    return !task.isEmpty() && !task["paused"].toBool() && task["project_id"] == job["project"] &&
        QStringList{"generic", "delivery"}.contains(task["kind"].toString());
}

bool hasVideoContinuationCheckpoint(const Object &job) {
    const auto checkpoint = job["video_progress_recheck"].toObject();
    return checkpoint["tool"] == "video_production_continuation" && checkpoint["next_seq"] == job["protected_seq"] &&
        canContinueVideoWork(job);
}

bool hasUnfinishedVideoTurn(const Object &job) {
    if (job["status"] != "succeeded")
        return QStringList{"unknown", "cancelled", "failed"}.contains(job["status"].toString()) && hasVideoContinuationCheckpoint(job);
    if (!canContinueVideoWork(job)) return false;
    const auto result = job["result"].toObject();
    return result["video_work_remaining"].isObject() ||
        ((result["completion_state"] == "incomplete" || job["receipt_check"].toObject()["status"] == "restored") &&
         reportsOngoingVideoWork(result["summary"].toString()));
}

QString directorOutcomeLabel(const Object &job) {
    if (job["status"] != "succeeded") return {};
    if (job["unified_result"].isObject() && !job["unified_director"].toBool()) return "已完成";
    const auto result = job["result"].toObject();
    if (result["completion_state"] == "partial" && result["delivery_completion"].toObject()["status"] == "waiting_original_job") {
        if (job["delivery_media_attention"].isObject()) return "原任务待核对";
        return result["delivery_completion"].toObject()["export_job_id"].isString() ? "审看版正在导出" : "等待原镜头回片";
    }
    static const QMap<QString, QString> labels{
        {"waiting_for_user", "等待你的确认"}, {"waiting_video_confirmation", "等待确认视频制作"},
        {"saved_draft", "草稿已保存"}, {"design_saved", "导演设计已保存"},
        {"partial", "部分完成"}, {"incomplete", "制作尚未完成"},
        {"submitted", "制作任务已入队"}, {"draft_exported", "审看版已导出"},
        {"continued_with_user_input", "已转交补充请求"}, {"revision_restored", "已恢复上一版"},
        {"completed_with_issues", "资产步骤结束 · 有待处理项"}, {"completed", "已完成登记的资产步骤"}};
    return labels.value(result["completion_state"].toString(), "回复结束");
}

QString directorSummary(const Object &job) {
    const auto result = job.value("result").toObject();
    auto summary = result.value("summary").toString().trimmed();
    if (result.value("completion_state") == "continued_with_user_input") {
        // Previous releases appended this client-generated sentence to genuine model text.
        static const QString legacy = "收到你刚发来的补充。我会沿用已经做好的部分，接着处理新要求。";
        if (summary == legacy) return {};
        if (summary.endsWith("\n\n" + legacy)) summary.chop(2 + legacy.size());
    }
    return summary;
}

void recordDirectorReply(Object &job, int round, const QString &text) {
    auto visible = Access::publicText(text).trimmed();
    const auto control = QJsonDocument::fromJson(visible.toUtf8()).object();
    if (control.value("asset_selection_scope").isArray() && control.value("summary").isString())
        visible = control.value("summary").toString().trimmed();
    if (visible.isEmpty()) return;
    auto replies = job.value("director_replies").toArray();
    for (const auto &entry : replies)
        if (entry.toObject().value("round") == round) return;
    replies.append(Object{{"round", round}, {"text", visible}});
    job["director_replies"] = replies;
}

QStringList directorReplies(const Object &job) {
    QStringList replies;
    for (const auto &entry : job.value("director_replies").toArray()) {
        const auto reply = entry.toObject().value("text").toString().trimmed();
        if (!reply.isEmpty() && (replies.isEmpty() || replies.last() != reply)) replies.append(reply);
    }
    return replies;
}

QList<Scene> scenes(const Object &project, const Array &media) {
    QSet<QString> knownMedia, adoptedAssets, plannedShots, editedShots;
    for (const auto &value : media) knownMedia.insert(value.toObject()["id"].toString());
    for (const auto &value : project["assets"].toArray()) {
        const auto asset = value.toObject();
        const auto adopted = asset["adopted"].toString();
        if (adopted.isEmpty()) continue;
        for (const auto &version : asset["versions"].toArray()) {
            const auto record = version.toObject();
            const auto mediaId = record["media_id"].toString();
            if (record["id"] == adopted && !mediaId.isEmpty() && knownMedia.contains(mediaId))
                adoptedAssets.insert(asset["id"].toString());
        }
    }
    for (const auto &value : project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray()) {
        const auto clip = value.toObject();
        if (clip["kind"].toString("shot") == "shot" && clip["duration"].toDouble() > 0)
            plannedShots.insert(clip["shot_id"].toString());
    }
    for (const auto &value : project["timeline"].toArray()) {
        const auto clip = value.toObject();
        if (clip["track"] == "video" && clip["out"].toDouble() > clip["in"].toDouble() &&
            knownMedia.contains(clip["media_id"].toString())) editedShots.insert(clip["shot_id"].toString());
    }

    QHash<QString, QList<Object>> sceneShots;
    for (const auto &value : project["shots"].toArray()) {
        auto shot = value.toObject();
        sceneShots[shot["scene_id"].toString()].append(shot);
    }
    QList<Scene> rows;
    for (const auto &value : project["scenes"].toArray()) {
        const auto scene = value.toObject();
        const auto id = scene["id"].toString();
        if (id.isEmpty()) continue;
        auto title = scene["title"].toString().simplified();
        if (title.isEmpty()) title = QString("第 %1 场").arg(rows.size() + 1);
        const auto &shots = sceneShots[id];
        int planned = 0, edited = 0;
        double shotDuration = 0;
        QSet<QString> bindings, missing;
        for (const auto &shot : shots) {
            const auto shotId = shot["id"].toString();
            planned += plannedShots.contains(shotId) ? 1 : 0;
            edited += editedShots.contains(shotId) ? 1 : 0;
            shotDuration += shot["duration"].toDouble();
            for (const auto &asset : shot["asset_ids"].toArray()) {
                const auto assetId = asset.toString();
                if (assetId.isEmpty()) continue;
                bindings.insert(assetId);
                if (!adoptedAssets.contains(assetId)) missing.insert(assetId);
            }
        }
        const auto count = shots.size();
        const auto seconds = scene["duration"].toDouble();
        const Phase direction = seconds > 0 ? Phase{QString("%1 秒 · 已保存").arg(seconds), "场次和计划时长已保存，可打开导演设计核对本场意图。"}
            : Phase{"待定时长", "本场已保存，计划时长尚待确定。", true};
        const Phase storyboard = count > 0 ? Phase{QString("%1 个文字镜头").arg(count), QString("正式镜表记录 %1 个摄影镜头，镜长合计 %2 秒。逐镜设计可在分镜板查看。").arg(count).arg(shotDuration)}
            : Phase{"待拆镜", "本场正式镜表还没有摄影镜头。", true};
        const Phase assets = bindings.isEmpty() ? Phase{"未记录绑定", "镜表尚未记录素材引用。本场能否纯提示词生成，需按制作设计判断。"}
            : missing.isEmpty() ? Phase{QString("%1 项已采用").arg(bindings.size()), "引用的素材均有项目内采用版本。"}
            : Phase{QString("%1 项待采用").arg(missing.size()), QString("本场引用 %1 项素材，其中 %2 项缺少可核对的采用媒体。").arg(bindings.size()).arg(missing.size()), true};
        Phase edit{"待剪辑计划", "本场尚无可核对的逐镜剪辑计划或已绑定的画面。", true};
        if (edited > 0) edit = {QString("%1 / %2 镜已入轨").arg(edited).arg(count), "已入轨数量来自项目当前视频轨。声音、内容质量和最终采用可在对应页面核对。", edited < count};
        else if (planned > 0) edit = {QString("%1 / %2 镜有计划").arg(planned).arg(count), "已记录设计时的剪辑安排，画面入轨状态待核对。", true};
        rows.append(Scene{id, title, {direction, storyboard, assets, edit}});
    }
    return rows;
}

QMap<QString, QStringList> directorJobLinks(const Array &jobs, const QString &projectId) {
    QMap<QString, QStringList> links;
    QSet<QString> taskIds, linked;
    for (const auto &value : jobs) {
        const auto job = value.toObject();
        const auto id = job["id"].toString();
        if (job["project"] != projectId || id.isEmpty()) continue;
        if (job["kind"] == "agent") links[id] = {};
        else taskIds.insert(id);
    }
    for (const auto &value : jobs) {
        const auto agent = value.toObject();
        auto list = links.find(agent["id"].toString());
        if (agent["project"] != projectId || agent["kind"] != "agent" || list == links.end()) continue;
        const auto append = [&](const Array &actions) {
            for (const auto &value : actions) {
                const auto id = value.toObject()["job_id"].toString();
                if (!taskIds.contains(id) || list->contains(id)) continue;
                list->append(id);
                linked.insert(id);
            }
        };
        append(agent["result"].toObject()["actions"].toArray());
        append(agent["actions"].toArray());
    }
    // Older batches saved the origin on each child job but omitted individual action links.
    for (const auto &value : jobs) {
        const auto task = value.toObject();
        if (task["project"] != projectId || task["kind"] == "agent") continue;
        const auto id = task["id"].toString();
        const auto origin = links.find(task["origin_agent_job"].toString());
        if (taskIds.contains(id) && !linked.contains(id) && origin != links.end()) {
            origin->append(id);
            linked.insert(id);
        }
    }
    return links;
}

Array tests() {
    Array results;
    auto check = [&](const QString &name, bool passed) { results.append(Object{{"name", name}, {"passed", passed}}); };
    const auto ended = [](const QString &outcome) {
        return directorOutcomeLabel({{"status", "succeeded"}, {"result", Object{{"completion_state", outcome}}}});
    };
    check("导演回复结束不误报制作完成，展示实际阶段结果",
          ended({}) == "回复结束" && ended("waiting_video_confirmation") == "等待确认视频制作" &&
          ended("saved_draft") == "草稿已保存" && ended("partial") == "部分完成" &&
          ended("submitted") == "制作任务已入队" &&
          directorOutcomeLabel({{"status", "failed"}, {"result", Object{{"completion_state", "completed"}}}}).isEmpty());
    check("恢复指令严格匹配，不抢占创作或混合请求",
          originalReceiptIntent(" 继续刚刚中断的任务。 ") && originalReceiptIntent("恢复原导演会话") &&
          !originalReceiptIntent("继续") && !originalReceiptIntent("继续刚刚中断的任务，改第二场灯光") &&
          originalContinuationIntent("恢复原导演任务") && !originalContinuationIntent("核对原导演回执"));
    const Object original{{"kind", "agent"}, {"project", "p"}, {"id", "earlier"}, {"created", 1}, {"status", "failed"}};
    const Object recent{{"kind", "agent"}, {"project", "p"}, {"id", "latest"}, {"created", 2}, {"status", "succeeded"}};
    const Object foreign{{"kind", "agent"}, {"project", "q"}, {"id", "foreign"}, {"created", 3}};
    auto local = recent; local["created"] = 4; local["id"] = "status-query"; local["payload"] = Object{{"local_answer", true}};
    check("恢复目标不受旧任务更新顺序、状态查询和其他项目影响", latestDirectorJob(Array{original, foreign, local, recent}, "p") == recent);
    const auto receipt = [](const QString &id) { return Object{{"job_id", id}}; };
    auto assetRun = recent;
    assetRun["result"] = Object{{"actions", Array{receipt("single"), receipt("wrong-project"), receipt("single")}}};
    assetRun["actions"] = Array{receipt("running")};
    const auto task = [](const QString &id, const QString &pid, const QString &state) {
        return Object{{"id", id}, {"project", pid}, {"kind", "generation"}, {"status", state}, {"origin_agent_job", "latest"}};
    };
    const auto links = directorJobLinks(Array{task("completed-batch", "p", "succeeded"), task("single", "p", "succeeded"),
        assetRun, task("running", "p", "running"), task("failed-batch", "p", "failed"), task("wrong-project", "q", "succeeded")}, "p");
    check("导演对话复用已保存的批量资产回执，合并运行与完成记录且不跨项目", links.value("latest") ==
        QStringList{"single", "running", "completed-batch", "failed-batch"});
    auto verified = original;
    const Object pending{{"role", "main"}, {"run_id", "earlier"}, {"request_id", "earlier-0"}, {"seq", 0},
        {"input", Object{{"current_project", Object{{"id", "p"}}}}}};
    verified["protected_pending_request"] = pending;
    verified["protected_native_receipts"] = Object{{"request_id", "earlier-0"}, {"request_hash", digest(pending)},
        {"response", Object{{"status", "completed"}, {"run_id", "earlier"}, {"seq", 0}, {"tool_calls", Array{}}, {"finish_reason", "stop"}}}};
    auto changed = verified; auto otherRequest = pending; otherRequest["input"] = Object{{"current_project", Object{{"id", "p"}, {"revision", 1}}}};
    changed["protected_pending_request"] = otherRequest;
    check("聊天续作只复用已核对的原回执", hasVerifiedOriginal(verified) && !hasVerifiedOriginal(changed) && !hasVerifiedOriginal(original));
    const Object oldScene{{"id", "a"}, {"duration", 6}};
    const Object unplanned{{"id", "b"}, {"title", "夜景"}};
    const Object shot{{"id", "s"}, {"scene_id", "a"}, {"duration", 6}, {"asset_ids", Array{"asset"}}};
    const Object clip{{"kind", "shot"}, {"shot_id", "s"}, {"duration", 6}};
    Object asset{{"id", "asset"}, {"adopted", "v"}, {"versions", Array{Object{{"id", "v"}, {"media_id", "m"}}}}};
    Object project{{"scenes", Array{oldScene, unplanned}}, {"shots", Array{shot}}, {"assets", Array{asset}},
        {"bible", Object{{"edit_plan", Object{{"clips", Array{clip}}}}}}};
    const auto rows = scenes(project, {});
    check("制作总览区分逐镜计划、文字镜、素材缺口和未规划场次",
          rows.size() == 2 && rows[0].title == "第 1 场" && !rows[0].phases[1].needsAttention &&
          rows[0].phases[2].needsAttention && rows[0].phases[3].label == "1 / 1 镜有计划" &&
          rows[1].phases[1].needsAttention);
    project["timeline"] = Array{Object{{"track", "video"}, {"shot_id", "s"}, {"media_id", "video"}, {"in", 0}, {"out", 6}}};
    const auto linked = scenes(project, Array{Object{{"id", "m"}}, Object{{"id", "video"}}});
    check("制作总览只计入真实采用媒体和实际视频入轨", linked.size() == 2 &&
          !linked[0].phases[2].needsAttention && linked[0].phases[3].label == "1 / 1 镜已入轨" &&
          scenes(project, {})[0].phases[3].label == "1 / 1 镜有计划");
    return results;
}
}
