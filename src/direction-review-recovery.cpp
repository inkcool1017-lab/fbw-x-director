#include "direction-review.h"
#include "access.h"

namespace {
Object protocolState(Object result) {
    const bool current = result["observation_protocol"] == DirectionReview::protocol();
    result["current_observation_protocol_matches"] = current;
    result["required_observation_protocol"] = DirectionReview::protocol();
    if (!current && result["status"] == "passed") {
        result["recorded_status"] = result.value("status");
        result["status"] = "stale";
        result["evidence"] = result["evidence"].toString() + "\n原回执属于历史观察协议，当前正式制作需要新的实际审查";
    }
    return result;
}
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
QString hash(const QByteArray &value) { return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex()); }
Object object(const QByteArray &bytes) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    need(error.error == QJsonParseError::NoError && document.isObject(), "原始设计审查回执JSON无法读取");
    return document.object();
}
bool currentScopeMatches(const Object &project, const Array &shots, const QString &basis) {
    try { return digest(DirectionReview::input(project, shots)) == basis; }
    catch (const Failure &) { return false; }
}
}

Object DirectionReview::recoverStored(Store &store, const QString &pid, const QString &file, bool apply) {
    const auto envelope = object(Access::unprotect(readBytes(file)));
    need(envelope["schema"] == "stored-direction-review-recovery/1", "不是支持的原始设计审查恢复回执");
    const auto request = envelope["request"].toObject(), response = envelope["response"].toObject();
    const auto run = request["run_id"].toString(); const auto seq = request["seq"].toInt(-1);
    need(!run.isEmpty() && seq >= 0 && request["role"] == "direction_review" && request["tool_results"].isArray() && request["tool_results"].toArray().isEmpty() &&
        request["request_id"] == run + "-" + QString::number(seq) && envelope["run_id"] == run && envelope["seq"].toInt(-1) == seq &&
        envelope["request_id"] == request["request_id"] && digest(request) == envelope["input_hash"], "原设计审查的请求标识或SHA不匹配");
    const auto raw = envelope.contains("raw_response_base64") ? QByteArray::fromBase64(envelope["raw_response_base64"].toString().toLatin1()) : envelope["raw_response"].toString().toUtf8();
    const auto rawInput = envelope["raw_input_json"].toString().toUtf8();
    need(!raw.isEmpty() && hash(raw) == envelope["raw_response_sha256"] && object(raw) == response &&
        !rawInput.isEmpty() && hash(rawInput) == envelope["raw_input_sha256"] && object(rawInput) == request["input"].toObject(),
        "原设计审查的请求或响应原始字节SHA不匹配");
    const auto owner = envelope["owner_scope"].toString();
    const auto binding = store.setting("protected-review-identity-" + run);
    need(!owner.isEmpty() && binding["account_id"] == owner && store.setting("canvas-session")["account_id"] == owner,
         "原设计审查账号来源不匹配，请在原账号核对回执");
    need(response["run_id"] == run && response["seq"].toInt(-1) == seq && response["status"] == "completed" &&
        response["finish_reason"] == "stop" && response["tool_calls"].toArray().isEmpty() && !response["continue_required"].toBool(),
        "原设计审查没有完整完成，保留原请求结果待核对");
    const auto input = request["input"].toObject();
    auto design = input["design"].toObject(); const auto brief = design.take("trusted_review_brief").toObject();
    need(input["current_project"].toObject()["id"] == pid && !design["shot_ids"].toArray().isEmpty(), "原设计审查不属于当前项目或范围");
    const auto originalChecks = input["required_checks"].toObject(), expectedChecks = requirements(design);
    need(input["part"].toInt() == 1 && input["parts"].toInt() == 1 && originalChecks.keys() == expectedChecks.keys(),
         "此恢复入口需要该设计的完整单批原始范围，分批回执需完整回收后处理");
    for (auto it = expectedChecks.begin(); it != expectedChecks.end(); ++it) {
        const auto original = originalChecks[it.key()];
        if (it.value().isObject()) {
            need(original.isObject() && !original.toObject()["task"].toString().trimmed().isEmpty(), "原审查分镜或切点范围不完整");
            const auto expected = it.value().toObject();
            for (const auto &field : {"shot_id", "from", "to", "boundary"})
                if (expected.contains(field)) need(original.toObject()[field] == expected[field], "原审查分镜或实际相邻切点不匹配");
        } else need(original.isString() && !original.toString().trimmed().isEmpty(), "原审查检查职责缺失");
    }
    if (!brief.isEmpty()) {
        const auto parent = store.job(brief["job_id"].toString());
        need(parent["kind"] == "agent" && parent["project"] == pid && parent["payload"].toObject()["text"] == brief["text"],
             "原审查用户消息来源不匹配");
    }
    const auto basis = digest(design), ledger = response["billing"].toObject()["ledger_ref"].toString();
    need(!ledger.isEmpty() && !response["usage"].toObject().isEmpty(), "原设计审查缺少真实已计量来源");
    const auto project = store.get(pid);
    Object previous;
    for (const auto &value : project["reviews"].toArray()) {
        const auto review = value.toObject();
        if (review["kind"] != "direction" || review["design_basis"] != basis || review["shot_ids"] != design["shot_ids"]) continue;
        bool matched = false;
        for (const auto &value : review["service_usage"].toArray()) {
            const auto usage = value.toObject();
            if (usage["run_id"] == run && usage["seq"].toInt(-1) == seq && usage["role"] == "direction_review" &&
                usage["billing"].toObject()["ledger_ref"] == ledger && usage["usage"] == response["usage"]) matched = true;
        }
        if (!matched || review["trusted_review_brief"].toObject() != brief) continue;
        if (!review["source_receipts"].toArray().isEmpty()) {
            bool originalRequest = false;
            for (const auto &entry : review["source_receipts"].toArray())
                if (entry.toObject()["request_sha256"] == envelope["input_hash"] && entry.toObject()["raw_response_sha256"] == envelope["raw_response_sha256"]) originalRequest = true;
            if (!originalRequest) continue;
        }
        if (review.value("observation_scope") != input.value("observation_scope")) continue;
        Object context{{"design", design}, {"trusted_review_brief", brief}, {"observation_protocol", review["observation_protocol"]}};
        if (input.contains("observation_scope")) context["observation_scope"] = input["observation_scope"];
        if (!brief.isEmpty() && review["review_context_basis"] != digest(context)) continue;
        if (review["observation_protocol"] == "direction-review/5")
            need(input["evidence_verification"] == true && seq >= 1 && response["evidence_verified"] == true &&
                response["verification_required"] == false && response["review_stage"] == "verified", "原回执尚未完成当前协议的独立证据核证");
        if (review["recovered_from"].toObject()["raw_response_sha256"] == envelope["raw_response_sha256"]) {
            auto result = review; result["reused"] = true; result["applied"] = apply;
            const auto current = currentScopeMatches(project, design["shot_ids"].toArray(), basis);
            result["current_design_matches"] = current;
            if (!current) { result["recorded_status"] = result.value("status"); result["status"] = "stale"; }
            return protocolState(result);
        }
        previous = review;
    }
    need(previous.contains("id"), "本机没有与原run、计量回执和设计SHA相匹配的审查记录");
    need(previous["trusted_review_brief"].toObject() == brief, "原审查请求与本机记录的真实用户范围不匹配");
    if (!brief.isEmpty()) {
        const auto parent = store.job(brief["job_id"].toString());
        need(parent["kind"] == "agent" && parent["project"] == pid && parent["payload"].toObject()["text"] == brief["text"],
             "原审查用户消息来源不匹配");
        Object context{{"design", design}, {"trusted_review_brief", brief}, {"observation_protocol", previous["observation_protocol"]}};
        if (input.contains("observation_scope")) context["observation_scope"] = input["observation_scope"];
        need(previous["review_context_basis"] == digest(context), "原审查上下文SHA不匹配");
    }

    auto text = response["content"].toString().trimmed();
    if (text.startsWith("```")) { text = text.mid(text.indexOf('\n') + 1).trimmed(); if (text.endsWith("```")) text.chop(3); }
    auto result = verdict(design, object(text.toUtf8()));
    result["kind"] = "direction"; result["service_usage"] = previous["service_usage"];
    if (!brief.isEmpty()) result["trusted_review_brief"] = brief;
    result["recovered_scope"] = "original_design";
    result["original_required_checks_sha256"] = digest(originalChecks);
    result["observation_protocol"] = previous["observation_protocol"].toString("direction-review/legacy");
    if (previous.contains("review_context_basis")) result["review_context_basis"] = previous["review_context_basis"];
    if (previous.contains("observation_scope")) result["observation_scope"] = previous["observation_scope"];
    const auto sourceKey = "recovered-direction-review-receipt-" + request["request_id"].toString() + "-" + envelope["raw_response_sha256"].toString().left(16);
    result["source_receipts"] = Array{Object{{"key", sourceKey}, {"run_id", run}, {"seq", seq},
        {"request_sha256", envelope["input_hash"]}, {"raw_response_sha256", envelope["raw_response_sha256"]}}};
    result["recovered_from"] = Object{{"review_id", previous["id"]}, {"run_id", run}, {"seq", seq}, {"request_id", request["request_id"]},
        {"request_sha256", envelope["input_hash"]}, {"raw_response_sha256", envelope["raw_response_sha256"]}, {"raw_input_sha256", envelope["raw_input_sha256"]}};
    bool current = currentScopeMatches(project, design["shot_ids"].toArray(), basis);
    if (apply) {
        store.setSetting(sourceKey, envelope);
        for (int attempt = 0; ; ++attempt) {
            need(store.setting("canvas-session")["account_id"] == owner, "恢复期间账号已变化，原回执保留");
            const auto now = store.get(pid); auto reviews = now["reviews"].toArray();
            auto saved = result; saved["id"] = uid("review"); reviews.append(saved);
            try {
                store.save(pid, now["revision"].toInt(), {{"reviews", reviews}}, "离线恢复原始设计审查回执");
                result = saved; current = currentScopeMatches(now, design["shot_ids"].toArray(), basis); break;
            } catch (const Failure &) { if (attempt >= 3) throw; }
        }
    }
    result["applied"] = apply; result["current_design_matches"] = current;
    if (!current) { result["recorded_status"] = result.value("status"); result["status"] = "stale"; }
    return protocolState(result);
}
