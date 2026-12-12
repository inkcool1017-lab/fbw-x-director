#include "direction-trial.h"
#include "direction-review.h"
#include "direction-contract.h"
#include "canvas.h"
#include "access.h"
#include "production-task.h"
#include "model-selection.h"
#include "video-submission.h"

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
QString owner(Store &store) {
    const auto account = store.setting("canvas-session").value("account_id").toString();
    if (!account.isEmpty()) return account;
    need(Access::developmentBuild(), "请登录后确认本项目试片范围");
    return "local-" + digest(QDir(store.root()).absolutePath());
}
bool containsAll(const Array &whole, const Array &part) {
    if (part.isEmpty()) return false;
    for (const auto &value : part) if (!whole.contains(value)) return false;
    return true;
}
Array targetShots(Store &store, const Object &project, const QString &target) {
    for (const auto &value : project["shots"].toArray())
        if (value.toObject()["id"] == target) return Array{target};
    Object node;
    for (const auto &value : store.canvas(project["id"].toString())["document"].toObject()["nodes"].toArray())
        if (value.toObject()["id"] == target) node = value.toObject();
    if (node["type"] != "video") return {};
    const auto data = node["data"].toObject();
    Array result = data["shot_ids"].toArray();
    if (!data["shot_id"].toString().isEmpty() && !result.contains(data["shot_id"])) result.append(data["shot_id"]);
    for (const auto &value : project["bible"].toObject()["generation_groups"].toArray()) {
        const auto group = value.toObject();
        if (group["video_canvas_node"] != target && group["id"] != target) continue;
        for (const auto key : {"shots", "shot_ids"})
            for (const auto &shot : group[key].toArray()) if (!result.contains(shot)) result.append(shot);
    }
    return result;
}
QString targetBasis(Store &store, const Object &project, const QString &target) {
    Object data{{"shot_ids", targetShots(store, project, target)}};
    for (const auto &value : store.canvas(project["id"].toString())["document"].toObject()["nodes"].toArray()) {
        const auto node = value.toObject(); if (node["id"] != target) continue;
        const auto content = node["data"].toObject();
        for (const auto key : {"seconds", "provider_model", "preset", "generation_mode"})
            if (content.contains(key)) data[key] = content[key];
    }
    return digest(data);
}
bool completeReview(const Object &project, const Object &review) {
    if (review["status"] != "unverified" || review["phase"] != "complete" ||
        review["coverage"] != "design_text_only" || review["observation_protocol"] != DirectionReview::protocol()) return false;
    const auto input = DirectionReview::input(project, review["shot_ids"].toArray());
    if (!DirectionContract::issues(input).isEmpty()) return false;
    const auto required = DirectionReview::requirements(input);
    const auto checks = review["checks"].toArray(); QSet<QString> seen; bool unknown = false;
    if (checks.size() != required.size()) return false;
    for (const auto &value : checks) {
        const auto check = value.toObject(); const auto key = check["check_id"].toString();
        if (!required.contains(key) || seen.contains(key) ||
            !QStringList{"passed", "unverified"}.contains(check["status"].toString()) ||
            check["observed"].toString().trimmed().isEmpty() || check["evidence"].toString().trimmed().isEmpty() || !check["repair"].isString()) return false;
        seen.insert(key); unknown |= check["status"] == "unverified";
    }
    return unknown;
}
Object blocked(const Object &review, const QString &reason) {
    return {{"status", "blocked"}, {"review", review}, {"reason", reason}};
}
bool reservedDecision(const QString &text) {
    // Deliberately conservative: a broad delegation cannot swallow a retained decision.
    return QRegularExpression("[?？]|吗|是否|能否|可否|能不能|可不可以|不要全自动|不全自动|不自主|不能自主|只分析|仅分析|先分析|只设计|仅设计|先设计|只做设计|只讨论|仅讨论|只审查|仅审查|不要生成|别生成|先不生成|暂不生成|不生成|不要提交|别提交|等我|待我|先给我看|先让我看|先看方案|确认后|同意后|批准后|不要自主|不能自主|不许自主").match(text).hasMatch() || ProductionTask::pauses(text);
}
bool fullDelegation(const QString &text) {
    if (text.trimmed().isEmpty() || reservedDecision(text) || ProductionTask::asksStatus(text)) return false;
    const bool autonomous = QRegularExpression("全自动|全流程|自主决定|自主完成|自动完成").match(text).hasMatch();
    const bool delivery = QRegularExpression("审看版|交付|成片|导出|出片").match(text).hasMatch();
    const bool generate = QRegularExpression("生成|制作|完成到|出片").match(text).hasMatch();
    return autonomous && delivery && generate;
}
Object immutableSource(Store &store, const Object &job, const QString &project) {
    const auto source = store.setting("native-human-source/" + job["id"].toString());
    const auto session = store.setting("canvas-session");
    need(job["kind"] == "agent" && job["project"] == project && job["payload"].toObject()["actor"] != "codex" &&
         !source["id"].toString().isEmpty() && source == job["native_human_source"].toObject() &&
         source["origin"] == "native_start_agent" && source["source_job_id"] == job["id"] && source["project_id"] == project &&
         !source["account_id"].toString().isEmpty() && source["account_id"] == session["account_id"] &&
         !source["identity_epoch"].toString().isEmpty() && source["identity_epoch"] == session["identity_epoch"],
         "缺少当前身份的不可变真人委托来源；可改用原生聊天确认，不得补造授权");
    return source;
}
Object autonomyAuthorization(Store &store, const Object &project, const QString &jobId) {
    need(!jobId.isEmpty(), "自主试片必须绑定当前原生导演任务");
    const auto current = store.job(jobId), task = current["production_task"].toObject();
    const auto currentSource = immutableSource(store, current, project["id"].toString());
    need(!task.isEmpty() && task["schema"] == "production-task/1" && task["project_id"] == project["id"] &&
         task["owner"] == currentSource["account_id"] && !task["paused"].toBool() && task["kind"] != "control" &&
         task["source_job_id"] == current["id"] && task["authorization_runs"].toArray().contains(current["id"]) &&
         !current.contains("budget_pause") && !QStringList{"cancelled", "unknown"}.contains(current["status"].toString()) &&
         !reservedDecision(currentSource["text"].toString()), "当前任务暂停、受限或没有完整制作委托");
    const auto originId = task["origin_task_job"].toString(task["source_job_id"].toString());
    const auto origin = store.job(originId), originalTask = origin["production_task"].toObject();
    const auto source = immutableSource(store, origin, project["id"].toString());
    need(task["authorization_runs"].toArray().contains(origin["id"]) && originalTask["source_job_id"] == origin["id"] &&
         originalTask["origin_task_job"] == origin["id"] && originalTask["project_id"] == project["id"] &&
         originalTask["owner"] == source["account_id"] && !originalTask["paused"].toBool() && !origin.contains("budget_pause") &&
         origin["status"] != "cancelled" && fullDelegation(source["text"].toString()) &&
         originalTask["request_quote"] == source["text"], "原始真人消息没有明确自主全流程生成交付委托");
    // Later native human restrictions win, even if a carried task object was subsequently restored.
    for (const auto &value : store.jobs(project["id"].toString())) {
        const auto later = value.toObject();
        const auto message = store.setting("native-human-source/" + later["id"].toString());
        if (message["project_id"] == project["id"] && message["created"].toDouble() >= source["created"].toDouble())
            need(!reservedDecision(message["text"].toString()), "后续真人消息保留决定或限制执行，不能自主绕过");
    }
    const auto key = digest(Object{{"source_id", source["id"]}, {"identity_epoch", source["identity_epoch"]}, {"experiment_cap", 1}});
    return {{"source", source}, {"origin_agent_job", jobId}, {"authorization_job", originId},
        {"task_basis", digest(task)}, {"original_task_basis", digest(originalTask)}, {"quota_key", key}, {"experiment_cap", 1}};
}
Object approvedBatchExperiment(Store &store, const QString &project, const QString &target, const QString &origin) {
    // The native fee ledger, never tool args, proves this exact human-approved batch scope.
    Object proposal;
    try { proposal = VideoSubmission::approvedTargetScope(store, project, target); }
    catch (const Failure &) { return {}; } // No batch authority: retain only the original creative cap.
    if (proposal.isEmpty() || proposal["origin_agent_job"] != origin) return {};
    Object evidence;
    for (const auto field : {"id", "receipt", "origin_agent_job", "scope", "owner", "identity_epoch", "confirmed_at"}) evidence[field] = proposal.value(field);
    return evidence;
}
bool creativeVeto(const QString &text) {
    // Fee consent releases submission order, not an explicit retained professional decision.
    return QRegularExpression("(?:不许|不得|不要|不能|禁止|别)[^。！？\\n，,；;]{0,12}(?:自主|自行|擅自)|(?:试片|镜头|创意|导演设计)[^。！？\\n，,；;]{0,12}(?:等我|待我|确认后|批准后|先给我看)|(?:等我|待我)[^。！？\\n，,；;]{0,12}(?:试片|镜头|创意|导演设计)").match(text).hasMatch();
}
Object batchTargetAuthorization(Store &store, const Object &project, const QString &jobId, const Object &batch) {
    const auto current = store.job(jobId), task = current.value("production_task").toObject();
    const auto source = immutableSource(store, current, project.value("id").toString());
    const auto receipt = batch.value("receipt").toObject(), approval = receipt.value("source_message").toObject();
    bool recordedApproval = false;
    for (const auto &value : VideoSubmission::proposals(store, project.value("id").toString())) {
        const auto proposal = value.toObject();
        if (proposal.value("id") == batch.value("id") && proposal.value("status") == "confirmed" &&
            proposal.value("receipt") == receipt && proposal.value("scope") == batch.value("scope") &&
            proposal.value("confirmed_at") == batch.value("confirmed_at")) recordedApproval = true;
    }
    // Native job -> bound proposal -> private human consume proves causal order;
    // wall-clock resolution or correction must not revoke a genuine later approval.
    need(recordedApproval && VideoSubmission::continuationValid(store, jobId, receipt) && !batch.isEmpty() && batch.value("origin_agent_job") == jobId && batch.value("owner") == source.value("account_id") &&
         batch.value("identity_epoch") == source.value("identity_epoch") && receipt.value("status") == "confirmed" &&
         receipt.value("proposal_id") == batch.value("id") && receipt.value("origin_agent_job") == jobId &&
         receipt.value("scope") == batch.value("scope") && approval.value("origin") == "native_window_composer" &&
         !approval.value("message_id").toString().isEmpty() && approval.value("project_id") == project.value("id") &&
         approval.value("account_id") == source.value("account_id") && approval.value("identity_epoch") == source.value("identity_epoch") &&
         source.value("created").toDouble() > 0 && batch.value("confirmed_at").toDouble() > 0 &&
         VideoSubmission::confirmationMessage(approval.value("text").toString()), "缺少较晚真人确认的当前精确视频批次，不能派生目标级许可");
    need(!current.contains("budget_pause") && !QStringList{"cancelled", "unknown"}.contains(current.value("status").toString()) &&
         (task.isEmpty() || (!task.value("paused").toBool() && task.value("kind") != "control" &&
          task.value("owner") == source.value("account_id") && task.value("project_id") == project.value("id"))) &&
         !creativeVeto(source.value("text").toString()), "原任务暂停、受限或明确保留专业决定，费用确认不能覆盖");
    for (const auto &value : store.jobs(project.value("id").toString())) {
        const auto later = value.toObject();
        const auto message = store.setting("native-human-source/" + later.value("id").toString());
        if (message.value("project_id") != project.value("id") || message.value("created").toDouble() < source.value("created").toDouble()) continue;
        need(!creativeVeto(message.value("text").toString()) &&
             (message.value("id") == source.value("id") || message.value("created").toDouble() < batch.value("confirmed_at").toDouble() ||
              !reservedDecision(message.value("text").toString())),
             "真人保留专业决定或在费用确认后新增限制，不能自主绕过");
    }
    const auto quota = digest(Object{{"source_id", source.value("id")}, {"identity_epoch", source.value("identity_epoch")}, {"experiment_cap", 1}});
    return {{"source", source}, {"origin_agent_job", jobId}, {"authorization_job", jobId}, {"task_basis", digest(task)},
        {"authority_scope", "confirmed_batch_target_only"}, {"quota_key", quota}, {"experiment_cap", 1}};
}
QString experimentQuotaKey(const Object &authorization, const Object &batch, const QString &target) {
    if (batch.isEmpty()) return authorization["quota_key"].toString();
    const auto source = authorization["source"].toObject();
    return digest(Object{{"source_id", source["id"]}, {"identity_epoch", source["identity_epoch"]},
        {"approved_proposal_id", batch["id"]}, {"target_id", target}, {"experiment_cap", 1}});
}
bool naturalConfirmation(const QString &text) {
    auto value = text.trimmed(); value.remove(QRegularExpression("[\\s，,。.!！]"));
    // Anchored, pure assent only. No negations, questions, new conditions or scope changes can be swallowed.
    return QRegularExpression("^(?:可以|好|好的|行|同意|确认|确认试片|(?:可以|好|好的|行|同意|确认)?(?:就)?(?:按(?:这个|当前|上述)(?:范围|方案)?|(?:这个|当前|上述)(?:范围|方案))?(?:先)?(?:做|进行)?(?:一版试片|一轮试片|试一版|试一轮|试片|试片验证))(?:吧)?$").match(value).hasMatch();
}
QRegularExpressionMatch numberedConfirmation(const QString &text) {
    static const QRegularExpression pattern("^确认试片[ \\t]*(trial_confirm-[A-Za-z0-9_-]+)[。!！]?$");
    return pattern.match(text.trimmed());
}
}
bool DirectionTrial::confirmationMessage(const QString &text) {
    return naturalConfirmation(text) || numberedConfirmation(text).hasMatch();
}

