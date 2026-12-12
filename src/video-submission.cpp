#include "video-submission.h"
#include "native-protected-generation.h"
#include "native-protected-media.h"
#include "production-task.h"
#include "canvas.h"
#include <cmath>

namespace {
void need(bool ok, const QString &message) { if (!ok) throw Failure(message); }
QString key(const QString &pid) { return "video-submission/" + pid; }
bool money(const QJsonValue &v) { return v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
    v.toDouble() <= 9007199254740991.0 && std::floor(v.toDouble()) == v.toDouble(); }
Object session(Store &store) {
    const auto s = store.setting("canvas-session");
    need(!s["account_id"].toString().isEmpty() && !s["identity_epoch"].toString().isEmpty(), "视频提案需要当前已验证账号");
    return s;
}
bool sameOwner(const Object &p, const Object &s) { return p["owner"] == s["account_id"] && p["identity_epoch"] == s["identity_epoch"]; }
Object modelPlan(Store &store, const QString &pid, const QString &target) {
    const auto p = store.get(pid); Object shot;
    for (const auto &v : p["shots"].toArray()) if (v.toObject()["id"] == target) shot = v.toObject();
    const auto node = CanvasCore::node(store.canvas(pid)["document"].toObject(), target), data = node["data"].toObject();
    const auto models = ProtectedMedia::cachedCatalog(store);
    Object plan{{"project_id", pid}, {"purpose", "video"}, {"target_id", target}, {"duration", shot.value("duration")}};
    Object model; Array shotIds;
    if (node["type"] == "video") {
        plan["duration"] = data["seconds"].toInt(5); plan["preset"] = data["preset"];
        for (const auto &v : models) if (v.toObject()["id"] == data["provider_model"]) model = v.toObject();
        need(model.value("configured").toBool() && model.value("output") == "video", "画布视频线路未配置");
        shotIds = data["shot_ids"].toArray();
        if (!data["shot_id"].toString().isEmpty() && !shotIds.contains(data["shot_id"])) shotIds.append(data["shot_id"]);
        for (const auto &v : p["bible"].toObject()["generation_groups"].toArray()) {
            const auto g = v.toObject(); if (g["video_canvas_node"] != target && g["id"] != target) continue;
            for (const auto field : {"shots", "shot_ids"}) for (const auto &id : g[field].toArray()) if (!shotIds.contains(id)) shotIds.append(id);
        }
    } else {
        need(!shot.isEmpty(), "视频提案须列出当前项目真实镜头或视频画布target_ids");
        model = ProtectedGeneration::bindVideoRoute(plan, p, models); shotIds.append(target);
    }
    const auto price = model["price"].toObject();
    Object result{{"target_id", target}, {"count", 1}, {"model_id", model["id"]},
        {"preset", plan["preset"]}, {"seconds", plan["duration"]}, {"spec", p["spec"]}, {"shot_ids", shotIds}, {"price_status", "unknown"}};
    // Only exact native catalog rows are estimates. Never infer other durations or reference-video billing.
    if (price["version"] != 1 || !QStringList{"CNY", "USD"}.contains(price["currency"].toString()) ||
        !QRegularExpression("^[a-f0-9]{64}$").match(price["pricing_version"].toString()).hasMatch()) return result;
    Object row;
    for (const auto &v : price["prices"].toArray()) {
        const auto candidate = v.toObject();
        if (candidate["preset"] == plan["preset"] && candidate["seconds"] == plan["duration"] && money(candidate["estimated_amount_micros"])) {
            if (!row.isEmpty() && row != candidate) return result;
            row = candidate;
        }
    }
    if (row.isEmpty() || !money(price["reference_image_amount_micros"]) || price["reference_image_amount_micros"].toDouble() != 0) return result;
    result["price_status"] = "catalog_estimate"; result["currency"] = price["currency"];
    result["max_amount_micros"] = row["estimated_amount_micros"]; result["pricing_version"] = price["pricing_version"];
    result["quote_version"] = 1; // pricing_version binds the exact native catalog row, not refresh timestamps.
    // The estimate includes exact per-media prices when the catalog supplies them.
    const auto referenceQuotes = price["reference_quotes"].toArray(); double referenceCeiling = 0;
    for (const auto &v : referenceQuotes) {
        const auto q = v.toObject();
        if (!QStringList{"video", "audio"}.contains(q["kind"].toString()) || !money(q["estimated_amount_micros"]) ||
            q["duration"].toDouble() <= 0 || !QRegularExpression("^[a-f0-9]{64}$").match(q["sha256"].toString()).hasMatch()) {
            result["price_status"] = "unknown"; return result;
        }
        referenceCeiling += q["estimated_amount_micros"].toDouble();
    }
    if (!referenceQuotes.isEmpty()) {
        result["reference_quotes"] = referenceQuotes;
        result["max_amount_micros"] = result.value("max_amount_micros").toDouble() + referenceCeiling;
    }
    return result;
}
Object nativeScope(Store &store, const QString &pid, const Array &ids) {
    Array targets; QSet<QString> seen; double total = 0; QString currency; bool known = true;
    for (const auto &v : ids) {
        need(v.isString() && !v.toString().isEmpty() && !seen.contains(v.toString()), "视频提案target_ids不可为空或重复");
        seen.insert(v.toString()); const auto t = modelPlan(store, pid, v.toString()); targets.append(t);
        known &= t["price_status"] == "catalog_estimate";
        if (currency.isEmpty()) currency = t["currency"].toString();
        known &= currency == t["currency"].toString(); total += t["max_amount_micros"].toDouble();
    }
    need(!targets.isEmpty(), "请列出本批视频真实target_ids");
    Object result{{"targets", targets}, {"quantity", targets.size()}, {"currency", currency},
        {"price_status", known ? "catalog_estimate" : "unknown"}};
    if (known && money(total)) result["max_amount_micros"] = total;
    else result["price_status"] = "unknown";
    return result;
}
Object grantBasis(const Object &job) {
    Object result; const auto task = job["production_task"].toObject();
    for (const auto field : {"schema", "kind", "source_job_id", "project_id", "owner", "request_quote", "origin_task_job", "authorized_at", "project_revision", "asset_ids", "scope_asset_ids", "authorization_runs"})
        if (task.contains(field)) result[field] = task[field];
    return result;
}
Array idsOf(const Object &scope) { Array ids; for (const auto &v : scope["targets"].toArray()) ids.append(v.toObject()["target_id"]); return ids; }
Object targetOf(const Object &p, const QString &id) { for (const auto &v : p["scope"].toObject()["targets"].toArray()) if (v.toObject()["target_id"] == id) return v.toObject(); return {}; }
Array executionTargets(const Object &scope) {
    Array targets;
    for (const auto &value : scope.value("targets").toArray()) {
        const auto target = value.toObject();
        Object execution;
        for (const auto field : {"target_id", "count", "model_id", "preset", "seconds", "spec"})
            execution[field] = target.value(field);
        targets.append(execution);
    }
    return targets;
}
// 只有真的派发到供应商（submitted / external_id / 供应商回执）才算占用该目标的原始请求；
// 在审核或预检阶段就失败、从未派发的尝试，应释放绑定，允许按同一授权重试。
bool claimDelivered(Store &store, const Object &claim) {
    if (claim.isEmpty()) return false;
    const auto id = claim["job_id"].toString();
    if (id.isEmpty()) return true;
    const auto job = store.job(id);
    if (job.isEmpty()) return true;
    const auto result = job.value("provider_result");
    const auto receipt = job.value("protected_media_receipt").toObject();
    // 只有真正拿到供应商任务号才算派发；付费报价回执（quote）不算。
    const auto supplier = receipt.value("remote_id").toString(receipt.value("supplier_job_id").toString(
        receipt.value("job").toObject().value("remote_id").toString()));
    if (job["status"] == "succeeded" || job["submitted"].toBool() || !job.value("external_id").toString().isEmpty() ||
        (result.isObject() && !result.toObject().isEmpty()) || !supplier.isEmpty())
        return true;
    return false;
}
Object findProposal(Store &store, const QString &pid, const QString &target, const QString &proposalId = {}) {
    const auto s = session(store); Object found;
    for (const auto &v : VideoSubmission::proposals(store, pid)) {
        const auto p = v.toObject();
        if (p["status"] != "confirmed" || !sameOwner(p, s) || (!proposalId.isEmpty() && p["id"] != proposalId) || targetOf(p, target).isEmpty()) continue;
        const auto current = nativeScope(store, pid, idsOf(p["scope"].toObject()));
        if (executionTargets(current) != executionTargets(p["scope"].toObject())) continue;
        // Latest matching confirmation wins; older scopes never gain a fresh slot.
        found = p;
    }
    need(!found.isEmpty(), "未找到这笔历史视频批次的制作确认，请核对当前用户的制作范围");
    return found;
}
}