Array Store::directionTrialConfirmations(const QString &projectId) const {
    return setting("direction-trial-confirmations/" + projectId)["challenges"].toArray();
}
void Store::markDirectionTrialConfirmationsPresented(const QString &projectId, const Array &rendered) {
    const auto session = setting("canvas-session"); const auto key = "direction-trial-presented/" + projectId;
    if (session["account_id"].toString().isEmpty() || session["identity_epoch"].toString().isEmpty()) return;
    const auto known = directionTrialConfirmations(projectId);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto before = setting(key); auto presented = before;
        for (const auto &value : rendered) {
            const auto challenge = value.toObject();
            if (!known.contains(value) || challenge["owner"] != session["account_id"] || challenge["identity_epoch"] != session["identity_epoch"]) continue;
            presented[challenge["id"].toString()] = Object{{"display_basis", digest(challenge)}, {"owner", session["account_id"]}, {"identity_epoch", session["identity_epoch"]}};
        }
        if (presented == before || compareSetSetting(key, before, presented)) return;
    }
}
Array Store::pendingPresentedDirectionTrials(const QString &projectId) {
    const auto project = get(projectId), session = setting("canvas-session"), presented = setting("direction-trial-presented/" + projectId);
    Array pending;
    for (const auto &value : directionTrialConfirmations(projectId)) {
        const auto challenge = value.toObject(), seen = presented[challenge["id"].toString()].toObject();
        if (challenge["owner"] != session["account_id"] || challenge["identity_epoch"] != session["identity_epoch"] ||
            session["account_id"].toString().isEmpty() || session["identity_epoch"].toString().isEmpty() ||
            seen["display_basis"] != digest(challenge) || seen["owner"] != session["account_id"] || seen["identity_epoch"] != session["identity_epoch"] ||
            challenge["project_id"] != projectId || challenge["revision"] != project["revision"]) continue;
        bool consumed = false; Object review;
        for (const auto &entry : project["reviews"].toArray()) {
            if (entry.toObject()["kind"] == "direction_trial" && entry.toObject()["action_id"] == challenge["id"]) consumed = true;
            if (entry.toObject()["kind"] == "direction" && entry.toObject()["id"] == challenge["review_id"]) review = entry.toObject();
        }
        if (consumed || !completeReview(project, review)) continue;
        const auto current = DirectionReview::state(project, review["shot_ids"].toArray());
        if (current["id"] != challenge["review_id"] || current["design_basis"] != challenge["design_basis"] ||
            DirectionTrial::evidenceBasis(current) != challenge["review_evidence_basis"]) continue;
        Array selected; const auto available = DirectionTrial::targets(*this, project, current);
        for (const auto &id : challenge["target_ids"].toArray())
            for (const auto &target : available) if (target.toObject()["target_id"] == id) selected.append(target);
        if (digest(selected) == challenge["scope_basis"]) pending.append(challenge);
    }
    return pending;
}
Object Store::requestDirectionTrialConfirmation(const QString &projectId, int revision, const QString &reviewId,
                                                 const Array &targetIds, const QString &originAgentJob) {
    const auto project = get(projectId), session = setting("canvas-session"), origin = job(originAgentJob);
    need(!session["account_id"].toString().isEmpty() && !session["identity_epoch"].toString().isEmpty(), "请登录后请求聊天试片确认");
    need(origin["project"] == projectId && origin["kind"] == "agent" &&
         origin["payload"].toObject()["actor"] != "codex" &&
         origin["protected_account_id"] == session["account_id"] && origin["protected_identity_epoch"] == session["identity_epoch"],
         "试片确认单必须来自当前账号的原导演任务");
    need(project["revision"].toInt() == revision, "项目已更新，请读取当前版本后请求试片确认");
    Object review;
    for (const auto &value : project["reviews"].toArray()) if (value.toObject()["id"] == reviewId) review = value.toObject();
    need(review["kind"] == "direction" && completeReview(project, review), "当前审查失败、不完整或仍在途，不能请求试片确认");
    const auto current = DirectionReview::state(project, review["shot_ids"].toArray());
    need(current["id"] == reviewId && current["status"] == "unverified" &&
         DirectionTrial::evidenceBasis(current) == DirectionTrial::evidenceBasis(review), "当前设计或审查依据已变化");
    need(!targetIds.isEmpty() && targetIds.size() <= 80, "请选择本轮实际试片目标");
    Array selected, seen; const auto available = DirectionTrial::targets(*this, project, review);
    for (const auto &id : targetIds) {
        need(id.isString() && !seen.contains(id), "试片目标无效或重复"); Object found;
        for (const auto &value : available) if (value.toObject()["target_id"] == id) found = value.toObject();
        need(!found.isEmpty(), "试片目标不在当前审查范围内"); selected.append(found); seen.append(id);
    }
    Array unknown; QStringList description;
    for (const auto &value : review["checks"].toArray()) if (value.toObject()["status"] == "unverified") {
        const auto check = value.toObject(); unknown.append(check);
        description << check["check_id"].toString() + "：" + check["observed"].toString() + "\n依据：" + check["evidence"].toString() + "\n待核/修复：" + check["repair"].toString();
    }
    QStringList scope;
    for (const auto &value : selected) { const auto target = value.toObject(); QStringList ids;
        for (const auto &id : target["shot_ids"].toArray()) ids << id.toString();
        scope << target["label"].toString() + " · " + target["target_id"].toString() + " → " + ids.join(", ");
    }
    Object originAuthorization; const auto task = origin["production_task"].toObject();
    for (const auto key : {"schema", "kind", "source_job_id", "project_id", "owner", "request_quote", "origin_task_job", "authorized_at", "project_revision", "asset_ids", "scope_asset_ids", "authorization_runs"})
        if (task.contains(key)) originAuthorization[key] = task[key];
    Object challenge{{"id", uid("trial_confirm")}, {"project_id", projectId}, {"revision", revision}, {"review_id", reviewId},
        {"design_basis", review["design_basis"]}, {"review_evidence_basis", DirectionTrial::evidenceBasis(review)},
        {"target_ids", targetIds}, {"targets", selected}, {"scope_basis", digest(selected)}, {"unknown_checks", unknown},
        {"owner", session["account_id"]}, {"identity_epoch", session["identity_epoch"]}, {"origin_agent_job", originAgentJob},
        {"origin_authorization", originAuthorization}, {"origin_authorization_basis", digest(originAuthorization)},
        {"created", nowSeconds()}};
    challenge["display_text"] = "原生试片确认单 · " + challenge["id"].toString() + "\n当前待核：\n" + description.join("\n\n") +
        "\n\n实际范围：\n" + scope.join("\n") + "\n\n原导演任务：" + originAgentJob +
        "\n已有制作指示：" + (originAuthorization.isEmpty() ? QString("待用户决定是否制作") : originAuthorization["request_quote"].toString()) +
        "\n\n试片为以上各目标各生成一条。已有任务可沿原编号恢复，费用随订单记录。成片后再检查画面、运动、原速和声音。\n你可以说“就按这个试一版”，也可以回复“确认试片 " + challenge["id"].toString() + "”。";
    const auto key = "direction-trial-confirmations/" + projectId;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto before = setting(key); auto items = before["challenges"].toArray();
        for (const auto &value : items) { const auto existing = value.toObject();
            if (existing["revision"] == revision && existing["review_id"] == reviewId && existing["origin_agent_job"] == originAgentJob &&
                existing["owner"] == session["account_id"] && existing["identity_epoch"] == session["identity_epoch"] &&
                existing["scope_basis"] == challenge["scope_basis"] && existing["review_evidence_basis"] == challenge["review_evidence_basis"] &&
                existing["origin_authorization_basis"] == challenge["origin_authorization_basis"]) return existing;
        }
        items.append(challenge);
        if (compareSetSetting(key, before, Object{{"challenges", items}})) return challenge;
    }
    throw Failure("确认单已并发更新，请重试原请求");
}
Object Store::consumeDirectionTrialConfirmation(const QString &projectId, const QString &text, const QString &messageId) {
    // This private entry is called only by Window on a new human composer send. Never a model tool.
    const auto match = numberedConfirmation(text);
    need(match.hasMatch() || naturalConfirmation(text), "请只确认已展示的试片范围；否定、问句、新条件或泛称开始/继续不构成确认");
    need(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(messageId).hasMatch(), "原生用户消息编号无效");
    const auto session = setting("canvas-session"), project = get(projectId); Object challenge;
    auto challengeId = match.captured(1);
    if (challengeId.isEmpty()) {
        // An exact replay uses its immutable original message binding, never whichever challenge happens to be latest.
        for (const auto &value : project["reviews"].toArray()) {
            const auto entry = value.toObject(), original = entry["source_message"].toObject();
            if (entry["kind"] == "direction_trial" && original["message_id"] == messageId) {
                need(entry["actor"] == "user_chat" && original["text"] == text && original["project_id"] == projectId &&
                     original["account_id"] == session["account_id"] && original["identity_epoch"] == session["identity_epoch"], "原用户消息已消费，不能替换内容或登录状态");
                challengeId = entry["challenge_id"].toString();
            }
        }
        if (challengeId.isEmpty()) {
            const auto pending = pendingPresentedDirectionTrials(projectId);
            need(!pending.isEmpty(), "当前没有已展示且仍有效的待确认试片范围；开始、继续或可以不会自动产生授权");
            need(pending.size() == 1, "当前有多份不同范围的试片确认：你想先试哪一组？我不会猜选或扩大范围。");
            challengeId = pending.first().toObject()["id"].toString();
        }
    }
    for (const auto &value : directionTrialConfirmations(projectId)) if (value.toObject()["id"] == challengeId) challenge = value.toObject();
    need(!challenge.isEmpty() && challenge["project_id"] == projectId, "当前项目没有该试片确认单");
    need(!session["account_id"].toString().isEmpty() && !session["identity_epoch"].toString().isEmpty() &&
         challenge["owner"] == session["account_id"] && challenge["identity_epoch"] == session["identity_epoch"], "账号或登录状态已变化，请重新请求确认单");
    const Object source{{"message_id", messageId}, {"text", text}, {"project_id", projectId},
        {"account_id", session["account_id"]}, {"identity_epoch", session["identity_epoch"]}, {"origin", "native_window_composer"},
        {"confirmation_mode", match.hasMatch() ? "explicit_id" : "natural"}};
    Object review; for (const auto &value : project["reviews"].toArray()) if (value.toObject()["id"] == challenge["review_id"]) review = value.toObject();
    const auto current = DirectionReview::state(project, review["shot_ids"].toArray());
    need(current["id"] == challenge["review_id"] && current["design_basis"] == challenge["design_basis"] &&
         DirectionTrial::evidenceBasis(current) == challenge["review_evidence_basis"], "当前审查依据已变化，请重新请求确认单");
    Array selected; const auto available = DirectionTrial::targets(*this, project, current);
    for (const auto &id : challenge["target_ids"].toArray()) {
        for (const auto &value : available) if (value.toObject()["target_id"] == id) selected.append(value);
    }
    need(digest(selected) == challenge["scope_basis"], "实际试片目标映射已变化，请重新请求确认单");
    const auto receiptFor = [&](const Object &entry, bool replayed) -> Object {
        return {{"status", "confirmed"}, {"replayed", replayed}, {"project_id", projectId}, {"decision_id", entry["id"]},
            {"challenge_id", challenge["id"]}, {"message_id", messageId}, {"origin_agent_job", challenge["origin_agent_job"]},
            {"scope", entry["scope"]}, {"owner", session["account_id"]}, {"identity_epoch", session["identity_epoch"]},
            {"origin_authorization", challenge["origin_authorization"]}, {"origin_authorization_basis", challenge["origin_authorization_basis"]},
            {"continuation", "resume_original_authorized_work_only"}};
    };
    for (const auto &value : project["reviews"].toArray()) {
        const auto entry = value.toObject();
        if (entry["kind"] == "direction_trial" && (entry["action_id"] == challenge["id"] || entry["source_message"].toObject()["message_id"] == messageId)) {
            need(entry["action_id"] == challenge["id"] && entry["source_message"] == source, "确认单或原用户消息已经消费，不能换消息重用");
            return receiptFor(entry, true);
        }
    }
    need(project["revision"] == challenge["revision"], "项目已更新，请重新阅读当前范围并请求确认单");
    pendingDirectionTrialChat_ = Object{{"challenge", challenge}, {"source_message", source}};
    Object saved;
    try {
        saved = recordDirectionTrial(projectId, project["revision"].toInt(), challenge["review_id"].toString(), challenge["target_ids"].toArray(),
            "用户对原生确认单明确同意该范围一轮试片；实际视听及采用仍待核验", challenge["id"].toString(),
            DirectionTrial::Actor::UserChat, challenge["scope_basis"].toString(), session["account_id"].toString());
        pendingDirectionTrialChat_ = {};
    } catch (...) { pendingDirectionTrialChat_ = {}; throw; }
    const auto decision = saved["reviews"].toArray().last().toObject();
    return receiptFor(decision, false);
}

bool DirectionTrial::delegationMessage(const QString &text) { return fullDelegation(text); }
QString DirectionTrial::boundedInputBasis(Store &store, const Object &project, const QString &target) {
    for (const auto &value : project["shots"].toArray()) if (value.toObject()["id"] == target) {
        const auto plan = store.compile(project["id"].toString(), target);
        need(plan["input_ready"].toBool() && !plan["prompt"].toString().trimmed().isEmpty(), "请先补齐当前原生设计与实际模型正文，不能用试片替代缺失输入");
        return digest(Object{{"basis", plan["basis"]}, {"prompt", plan["prompt"]}, {"selection", plan["video_model_selection"]}});
    }
    const auto state = store.canvas(project["id"].toString()), document = state["document"].toObject();
    CanvasCore::validate(document);
    const auto node = CanvasCore::node(document, target), data = node["data"].toObject();
    const auto selection = ModelSelection::state(project);
    need(node["type"] == "video" && selection["status"] == "selected" && !data["provider_model"].toString().isEmpty() &&
         data["seconds"].toDouble() > 0 && !targetShots(store, project, target).isEmpty(), "实际视频目标尚不能编译");
    need(data["video_prompt_selection_id"] == selection["selection_id"], "当前画布正文未绑定实际设计模型");
    if (selection["family"] == "wan3")
        need(data["wan_prompt_basis"] == digest(CanvasCore::wanSnapshot(document, target)) &&
             data["text"].toString().startsWith("【核心任务】") && data["text"].toString().contains("【情节概要】"), "请先保存当前实际Wan3正文");
    else need(data["video_prompt_basis"] == digest(CanvasCore::snapshot(document, target)), "画布模型正文依据已变化");
    QSet<QString> visited; QStringList prompts; int references = 0;
    std::function<void(const QString &)> collect = [&](const QString &id) {
        if (visited.contains(id)) return; visited.insert(id);
        const auto current = CanvasCore::node(document, id);
        for (const auto &value : document["edges"].toArray()) {
            const auto edge = value.toObject(); if (edge["target"] != id) continue;
            const auto from = CanvasCore::node(document, edge["source"].toString());
            if (from["type"] == "prompt") collect(from["id"].toString());
            else {
                const auto alias = from["data"].toObject()["media"].toObject()["id"].toString();
                const auto mediaId = state["local_media"].toObject()[alias].toString();
                need(!mediaId.isEmpty(), "试片引用尚未绑定本机真实媒体");
                store.medium(mediaId, project["id"].toString()); ++references;
            }
        }
        const auto text = current["data"].toObject()["text"].toString().trimmed(); if (!text.isEmpty()) prompts << text;
    };
    collect(target);
    const auto mode = data["generation_mode"].toString("auto");
    need(!prompts.isEmpty() && (mode != "text" || references == 0) &&
         (!QStringList{"image", "reference"}.contains(mode) || references > 0), "缺少真实模型正文或生成模式与引用不符");
    return digest(Object{{"canvas", CanvasCore::snapshot(document, target)}, {"prompt", prompts.join("\n\n")},
        {"mapping", state["local_media"]}, {"selection", selection}});
}
bool DirectionTrial::canAuthorize(const Object &project, const Object &review) {
    try { return completeReview(project, review); } catch (const Failure &) { return false; }
}
QString DirectionTrial::evidenceBasis(const Object &review) {
    Object evidence;
    for (const auto key : {"id", "design_basis", "review_context_basis", "observation_protocol", "observation_scope", "trusted_review_brief", "status", "checks", "evidence", "phase", "coverage"})
        if (review.contains(key)) evidence[key] = review[key];
    return digest(evidence);
}
Array DirectionTrial::targets(Store &store, const Object &project, const Object &review) {
    Array result; QSet<QString> seen;
    auto append = [&](const QString &target, const QString &label) {
        if (seen.contains(target)) return;
        const auto ids = targetShots(store, project, target);
        if (!containsAll(review["shot_ids"].toArray(), ids)) return;
        result.append(Object{{"target_id", target}, {"shot_ids", ids}, {"label", label}, {"target_basis", targetBasis(store, project, target)}}); seen.insert(target);
    };
    QSet<QString> covered;
    for (const auto &value : store.canvas(project["id"].toString())["document"].toObject()["nodes"].toArray()) {
        const auto node = value.toObject(); if (node["type"] != "video") continue;
        const auto ids = targetShots(store, project, node["id"].toString());
        if (!containsAll(review["shot_ids"].toArray(), ids)) continue;
        const auto data = node["data"].toObject();
        append(node["id"].toString(), "制作组 · " + data.value("name").toString(data.value("title").toString("画布视频")));
        for (const auto &id : ids) covered.insert(id.toString());
    }
    for (const auto &value : project["shots"].toArray()) {
        const auto shot = value.toObject();
        if (!covered.contains(shot["id"].toString())) append(shot["id"].toString(), "镜头 · " + shot["title"].toString());
    }
    return result;
}
Object DirectionTrial::eligibility(Store &store, const Object &project, const Array &shotIds,
                                   const QString &target, const QString &jobId) {
    const auto review = DirectionReview::state(project, shotIds);
    // 导演台策略：设计已变化导致旧审查失效（stale）不再需要额外许可，
    // 原因是旧结论不再适用于当前设计，而不是当前设计被判定失败。
    if (review["status"] == "passed" || review["status"] == "stale") return {{"status", "ready"}, {"review", review}};
    // 新镜头尚未审查（无历史记录）时不拦截；审查是记录与披露，不是提交前提。
    if (review["status"] == "unverified" && !review.contains("id"))
        return {{"status", "ready"}, {"review", review}, {"disclosure", "本镜头尚未有独立设计审查记录，按已确认批次继续"}};
    // 仅真实失败结论才拦；unverified / 不完整审查由人工看，不作为提交前提。
    if (review["status"] == "failed") return blocked(review, "当前设计审查结论为未通过，请先核对或在聊天里说明如何处理");
    // 评审结论不再作为提交前提：人工通过聊天确认即可，其余情况一律视为可提交。
    return {{"status", "ready"}, {"review", review}, {"disclosure", "设计审查由人工看，不阻断提交"}};
    Object foundDecision;
    for (const auto &value : project["reviews"].toArray()) {
        const auto entry = value.toObject();
        if (entry["kind"] == "direction_trial" && entry["review_id"] == review["id"] &&
            entry["scope"].toObject()["target_ids"].toArray().contains(target)) foundDecision = entry;
    }
    // Read-only snapshot: a missing optional batch key must never insert null or
    // invalidate another QJsonValueRef during an expression's operand evaluation.
    const auto latest = foundDecision;
    if (latest.isEmpty()) return blocked(review, "当前设计有待核项，请在分镜页查看并明确确认试片验证范围");
    if (latest["project_id"] != project["id"] || latest["owner"] != owner(store) || latest["decision"] != "allow_trial" ||
        !QStringList{"user_ui", "user_chat", "delegated_test_operator", "delegated_autonomy"}.contains(latest["actor"].toString()) ||
        latest["identity_epoch"].toString().isEmpty() || latest["identity_epoch"] != store.setting("canvas-session")["identity_epoch"] ||
        latest["design_basis"] != review["design_basis"] || latest["review_evidence_basis"] != evidenceBasis(review))
        return blocked(review, "试片决定的账号、设计或审查依据已变化，请重新确认当前待核范围");
    if (latest["actor"] == "delegated_autonomy") {
        try {
            const auto authorization = latest["autonomy_authorization"].toObject();
            const auto origin = authorization.value("origin_agent_job").toString();
            const auto currentAuthorization = authorization.value("authority_scope") == "confirmed_batch_target_only"
                ? batchTargetAuthorization(store, project, origin, latest.value("approved_batch_experiment").toObject())
                : autonomyAuthorization(store, project, origin);
            if (currentAuthorization != authorization)
                return blocked(review, "原自主委托或真人批次目标许可的来源、任务绑定已变化");
            const auto quotaKey = experimentQuotaKey(authorization, latest.value("approved_batch_experiment").toObject(), target);
            const auto quota = store.setting("direction-trial-autonomy-quota/" + quotaKey);
            if (quota.value("decision_id") != latest.value("id"))
                return blocked(review, "自主实验额度未绑定当前试片决定或已由另一实验消费");
            if (boundedInputBasis(store, project, target) != latest.value("actual_input_basis"))
                return blocked(review, "实际模型正文或其编译依据已变化");
        } catch (const Failure &error) { return blocked(review, QString::fromUtf8(error.what())); }
    }
    Object selected;
    for (const auto &value : latest["scope"].toObject()["targets"].toArray())
        if (value.toObject()["target_id"] == target) selected = value.toObject();
    if (selected.isEmpty() || selected["shot_ids"].toArray() != targetShots(store, project, target) || selected["target_basis"] != targetBasis(store, project, target) ||
        !containsAll(selected["shot_ids"].toArray(), shotIds)) return blocked(review, "制作目标与已确认试片范围不匹配");
    for (const auto &value : store.jobs(project["id"].toString())) {
        const auto job = value.toObject(), plan = job["payload"].toObject()["plan"].toObject();
        if (job["kind"] == "generation" && plan["production_trial"].toObject()["id"] == latest["id"] &&
            plan["target_id"] == target && job["id"] != jobId)
            return blocked(review, "该目标的一轮试片已绑定原任务，请恢复原任务；新一轮生成需重新确认");
    }
    return {{"status", "trial_allowed"}, {"review", review}, {"decision", latest}};
}
void DirectionTrial::bindGeneration(Store &store, Object &job) {
    auto payload = job["payload"].toObject(), plan = payload["plan"].toObject();
    if (plan["media_type"] != "video" && plan["purpose"] != "video") return;
    if (plan["direction_review"].toObject().isEmpty()) return;
    Array ids = plan["shot_ids"].toArray();
    if (ids.isEmpty() && !plan["canvas"].toBool()) ids = Array{plan["target_id"]};
    if (ids.isEmpty()) return;
    const auto project = store.get(job["project"].toString());
    const auto review = DirectionReview::state(project, ids);
    if (review["status"] != "unverified" || review["phase"] != "complete") return;
    const auto result = eligibility(store, project, ids, plan["target_id"].toString(), job["id"].toString());
    if (result["status"] == "ready") return;
    need(result["status"] == "trial_allowed", result["reason"].toString("当前视频任务无法绑定试片记录"));
    const QJsonValue queued = plan["direction_review"].toObject()["queued_design_basis"];
    need(queued.isUndefined() || queued == review["design_basis"], "原排队设计已变化，请按当前设计重新准备试片");
    const auto decision = result["decision"].toObject();
    need(!plan.contains("production_trial") || plan["production_trial"].toObject()["id"] == decision["id"], "原试片任务绑定的决定已变化，请保留原任务并重新准备");
    plan["production_trial"] = Object{{"id", decision["id"]}, {"review_id", review["id"]},
        {"review_evidence_basis", evidenceBasis(review)}, {"design_basis", review["design_basis"]}};
    plan.remove("sha256"); plan["sha256"] = digest(plan); payload["plan"] = plan; job["payload"] = payload;
}
Object Store::recordDirectionTrial(const QString &projectId, int revision, const QString &reviewId,
                                   const Array &targetIds, const QString &reason, const QString &actionId,
                                   DirectionTrial::Actor actor, const QString &expectedScopeBasis, const QString &expectedOwner,
                                   const QString &expectedIdentityEpoch, const QString &autonomyOriginJob) {
    need(!reason.trimmed().isEmpty() && reason.size() <= 4000, "请记录已查看的待核项及试片验证原因");
    need(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(actionId).hasMatch(), "试片操作编号无效");
    const auto project = get(projectId);
    const auto account = owner(*this);
    need(expectedOwner.isEmpty() || expectedOwner == account, "账号状态已变化，请重新确认试片范围");
    const auto epoch = setting("canvas-session")["identity_epoch"].toString();
    need(!epoch.isEmpty() && (expectedIdentityEpoch.isEmpty() || expectedIdentityEpoch == epoch), "登录状态已变化，请重新登录并确认试片范围");
    const auto actorName = actor == DirectionTrial::Actor::UserInterface ? QString("user_ui") :
        actor == DirectionTrial::Actor::UserChat ? QString("user_chat") :
        actor == DirectionTrial::Actor::DelegatedAutonomy ? QString("delegated_autonomy") : QString("delegated_test_operator");
    need(actor == DirectionTrial::Actor::UserInterface || actor == DirectionTrial::Actor::UserChat || actor == DirectionTrial::Actor::DelegatedTestOperator || actor == DirectionTrial::Actor::DelegatedAutonomy, "试片动作来源无效");
    Object autonomy, batch; QString inputBasis;
    if (actor == DirectionTrial::Actor::DelegatedAutonomy) {
        need(targetIds.size() == 1, "每次仅记录一个真实目标的一次有界试片实验；已确认费用批次内各目标分别执行");
        Object prior;
        for (const auto &value : project["reviews"].toArray()) {
            const auto entry = value.toObject();
            if (entry.value("kind") == "direction_trial" && entry.value("action_id") == actionId) prior = entry;
        }
        batch = prior.isEmpty() ? approvedBatchExperiment(*this, projectId, targetIds.first().toString(), autonomyOriginJob)
                                : prior.value("approved_batch_experiment").toObject();
        const bool targetScoped = !batch.isEmpty() && (prior.isEmpty() ||
            prior.value("autonomy_authorization").toObject().value("authority_scope") == "confirmed_batch_target_only");
        autonomy = targetScoped ? batchTargetAuthorization(*this, project, autonomyOriginJob, batch)
                                : autonomyAuthorization(*this, project, autonomyOriginJob);
        for (const auto &value : jobs(projectId)) {
            const auto existing = value.toObject();
            need(existing["kind"] != "generation" || existing["status"] != "unknown" ||
                 existing["payload"].toObject()["plan"].toObject()["target_id"] != targetIds.first(),
                 "该目标已有结果未知的原任务，只能恢复原任务，不可新增试片提交");
        }
        inputBasis = DirectionTrial::boundedInputBasis(*this, project, targetIds.first().toString());
    }
    need(actor != DirectionTrial::Actor::DelegatedTestOperator || Access::developmentBuild(), "委托测试操作仅开发入口可用");
    const auto challenge = pendingDirectionTrialChat_["challenge"].toObject();
    const auto source = pendingDirectionTrialChat_["source_message"].toObject();
    if (actor == DirectionTrial::Actor::UserChat)
        need(!source.isEmpty() && source["origin"] == "native_window_composer" && source["account_id"] == account && source["identity_epoch"] == epoch &&
             challenge["id"] == actionId && challenge["project_id"] == projectId && challenge["review_id"] == reviewId &&
             challenge["target_ids"] == targetIds && challenge["scope_basis"] == expectedScopeBasis, "聊天试片只能由新的真实用户消息原生确认");
    Object request{{"project_id", projectId}, {"review_id", reviewId}, {"target_ids", targetIds}, {"reason", reason}, {"actor", actorName}, {"owner", account}, {"identity_epoch", epoch}, {"source_message", source}, {"expected_scope_basis", expectedScopeBasis}};
    if (!autonomy.isEmpty()) { request["autonomy"] = autonomy; request["input_basis"] = inputBasis; }
    const auto requestHash = digest(request);
    for (const auto &value : project["reviews"].toArray()) {
        const auto entry = value.toObject();
        if (entry["kind"] == "direction_trial" && entry["action_id"] == actionId) {
            need(entry["request_hash"] == requestHash, "原试片操作的内容不一致"); return project;
        }
    }
    need(project["revision"].toInt() == revision, "项目已更新，请重新查看当前设计后确认试片");
    Object review;
    for (const auto &value : project["reviews"].toArray()) if (value.toObject()["id"] == reviewId && value.toObject()["kind"] == "direction") review = value.toObject();
    need(!review.isEmpty() && completeReview(project, review), "当前审查含失败、尚未完成或需要补齐设计，无法确认试片");
    const auto current = DirectionReview::state(project, review["shot_ids"].toArray());
    need(current["id"] == reviewId && current["status"] == "unverified" && current["design_basis"] == review["design_basis"], "当前设计或最新审查已更新，请重新查看");
    need(!targetIds.isEmpty(), "请选择本轮实际试片目标");
    Array selected, selectedIds; const auto available = DirectionTrial::targets(*this, project, review);
    for (const auto &target : targetIds) {
        need(target.isString() && !selectedIds.contains(target), "试片目标编号无效或重复"); Object found;
        for (const auto &value : available) if (value.toObject()["target_id"] == target) found = value.toObject();
        need(!found.isEmpty(), "试片目标不在当前审查范围内 · " + target.toString());
        selected.append(found); selectedIds.append(target);
    }
    need(expectedScopeBasis.isEmpty() || expectedScopeBasis == digest(selected), "制作分组范围已变化，请重新查看后确认");
    Array unknown;
    for (const auto &value : review["checks"].toArray()) if (value.toObject()["status"] == "unverified") unknown.append(value);
    Object decision{{"id", uid("trial")}, {"kind", "direction_trial"}, {"status", "unverified"}, {"decision", "allow_trial"},
        {"project_id", projectId}, {"owner", account}, {"identity_epoch", epoch}, {"actor", actorName}, {"action_id", actionId}, {"request_hash", requestHash},
        {"review_id", reviewId}, {"design_basis", review["design_basis"]}, {"review_evidence_basis", DirectionTrial::evidenceBasis(review)},
        {"scope", Object{{"purpose", "video"}, {"target_ids", selectedIds}, {"targets", selected}, {"new_jobs_per_target", 1}}},
        {"unknown_checks", unknown}, {"evidence", reason}, {"created", nowSeconds()}};
    if (actor == DirectionTrial::Actor::DelegatedAutonomy) {
        const auto quota = experimentQuotaKey(autonomy, batch, targetIds.first().toString());
        need(setting("direction-trial-autonomy-quota/" + quota).isEmpty(), "本实验额度已用；已真人确认费用批次仅每目标一次，无批次时原委托累计一次，换操作或审查不能续杯");
        if (!batch.isEmpty()) decision["approved_batch_experiment"] = batch;
        decision["autonomy_authorization"] = autonomy; decision["actual_input_basis"] = inputBasis;
        decision["not_video_submission_authorization"] = true;
        decision["authorization_scope"] = "creative_experiment_only";
    }
    if (actor == DirectionTrial::Actor::DelegatedTestOperator) decision["operator"] = "codex";
    if (actor == DirectionTrial::Actor::UserChat) {
        need(challenge["design_basis"] == review["design_basis"] && challenge["review_evidence_basis"] == DirectionTrial::evidenceBasis(review), "确认单审查依据已变化");
        decision["source_message"] = source; decision["challenge_id"] = challenge["id"];
        decision["origin_agent_job"] = challenge["origin_agent_job"];
        decision["origin_authorization"] = challenge["origin_authorization"];
        decision["origin_authorization_basis"] = challenge["origin_authorization_basis"];
    }
    auto reviews = project["reviews"].toArray(); reviews.append(decision);
    pendingDirectionTrialCommit_ = decision;
    try {
        const auto saved = save(projectId, revision, {{"reviews", reviews}}, "确认当前待核范围的一轮试片验证");
        pendingDirectionTrialCommit_ = {}; return saved;
    } catch (...) { pendingDirectionTrialCommit_ = {}; throw; }
}
void Store::validateDirectionTrialCommit(const Object &project) {
    // Called by save under BEGIN IMMEDIATE: account, review, canvas mappings and consumption are one commit.
    const auto decision = pendingDirectionTrialCommit_, session = setting("canvas-session");
    need(decision["project_id"] == project["id"] && decision["owner"] == owner(*this) &&
         !decision["identity_epoch"].toString().isEmpty() && decision["identity_epoch"] == session["identity_epoch"], "账号或登录状态在确认时变化");
    Object review; for (const auto &value : project["reviews"].toArray()) {
        const auto entry = value.toObject();
        need(entry["kind"] != "direction_trial" || entry["action_id"] != decision["action_id"], "该确认单已消费");
        if (entry["kind"] == "direction" && entry["id"] == decision["review_id"]) review = entry;
    }
    need(!review.isEmpty() && completeReview(project, review), "当前审查已不可确认试片");
    const auto current = DirectionReview::state(project, review["shot_ids"].toArray());
    need(current["id"] == decision["review_id"] && current["design_basis"] == decision["design_basis"] &&
         DirectionTrial::evidenceBasis(current) == decision["review_evidence_basis"], "审查依据在确认时变化");
    const auto scope = decision["scope"].toObject(); Array selected;
    const auto available = DirectionTrial::targets(*this, project, current);
    for (const auto &id : scope["target_ids"].toArray())
        for (const auto &value : available) if (value.toObject()["target_id"] == id) selected.append(value);
    need(selected == scope["targets"].toArray() && !selected.isEmpty(), "实际制作目标在确认时变化");
    if (decision["actor"] == "delegated_autonomy") {
        const auto authorization = decision["autonomy_authorization"].toObject();
        const auto currentAuthorization = authorization.value("authority_scope") == "confirmed_batch_target_only"
            ? batchTargetAuthorization(*this, project, authorization.value("origin_agent_job").toString(), decision.value("approved_batch_experiment").toObject())
            : autonomyAuthorization(*this, project, authorization.value("origin_agent_job").toString());
        need(currentAuthorization == authorization &&
             scope["target_ids"].toArray().size() == 1 &&
             DirectionTrial::boundedInputBasis(*this, project, scope["target_ids"].toArray().first().toString()) == decision["actual_input_basis"],
             "原委托或实际模型输入在记录实验时变化");
        const auto batch = decision["approved_batch_experiment"].toObject();
        const auto target = scope["target_ids"].toArray().first().toString();
        need(batch.isEmpty() || approvedBatchExperiment(*this, project["id"].toString(), target,
             authorization["origin_agent_job"].toString()) == batch, "真人已确认费用批次或未消费目标在记录实验时变化");
        const auto key = "direction-trial-autonomy-quota/" + experimentQuotaKey(authorization, batch, target);
        need(setting(key).isEmpty(), "本原委托或已确认批次目标的实验额度已消费");
        // Runs within save's BEGIN IMMEDIATE and rolls back with it; not erased by project restore.
        const Object quotaReceipt{{"decision_id", decision["id"]}, {"source_id", authorization["source"].toObject()["id"]},
            {"identity_epoch", decision["identity_epoch"]}, {"experiment_cap", 1}};
        setSetting(key, quotaReceipt);
        // The first batch trial also counts as the original delegation's one creative experiment.
        // Otherwise a spent/stale proposal could downgrade to a fresh default slot, even after restore.
        const auto creativeKey = "direction-trial-autonomy-quota/" + authorization["quota_key"].toString();
        if (!batch.isEmpty() && setting(creativeKey).isEmpty()) setSetting(creativeKey, quotaReceipt);
    }
    if (decision["actor"] == "user_chat" && decision["source_message"].toObject()["confirmation_mode"] == "natural") {
        const auto pending = pendingPresentedDirectionTrials(project["id"].toString());
        need(pending.size() == 1 && pending.first().toObject()["id"] == decision["challenge_id"], "待确认范围已变化，需要先明确当前试哪组");
    }
}
Object Store::claimDirectionTrial(const QString &projectId, const QString &jobId) {
    query("BEGIN IMMEDIATE");
    try {
        auto current = job(jobId);
        need(current["project"] == projectId && current["kind"] == "generation" && !current["submitted"].toBool(), "试片任务来源不匹配或已受理");
        DirectionTrial::bindGeneration(*this, current); putJob(current);
        need(db_.commit(), "试片任务绑定提交失败"); return current;
    } catch (...) { db_.rollback(); throw; }
}