Array VideoSubmission::proposals(Store &store, const QString &pid) { return store.setting(key(pid))["proposals"].toArray(); }
Object VideoSubmission::estimate(Store &store, const QString &pid, const Array &ids) {
    return {{"status", "cost_estimate"}, {"scope", nativeScope(store, pid, ids)},
        {"instruction", "这是费用记录。用户要求生成时直接调用制作队列工具，提交和交付以实际任务回执为准。"}};
}
Object VideoSubmission::propose(Store &store, const QString &pid, const Array &ids, const QString &description, const QString &origin, bool newBatch) {
    need(!description.trimmed().isEmpty(), "视频提案需要简洁自然内容说明");
    const auto s = session(store), project = store.get(pid); const auto scope = nativeScope(store, pid, ids);
    if (!origin.isEmpty()) {
        const auto job = store.job(origin);
        need(job["kind"] == "agent" && job["project"] == pid && job["protected_account_id"] == s["account_id"] &&
            job["protected_identity_epoch"] == s["identity_epoch"], "视频提案原导演任务账号依据不符");
    }
    const auto ledger = store.setting(key(pid)); auto list = ledger.value("proposals").toArray();
    Object previous;
    for (const auto &v : list) {
        const auto p = v.toObject();
        if (!sameOwner(p, s) || executionTargets(p.value("scope").toObject()) != executionTargets(scope) || p.value("origin_agent_job") != origin) continue;
        if (p.value("status") == "proposed") return p; // retrying a proposal never creates duplicate pending cards.
        previous = p;
    }
    if (!previous.isEmpty()) {
        if (!newBatch) return previous;
        need(previous.value("status") == "confirmed", "请先确认当前视频提案，不另建重复批次");
        for (const auto &value : scope.value("targets").toArray()) {
            const auto target = value.toObject().value("target_id").toString();
            const auto claim = previous.value("claims").toObject().value(target).toObject();
            need(!claim.isEmpty(), "原批次仍有未提交目标，请沿已确认范围执行，不另索授权");
            const auto oldJob = store.job(claim.value("job_id").toString());
            const auto receipt = oldJob.value("protected_media_receipt").toObject();
            const bool success = oldJob.value("status") == "succeeded" && receipt.value("status") == "completed";
            const bool terminalError = oldJob.value("status") == "failed" && receipt.value("status") == "error";
            need(oldJob.value("project") == pid && oldJob.value("kind") == "generation" &&
                receipt.value("request_id") == claim.value("request_id") && (success || terminalError),
                "原视频尚未取得确定终态；请先沿原request_id查询/找回，不重复生成新任务");
        }
    }
    const auto first = scope["targets"].toArray().first().toObject();
    const auto cost = scope["price_status"] == "catalog_estimate" ? scope["currency"].toString() + " " +
        QString::number(scope["max_amount_micros"].toDouble() / 1000000.0, 'f', 4) + "（估算，实际费用以订单记录为准）" : QString("待费用记录更新");
    QStringList details;
    for (const auto &value : scope["targets"].toArray()) {
        const auto t = value.toObject(), spec = t["spec"].toObject();
        details.append(QString("%1（%2秒，%3，%4×%5，1次）").arg(t["target_id"].toString())
            .arg(t["seconds"].toDouble()).arg(t["preset"].toString()).arg(spec["width"].toInt()).arg(spec["height"].toInt()));
    }
    Object p{{"id", uid("video_proposal")}, {"kind", "video_submission_authorization"}, {"project_id", pid},
        {"owner", s["account_id"]}, {"identity_epoch", s["identity_epoch"]}, {"origin_agent_job", origin},
        {"scope", scope}, {"status", "proposed"}, {"description", description.trimmed()}, {"at", nowSeconds()},
        {"display_text", QString("%1\n模型：%2 · %3条视频（每目标1次） · 预计费用：%4\n目标：%5。可直接回复“就按这个生成”确认制作内容。")
            .arg(description.trimmed(), first["model_label"].toString(first["model_id"].toString())).arg(ids.size()).arg(cost, details.join("、"))}};
    if (!previous.isEmpty() && newBatch) {
        p["previous_proposal_id"] = previous.value("id");
        p["display_text"] = QString("追加视频批次（不沿用上批批准，需确认本次新增提交）：\n") + p.value("display_text").toString();
    }
    if (!origin.isEmpty()) p["origin_authorization"] = grantBasis(store.job(origin));
    list.append(p); auto next = ledger; next["proposals"] = list;
    need(store.compareSetSetting(key(pid), ledger, next, [&] { return store.setting("canvas-session") == s && store.get(pid) == project; }), "视频提案依据已更新，请重读当前范围");
    return p;
}
bool VideoSubmission::confirmationMessage(const QString &text) {
    auto t = text.trimmed(); t.remove(QRegularExpression("[\\s，,。.!！]"));
    t.remove(QRegularExpression("^(?:视频(?:提案)?|这批视频|本批视频)"));
    t.remove(QRegularExpression("^第[一二三四五六七八九十]批"));
    if (QRegularExpression("[?？]|不要|不行|取消|别|暂不|先不|如果|是否|能否|但是|不过|改成|增加|再加|只要").match(t).hasMatch()) return false;
    return QRegularExpression("^(?:可以(?:提交吧|提交|生成吧|生成)?|好(?:的)?(?:提交吧|提交|生成吧|生成)?|同意(?:提交|生成)?|确认(?:提交|生成)?|提交吧|就按这个(?:生成|提交|做)|按这个(?:生成|提交)|开始(?:生成|提交))$").match(t).hasMatch();
}
void VideoSubmission::markPresented(Store &store, const QString &pid, const Array &shown) {
    if (shown.isEmpty()) return;
    const auto s = store.setting("canvas-session");
    if (s["account_id"].toString().isEmpty() || s["identity_epoch"].toString().isEmpty()) return;
    const auto ledger = store.setting(key(pid)); auto next = ledger; auto list = ledger.value("proposals").toArray(); bool changed = false;
    for (int i = 0; i < list.size(); ++i) { auto p = list[i].toObject();
        if (p["status"] != "proposed" || p.value("presented").toBool() || !sameOwner(p, s) || !shown.contains(p)) continue;
        p["presented"] = true; p["presented_at"] = nowSeconds(); list[i] = p; changed = true;
    }
    if (changed) { next["proposals"] = list; store.compareSetSetting(key(pid), ledger, next, [&] { return store.setting("canvas-session") == s; }); }
}
Array VideoSubmission::pendingForRun(Store &store, const QString &pid, const QString &origin) {
    Array pending; const auto s = store.setting("canvas-session");
    if (s["account_id"].toString().isEmpty() || s["identity_epoch"].toString().isEmpty()) return pending;
    for (const auto &v : proposals(store, pid)) {
        const auto p = v.toObject();
        if (p["status"] != "proposed" || !sameOwner(p, s) || (!origin.isEmpty() && p["origin_agent_job"] != origin)) continue;
        // 已经交付过的目标不再作为待确认批次：避免旧提案把新批次混在一起。
        bool delivered = false;
        for (const auto &target : p["scope"].toObject()["targets"].toArray())
            if (claimDelivered(store, p.value("claims").toObject().value(target.toObject()["target_id"].toString()).toObject()))
                delivered = true;
        if (delivered) continue;
        try { if (executionTargets(nativeScope(store, pid, idsOf(p["scope"].toObject()))) == executionTargets(p["scope"].toObject())) pending.append(p); }
        catch (const Failure &) { /* Stale/deleted scope is never a pending authority. */ }
    }
    return pending;
}
Array VideoSubmission::pendingPresented(Store &store, const QString &pid) {
    Array pending;
    for (const auto &v : pendingForRun(store, pid, {})) if (v.toObject()["presented"].toBool()) pending.append(v);
    return pending;
}
Object VideoSubmission::consume(Store &store, const QString &pid, const QString &text, const QString &messageId) {
    need(confirmationMessage(text) && !messageId.isEmpty(), "请自然确认当前视频提案");
    const auto s = session(store), project = store.get(pid); const auto pending = pendingPresented(store, pid);
    int selected = 0;
    const auto ordinal = QRegularExpression("第([一二三四五六七八九十])批").match(text);
    if (ordinal.hasMatch()) selected = QString("一二三四五六七八九十").indexOf(ordinal.captured(1));
    QStringList batchList;
    for (int i = 0; i < pending.size(); ++i) {
        const auto targets = pending[i].toObject()["scope"].toObject()["targets"].toArray();
        QStringList parts;
        for (const auto &value : targets) {
            const auto t0 = value.toObject();
            parts.append(t0["target_id"].toString() + " · " + QString::number(t0["seconds"].toDouble(), 'g', 4) + "s");
        }
        batchList.append(QString("第%1批 = %2").arg(i + 1).arg(parts.join("、")));
    }
    need(!pending.isEmpty() && (pending.size() == 1 || ordinal.hasMatch()) && selected >= 0 && selected < pending.size(),
         pending.isEmpty() ? "当前没有已展示的待确认视频提案；泛称开始不能授权视频提交"
         : "当前有多个视频范围，请一次说明第几批：" + batchList.join("；") + "；本条未批准任何范围");
    auto p = pending[selected].toObject(); const auto scope = nativeScope(store, pid, idsOf(p["scope"].toObject()));
    need(executionTargets(scope) == executionTargets(p["scope"].toObject()), "历史批次的目标或制作规格已更新");
    Object source{{"origin", "native_window_composer"}, {"message_id", messageId}, {"text", text},
        {"project_id", pid}, {"account_id", s["account_id"]}, {"identity_epoch", s["identity_epoch"]}};
    Object receipt{{"status", "confirmed"}, {"kind", "video_submission_authorization"}, {"project_id", pid}, {"proposal_id", p["id"]},
        {"origin_agent_job", p["origin_agent_job"]}, {"owner", s["account_id"]}, {"identity_epoch", s["identity_epoch"]},
        {"scope", scope}, {"source_message", source}, {"message_id", messageId}};
    const auto ledger = store.setting(key(pid)); auto next = ledger; auto list = ledger.value("proposals").toArray(); bool found = false;
    for (int i = 0; i < list.size(); ++i) if (list[i].toObject() == p) { p["status"] = "confirmed"; p["receipt"] = receipt; p["confirmed_at"] = nowSeconds(); list[i] = p; found = true; }
    next["proposals"] = list;
    need(found && store.compareSetSetting(key(pid), ledger, next, [&] {
        return store.setting("canvas-session") == s && store.get(pid) == project &&
            executionTargets(nativeScope(store, pid, idsOf(scope))) == executionTargets(scope);
    }), "视频确认依据已变化，未授予提交许可");
    return receipt;
}
Object VideoSubmission::approvedTargetScope(Store &store, const QString &pid, const QString &target) {
    requireTarget(store, pid, target);
    return findProposal(store, pid, target);
}
void VideoSubmission::requireTarget(Store &store, const QString &pid, const QString &target) {
    const auto p = findProposal(store, pid, target);
    need(!claimDelivered(store, p["claims"].toObject()[target].toObject()), "本批该目标已绑定原供应商请求；请恢复原请求，不得更换任务ID重复提交");
}
void VideoSubmission::authorizeRequest(Store &store, const Object &job) {
    const auto payload = job["payload"].toObject();
    const auto prepared = payload["protected_media"].toObject();
    const auto plan = payload.value("plan").toObject();
    // Current jobs use the queue action itself. Orders created under the legacy batch
    // flow keep their original receipts and validation during recovery.
    if (prepared["output"] != "video" || plan["video_submission_mode"] == "direct") return;
    const auto pid = job["project"].toString(), target = prepared["target_id"].toString(), request = prepared["request_id"].toString();
    const auto s = session(store), project = store.get(pid);
    const auto ledger = store.setting(key(pid)); const auto proposalId = job["payload"].toObject()["plan"].toObject()["video_submission_proposal"].toString();
    auto p = findProposal(store, pid, target, proposalId); const auto t = targetOf(p, target);
    const auto duration = plan.contains("duration") ? plan.value("duration") : prepared.value("seconds");
    need(!request.isEmpty() && prepared["model_id"] == t["model_id"] && prepared["preset"] == t["preset"] && duration == t["seconds"], "视频请求超出已确认模型/尺寸/时长范围");
    auto claims = p.value("claims").toObject(); const auto old = claims.value(target).toObject();
    if (!old.isEmpty() && old["request_id"] != request) {
        need(!claimDelivered(store, old), "本批该目标已绑定另一原始request_id，禁止重复供应商提交");
        // 原尝试从未派发：释放绑定，按同一已确认批次重试。
    } else if (!old.isEmpty()) return;
    claims[target] = Object{{"request_id", request}, {"job_id", job["id"]}};
    auto list = ledger["proposals"].toArray(); bool found = false;
    for (int i = 0; i < list.size(); ++i) if (list[i].toObject() == p) { p["claims"] = claims; list[i] = p; found = true; }
    auto next = ledger; next["proposals"] = list;
    need(found && store.compareSetSetting(key(pid), ledger, next, [&] { return store.setting("canvas-session") == s && store.get(pid) == project; }), "视频批次被并发占用或账号已更新，请沿原请求恢复");
}
bool VideoSubmission::continuationValid(Store &store, const QString &origin, const Object &receipt) {
    if (origin.isEmpty() || receipt["status"] != "confirmed" || receipt["kind"] != "video_submission_authorization" || receipt["origin_agent_job"] != origin) return false;
    const auto job = store.job(origin), s = store.setting("canvas-session");
    if (job["kind"] != "agent" || job["project"] != receipt["project_id"] || !sameOwner(receipt, s) ||
        job["protected_account_id"] != s["account_id"] || job["protected_identity_epoch"] != s["identity_epoch"]) return false;
    const auto task = job["production_task"].toObject();
    // Native consent authorizes only this exact video batch, even when the original turn
    // merely supplied a script or requested analysis. Do not manufacture a full-flow task
    // or require an older quote to contain a broader production authorization.
    if (task["paused"].toBool() || !job["budget_pause"].toObject().isEmpty()) return false;
    for (const auto &v : proposals(store, receipt["project_id"].toString())) {
        const auto p = v.toObject(), source = receipt["source_message"].toObject();
        auto canonicalReceipt = receipt;
        for (const auto field : {"continuation_status", "continuation_error"}) canonicalReceipt.remove(field);
        if (p["id"] == receipt["proposal_id"] && p["status"] == "confirmed" && p["receipt"] == canonicalReceipt &&
            p["origin_authorization"].toObject() == grantBasis(job) &&
            source["origin"] == "native_window_composer" && !source["message_id"].toString().isEmpty() && confirmationMessage(source["text"].toString()) &&
            source["account_id"] == s["account_id"] && source["identity_epoch"] == s["identity_epoch"] && source["project_id"] == job["project"])
            return executionTargets(nativeScope(store, job["project"].toString(), idsOf(p["scope"].toObject()))) == executionTargets(p["scope"].toObject());
    }
    return false;
}
