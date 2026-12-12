#include "native-protected-director.h"
#include "unified-agent.h"
#include "production-overview.h"
#include "harness-director-runtime.h"
#include "local-provider.h"
#include "local-director-turn.h"
#include "production-task.h"
#include "cloud.h"
#include "model-selection.h"
#include "documents.h"
#include "direction-design.h"
#include "asset-inspection.h"
#include "direction-contract.h"
#include "edit-plan.h"
#include "video-submission.h"
#include "workspace-permissions.h"
#include <algorithm>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
void stopped(const Cancel &cancel) { need(!cancel || !cancel->load(), "导演任务已停止，已保存的工作可以继续查看"); }
Object decode(const QByteArray &bytes) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    need(error.error == QJsonParseError::NoError && document.isObject(), "导演服务返回了无效数据");
    return document.object();
}
QString requestId(const QString &run, int seq) { return run + "-" + QString::number(seq); }
QString reviewReceiptKey(const Object &request) { return "protected-review-receipt-" + request["request_id"].toString(); }
void captureReviewReceipt(Store &store, const Object &request, const QByteArray &bytes, int status, const QString &method) {
    if (!QStringList{"direction_review", "film_review", "direction_design", "production_input_review"}.contains(request["role"].toString())) return;
    const auto inputBytes = json(request["input"]);
    const auto sha = [](const QByteArray &value) { return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex()); };
    const auto previous = store.setting(reviewReceiptKey(request));
    if (previous["raw_response_sha256"] == sha(bytes) && previous["input_hash"] == digest(request) &&
        previous["http_status"].toInt() == status) return;
    Object receipt{{"schema", "stored-direction-review-recovery/1"},
        {"owner_scope", store.setting("canvas-session")["account_id"]}, {"run_id", request["run_id"]},
        {"request_id", request["request_id"]}, {"seq", request["seq"]}, {"input_hash", digest(request)},
        {"request", request}, {"response", QJsonDocument::fromJson(bytes).object()},
        {"raw_response_base64", QString::fromLatin1(bytes.toBase64())}, {"raw_response_sha256", sha(bytes)},
        {"raw_input_json", QString::fromUtf8(inputBytes)}, {"raw_input_sha256", sha(inputBytes)},
        {"http_status", status}, {"capture_method", method}};
    if (request["role"] == "film_review" || request["role"] == "production_input_review") {
        const auto inputKey = (request["role"] == "film_review" ? "film-review-input-" : "production-input-review-input-") + request["request_id"].toString();
        if (store.setting(inputKey).isEmpty()) store.setSetting(inputKey, {{"request", request}});
        receipt.remove("request"); receipt.remove("raw_input_json");
        receipt["schema"] = request["role"] == "film_review" ? "stored-film-review-recovery/1" : "stored-production-input-review-recovery/1";
        receipt["request_key"] = inputKey;
        const auto response = QJsonDocument::fromJson(bytes).object();
        const auto prior = previous["response"].toObject();
        if (response["status"] == "pending" && prior["status"] == "pending" &&
            response["billing"] == prior["billing"] && response["execution_state"] == prior["execution_state"]) return;
    }
    const auto archived = reviewReceiptKey(request) + "-" + sha(bytes).left(20);
    if (store.setting(archived).isEmpty()) store.setSetting(archived, receipt);
    store.setSetting(reviewReceiptKey(request), receipt);
}
void recordReceipt(Object &job, const Object &response, int seq, const QString &role = "main") {
    auto receipts = job["service_usage"].toArray();
    int index = -1;
    for (int i = 0; i < receipts.size(); ++i) {
        const auto receipt = receipts[i].toObject();
        if (receipt["seq"] == seq && receipt["run_id"] == response["run_id"] && receipt["role"] == role) index = i;
    }
    auto receipt = index < 0 ? Object{{"seq", seq}, {"run_id", response["run_id"]}, {"role", role}} : receipts[index].toObject();
    for (const auto key : {"model_label", "usage", "estimated_cost_cny", "billing"})
        if (response.contains(key)) receipt[key] = response[key];
    if (receipt.size() > 3) {
        if (response["review_stage"].isString()) receipt["review_stage"] = response["review_stage"];
        if (index < 0) receipts.append(receipt);
        else receipts[index] = receipt;
        job["service_usage"] = receipts;
    }
    if (response["model_label"].isString()) job["model_label"] = response["model_label"];
}
void recordThinkingSummary(Object &job, const Object &response, int seq) {
    const auto summary = response["thinking_summary"].toString();
    if (summary.isEmpty() || summary.size() > 12000) return;
    const auto text = Access::publicText(summary).trimmed();
    if (text.isEmpty()) return;
    auto saved = job["thinking_summaries"].toArray();
    const Object entry{{"seq", seq}, {"text", text}};
    for (int index = 0; index < saved.size(); ++index) {
        if (saved[index].toObject()["seq"].toInt(-1) != seq) continue;
        saved[index] = entry;
        job["thinking_summaries"] = saved;
        return;
    }
    saved.append(entry);
    job["thinking_summaries"] = saved;
}
void sameIdentity(Store &store, const QString &identity, const QString &owner = {}) {
    const auto session = store.setting("canvas-session");
    if (session["identity_epoch"].toString() != identity ||
        (!owner.isEmpty() && session["account_id"].toString() != owner))
        throw ServiceFailure("账号会话已变化，请登录原账号后沿原导演会话恢复", 409, true);
}
bool toolBudgetBlocked(const Object &result) {
    return result["code"] == "API_BUDGET_EXCEEDED" && result["error_status"].toInt() == 402 &&
        result["dispatch_state"] == "not_dispatched";
}
bool boundMainRequest(Store &store, const Object &request, const QString &identity) {
    if (request["role"] != "main" || request["seq"].toInt(-1) < 0 ||
        request["request_id"] != requestId(request["run_id"].toString(), request["seq"].toInt())) return false;
    try {
        const auto job = store.job(request["run_id"].toString()), session = store.setting("canvas-session");
        return job["kind"] == "agent" && job["id"] == request["run_id"] &&
            job["project"] == request["input"].toObject()["current_project"].toObject()["id"] &&
            job["protected_seq"].toInt() == request["seq"].toInt() && job["protected_pending_request"] == request &&
            !session["account_id"].toString().isEmpty() && session["account_id"] == job["protected_account_id"] &&
            session["identity_epoch"] == identity && job["protected_identity_epoch"] == identity;
    } catch (const Failure &) { return false; }
}
bool matchedMainReceipt(const Object &response, const Object &request) {
    return !response.isEmpty() && response["run_id"] == request["run_id"] &&
        response["seq"].isDouble() && response["seq"] == request["seq"] &&
        (!response.contains("request_id") || response["request_id"] == request["request_id"]);
}
bool completedMainReceipt(const Object &response, const Object &request) {
    const auto finish = response["finish_reason"].toString();
    return matchedMainReceipt(response, request) && response["status"] == "completed" &&
        response["tool_calls"].isArray() && (response["tool_calls"].toArray().isEmpty()
            ? finish == "stop" || response["continue_required"].toBool() : finish == "tool_calls");
}
bool interruptedTransport(const ServiceFailure &failure) {
    return failure.uncertain && QList<int>{QNetworkReply::RemoteHostClosedError, QNetworkReply::TimeoutError,
        QNetworkReply::SslHandshakeFailedError}.contains(failure.diagnostic["network_error_code"].toInt(-1));
}
bool originalAbsent(const ServiceFailure &failure, const Object &request, const QString &owner) {
    const auto d=failure.diagnostic;
    const auto account=d["account_id"].toString();
    const auto scope=QString::fromLatin1(QCryptographicHash::hash(("FBW:edgeone:"+account).toUtf8(),QCryptographicHash::Sha256).toHex()).left(32);
    return failure.status==404 && d["code"]=="NO_ORIGINAL_TURN" && d["resume_original_post"]==true &&
        d["server_request_id"]==request["request_id"] && !account.isEmpty() && !owner.isEmpty() && d["owner_scope"]==owner && scope==owner;
}
Object pollMainReceipt(Store &store, const Object &request, const QString &identity, const Cancel &cancel,
                       const std::function<Object(const Object &)> &transport, int remainingMs,
                       bool explicitLookup, const std::function<void(const QString &)> &waiting = {}) {
    const auto id = request["request_id"].toString();
    const auto path = "/api/desktop/director/turn/" + id;
    const auto stateKey = "protected-turn-poll-" + id;
    const Object identityFields{{"run_id", request["run_id"]}, {"request_id", id}, {"seq", request["seq"]}};
    QElapsedTimer deadline;
    deadline.start();
    int failures = 0;
    bool notified = false;
    for (int attempt = 0; attempt < 45 && deadline.elapsed() < remainingMs; ++attempt) {
        stopped(cancel);
        sameIdentity(store, identity);
        if (!boundMainRequest(store, request, identity))
            throw ServiceFailure("原导演回执与本机任务不匹配，已保留原请求", 409, true, identityFields);
        Object response;
        int suggestedDelay = 1000;
        try {
            if (transport) {
                auto lookup = request;
                lookup["_http_method"] = "GET";
                lookup["_http_path"] = path;
                response = transport(lookup);
            } else response = ProtectedDirector::poll(store, request, path, cancel,
                qBound(1, remainingMs - int(deadline.elapsed()), 12000), explicitLookup);
        } catch (const ServiceFailure &failure) {
            stopped(cancel);
            sameIdentity(store, identity);
            const auto &diagnostic = failure.diagnostic;
            const bool mayRetry = interruptedTransport(failure) || (failure.status == 429 && diagnostic["code"].toString().isEmpty());
            if (mayRetry && ++failures <= 2) suggestedDelay = 1000 * failures;
            else {
                const bool typed = !diagnostic["code"].toString().isEmpty() || diagnostic["status"] == "unverified";
                if (failure.status != 404 && diagnostic["code"] != "NO_ORIGINAL_TURN" &&
                    diagnostic["code"] != "ORIGINAL_TURN_UNVERIFIED" && typed && !failure.uncertain) throw;
                throw ServiceFailure("原导演回执暂待核对，已保留原请求", failure.status, true, diagnostic);
            }
        }
        sameIdentity(store, identity);
        if (!response.isEmpty()) {
            const bool complete = completedMainReceipt(response, request);
            const bool pending = matchedMainReceipt(response, request) && response["status"] == "pending" &&
                response["request_id"] == id && response["poll_path"] == path;
            if (!complete && !pending) {
                stopped(cancel);
                throw ServiceFailure("导演原回合尚无完整可核对回执，请沿原请求恢复", 202, true, identityFields);
            }
            auto state = store.setting(stateKey);
            if (state["request_hash"] == digest(request)) {
                if (state["last_response"] != response) {
                    state["status"] = response["status"];
                    state["last_response"] = response;
                    store.setSetting(stateKey, state);
                }
            }
            if (complete) return response;
            failures = 0;
            suggestedDelay = response["poll_after_ms"].toInt(1000);
        } else if (failures == 0) {
            stopped(cancel);
            throw ServiceFailure("导演原回合尚无完整可核对回执，请沿原请求恢复", 202, true, identityFields);
        }
        stopped(cancel);
        if (!notified && waiting) {
            notified = true;
            waiting("已联系原回合 · 正在等待服务完成");
        }
        const auto delay = qBound(500, qMax(qMin(4000, 1000 + attempt * 250), suggestedDelay), 5000);
        const auto boundedDelay = transport ? qMin(5, delay) : delay;
        const auto until = qMin<qint64>(remainingMs, deadline.elapsed() + boundedDelay);
        while (deadline.elapsed() < until) {
            stopped(cancel);
            QThread::msleep(qMin<qint64>(50, qMax<qint64>(1, until - deadline.elapsed())));
        }
    }
    throw ServiceFailure("原回合仍在处理，已保留原请求，可继续核对", 202, true, identityFields);
}
Object settledTurn(Store &store, const Object &request, const Cancel &cancel,
                   const std::function<Object(const Object &)> &transport,
                   const ProtectedDirector::ThinkingUpdate &update = {},
                   const std::function<void(const QString &)> &waiting = {}) {
    const auto identity = store.setting("canvas-session")["identity_epoch"].toString();
    const bool direction = QStringList{"direction_review", "film_review", "direction_design", "production_input_review"}.contains(request["role"].toString());
    const bool main = request["role"] == "main";
    const auto stateKey = "protected-turn-poll-" + request["request_id"].toString();
    auto state = direction || main ? store.setting(stateKey) : Object{};
    auto persisted = state;
    auto saveState = [&] {
        if (state == persisted) return;
        store.setSetting(stateKey, state);
        persisted = state;
    };
    if (!state.isEmpty() && (state.value("request_hash") != digest(request) ||
        state.value("account_id") != store.setting("canvas-session")["account_id"]))
        throw ServiceFailure("原方向审查请求或账号已变化，请沿原任务恢复", 409, true,
            {{"run_id", request["run_id"]}, {"request_id", request["request_id"]}, {"seq", request["seq"]}});
    QString pollPath = direction ? state["poll_path"].toString() : QString{};
    const auto expectedPath = "/api/desktop/director/turn/" + request["request_id"].toString();
    if (direction && state["attempted"].toBool() && pollPath.isEmpty()) pollPath = expectedPath;
    int pendingCount = 0, getFailures = 0;
    QElapsedTimer deadline;
    deadline.start();
    auto lookupMain = [&] {
        sameIdentity(store, identity);
        if (!boundMainRequest(store, request, identity))
            throw ServiceFailure("原导演请求与本机任务不匹配，已保留原记录", 409, true);
        state["request_hash"] = digest(request);
        state["account_id"] = store.setting("canvas-session")["account_id"];
        state["request"] = request;
        state["main_lookup_attempted"] = true;
        state["poll_path"] = expectedPath;
        saveState();
        try {
            return pollMainReceipt(store, request, identity, cancel, transport, 180000 - int(deadline.elapsed()), false, waiting);
        } catch (const ServiceFailure &failure) {
            stopped(cancel);
            if (!originalAbsent(failure,request,state["account_id"].toString()) ||
                !boundMainRequest(store,request,identity) || state["missing_record_post_retry_done"].toBool() ||
                deadline.elapsed()>=179750) throw;
            state["missing_record_post_retry_done"]=true;
            saveState();
            if (waiting) waiting("已核对原回合尚未受理，正在用原请求继续");
            return Object{};
        }
    };
    if (main && state["main_lookup_attempted"].toBool()) {
        auto receipt=lookupMain(); if (!receipt.isEmpty()) return receipt;
    }
    for (;;) {
        stopped(cancel);
        sameIdentity(store, identity);
        if (!pollPath.isEmpty()) need(direction && pollPath == expectedPath, "方向审查进度路径与原请求不匹配");
        if (direction) {
            state["request_hash"] = digest(request);
            state["account_id"] = store.setting("canvas-session")["account_id"];
            state["request"] = request;
            state["attempted"] = true;
            state["poll_path"] = expectedPath;
            saveState();
        }
        Object result;
        try { if (transport) {
            auto operation = request;
            if (!pollPath.isEmpty()) {
                operation["_http_method"] = "GET";
                operation["_http_path"] = pollPath;
            }
            result = transport(operation);
            captureReviewReceipt(store, request, json(result), 200, pollPath.isEmpty() ? "mock_post" : "mock_get");
        } else result = pollPath.isEmpty() ? ProtectedDirector::turn(store, request, cancel, update)
                                          : ProtectedDirector::poll(store, request, pollPath, cancel);
        } catch (const ServiceFailure &failure) {
            if (!direction) {
                const auto diagnostic = failure.diagnostic;
                if (!main || !interruptedTransport(failure) || (failure.status != 0 && (failure.status < 200 || failure.status >= 300)) ||
                    diagnostic["method"] != "POST" || diagnostic["request_phase"] != "director_submit" ||
                    deadline.elapsed() + 250 >= 180000 || !boundMainRequest(store, request, identity)) throw;
                auto receipt=lookupMain(); if (!receipt.isEmpty()) return receipt;
                continue;
            }
            auto diagnostic = failure.diagnostic;
            if (diagnostic.contains("network_error_code")) {
                auto failures = state["network_failures"].toArray();
                failures.append(Object{{"network_error_code", diagnostic["network_error_code"]}, {"http_status", failure.status},
                    {"method", diagnostic["method"]}, {"request_phase", diagnostic["request_phase"]}, {"time", nowSeconds()}});
                while (failures.size() > 8) failures.removeAt(0);
                state["network_failures"] = failures;
                saveState();
            }
            if (state.contains("network_failures")) diagnostic["network_failures"] = state["network_failures"];
            const auto account = state.value("account_id").toString();
            const auto publicAccount = diagnostic["account_id"].toString();
            const auto scope = QString::fromLatin1(QCryptographicHash::hash(("FBW:edgeone:" + publicAccount).toUtf8(), QCryptographicHash::Sha256).toHex()).left(32);
            const bool missingOriginal = !pollPath.isEmpty() && failure.status == 404 && diagnostic["code"] == "NO_ORIGINAL_TURN" &&
                diagnostic["server_request_id"] == request["request_id"] && !publicAccount.isEmpty() &&
                !account.isEmpty() && store.setting("canvas-session")["account_id"] == account &&
                diagnostic["owner_scope"] == account && diagnostic["owner_scope"] == scope &&
                diagnostic["resume_original_post"] == true && state["request_hash"] == digest(request);
            if (missingOriginal && !state["missing_record_post_retry_done"].toBool()) {
                state["missing_record_post_retry_done"] = true; saveState(); pollPath.clear(); continue;
            }
            if (failure.status == 0 && (pollPath.isEmpty() || getFailures++ < 2)) {
                pollPath = expectedPath;
                for (int elapsed = 0; elapsed < 250 * qMax(1, getFailures); elapsed += 50) { stopped(cancel); QThread::msleep(50); }
                continue;
            }
            if (!pollPath.isEmpty() && failure.status == 404)
                throw ServiceFailure("原审查读取尚无可核对回执，原请求与账号绑定保留", 404, true, diagnostic);
            throw ServiceFailure(QString::fromUtf8(failure.what()), failure.status, failure.uncertain, diagnostic);
        }
        sameIdentity(store, identity);
        if (direction) {
            state["last_response"] = result;
            state["status"] = result["status"];
            saveState();
        }
        if (result["status"] != "pending") return result;
        if (main) {
            if (!matchedMainReceipt(result, request) || result["request_id"] != request["request_id"] || result["poll_path"] != expectedPath) {
                stopped(cancel);
                throw ServiceFailure("原导演回执进度无法核对，已保留原请求", 202, true);
            }
            auto receipt=lookupMain(); if (!receipt.isEmpty()) return receipt;
            continue;
        }
        stopped(cancel);
        if (direction) {
            if (result["poll_path"] != expectedPath)
                throw ServiceFailure("方向审查进度路径尚未核对，原请求已保留，请沿原会话恢复", 202, true,
                    {{"run_id", request["run_id"]}, {"request_id", request["request_id"]}, {"seq", request["seq"]}});
            pollPath = expectedPath;
            if (result["execution_state"] == "queued" && result["code"] == "BACKGROUND_WAKE_PENDING" &&
                result["resume_original_post"].toBool() && !state["wake_retry_done"].toBool()) {
                state["wake_retry_done"] = true;
                saveState();
                pollPath.clear();
            }
        }
        if (deadline.elapsed() >= (direction ? 3500000 : 180000))
            throw ServiceFailure("导演原回合仍在处理，原请求已保留，请沿原会话恢复查询", 202, true);
        const auto waitMs = direction ? qBound(250, qMax(result["poll_after_ms"].toInt(1000),
            qMin(5000, 1000 + pendingCount++ * 250)), 5000) : 1000;
        for (int elapsed = 0; elapsed < waitMs; elapsed += 50) { stopped(cancel); QThread::msleep(50); }
    }
}
}

Object ProtectedDirector::turn(Store &store, const Object &request, const Cancel &cancel, const ThinkingUpdate &update) {
    const auto headers = update ? Headers{{"Accept", "application/x-ndjson"}} : Headers{};
    const auto response = ProtectedDirector::request(store, "POST", "/api/desktop/director/turn", json(request), cancel, headers, 180000, update);
    captureReviewReceipt(store, request, response.body, response.status, "http_wire");
    return turnResponse(request, response);
}
Object ProtectedDirector::poll(Store &store, const Object &request, const QString &path, const Cancel &cancel, int timeoutMs,
                               bool explicitLookup) {
    const bool main = request["role"] == "main";
    need((main || QStringList{"direction_review", "film_review", "direction_design", "production_input_review"}.contains(request["role"].toString())) &&
         QRegularExpression("^[A-Za-z0-9_-]{1,160}$").match(request["request_id"].toString()).hasMatch() &&
         path == "/api/desktop/director/turn/" + request["request_id"].toString(),
         "方向审查进度路径与原请求不匹配");
    if (main) {
        const auto session = store.setting("canvas-session"), state = store.setting("protected-turn-poll-" + request["request_id"].toString());
        const bool binding = explicitLookup ? store.job(request["run_id"].toString())["receipt_lookup_from"].isString()
            : state["main_lookup_attempted"].toBool() && state["request_hash"] == digest(request) &&
              state["account_id"] == session["account_id"] && state["poll_path"] == path;
        need(binding && boundMainRequest(store, request, session["identity_epoch"].toString()),
            "Main原回合查询缺少已持久请求与账号绑定");
    }
    const auto headers = request["role"] == "direction_design"
        ? ProtectedDirector::Headers{{"X-FBW-Director-Status", "1"}} : ProtectedDirector::Headers{};
    const auto response = ProtectedDirector::request(store, "GET", path, {}, cancel, headers, timeoutMs);
    captureReviewReceipt(store, request, response.body, response.status, "http_get");
    return turnResponse(request, response);
}

namespace {
bool isShotPromptTool(const QString &name) {
    return name == "save_video_prompt" || name == "save_wan3_prompt";
}

Object unfinishedVideoWork(Store &store, const Object &job, const QString &reply) {
    const auto task = job.value("production_task").toObject();
    const auto pid = job.value("project").toString();
    if (task.isEmpty() || pid.isEmpty() || task.value("project_id") != pid || task.value("paused").toBool() ||
        !QStringList{"generic", "delivery"}.contains(task.value("kind").toString()) ||
        job.value("workspace_approval").toObject().value("state") == "waiting" || job.value("stop_source") == "user" ||
        ProductionOverview::awaitsVideoUserDecision(reply)) return {};

    QMap<QString, Object> failedSteps;
    for (const auto &entry : job.value("actions").toArray()) {
        const auto step = entry.toObject();
        const auto tool = step.value("tool").toString();
        const auto target = step.value("target_id").toString();
        if (target.isEmpty() || (!isShotPromptTool(tool) && (tool != "enqueue_generation" || step["purpose"] != "video"))) continue;
        const auto key = (isShotPromptTool(tool) ? QString("prompt/") : QString("submit/")) + target;
        if (step["status"] == "failed") failedSteps[key] = Object{{"tool", tool}, {"target_id", target}, {"error", step["error"]}};
        else if (step["status"] == "executed") failedSteps.remove(key);
    }
    if (failedSteps.isEmpty() && !ProductionOverview::reportsOngoingVideoWork(reply)) return {};

    const auto project = store.get(pid);
    const auto shots = project.value("shots").toArray();
    const auto family = ModelSelection::state(project).value("family").toString();
    if (shots.isEmpty() || family.isEmpty()) return {};

    QStringList missingPrompts;
    QSet<QString> shotIds;
    for (const auto &value : shots) {
        const auto shot = value.toObject();
        const auto id = shot.value("id").toString();
        if (id.isEmpty()) continue;
        shotIds.insert(id);
        if (shot.value(family == "wan3" ? "wan_prompt" : "video_prompt").toString().trimmed().isEmpty())
            missingPrompts.append(id);
    }

    QSet<QString> covered;
    Array originalJobs;
    for (const auto &value : store.jobs(pid)) {
        const auto child = value.toObject();
        if (!isVideoGeneration(child)) continue;
        const auto plan = child.value("payload").toObject().value("plan").toObject();
        auto targets = plan.value("shot_ids").toArray();
        if (targets.isEmpty()) targets = Array{plan.value("target_id")};
        Array matched;
        const auto status = child.value("status").toString();
        for (const auto &target : targets) {
            if (!shotIds.contains(target.toString())) continue;
            matched.append(target);
            if (status != "failed" && status != "cancelled") covered.insert(target.toString());
        }
        if (originalJobs.size() < 48 && (!matched.isEmpty() || child.value("origin_agent_job") == job.value("id")))
            originalJobs.append(Object{{"job_id", child.value("id")}, {"shot_ids", matched}, {"status", status},
                {"service_receipt_status", child.value("protected_media_receipt").toObject().value("status")},
                {"error", Access::publicText(child.value("error").toString())}});
    }
    if (shotIds.isEmpty() || (missingPrompts.isEmpty() && covered.size() == shotIds.size())) return {};

    missingPrompts.sort();
    auto orderedCoverage = covered.values();
    orderedCoverage.sort();
    const auto missing = Array::fromStringList(missingPrompts);
    for (const auto &id : covered) failedSteps.remove("submit/" + id);
    for (const auto &id : shotIds) if (!missingPrompts.contains(id)) failedSteps.remove("prompt/" + id);
    if (failedSteps.isEmpty() && !ProductionOverview::reportsOngoingVideoWork(reply)) return {};
    Array failedReceipts;
    for (const auto &step : failedSteps) failedReceipts.append(step);
    const auto savedCount = shotIds.size() - missingPrompts.size();
    const auto checkpoint = digest(Object{{"family", family}, {"shot_count", shotIds.size()},
        {"missing_prompt_ids", missing}, {"shots_with_orders", Array::fromStringList(orderedCoverage)},
        {"failed_steps", Array::fromStringList(failedSteps.keys())}});
    return {{"tool", "video_production_continuation"}, {"progress_token", checkpoint}, {"family", family},
        {"shot_count", shotIds.size()}, {"saved_prompt_count", savedCount},
        {"missing_prompt_ids", Array::fromStringList(missingPrompts.mid(0, 48))}, {"original_video_jobs", originalJobs},
        {"failed_video_steps", failedReceipts},
        {"line", QString("%1 个镜头已有制作提示词，项目共 %2 镜头。已有 %3 镜头关联生成任务。")
            .arg(savedCount).arg(shotIds.size()).arg(covered.size())},
        {"instruction", "上一段回复后仍有镜头工作需要按工具回执核对。根据原用户请求和当前项目，"
            "使用实际工具完成其中仍未做的步骤。需要补提示词就保存到对应镜头；需要制作就先核对现有任务号，再提交未提交的范围。"
            "已有或待核对的任务按原任务号接回。这里的项目总数仅供查阅，不能扩大原任务范围。"
            "若已完成、只需给出说明或确实要等用户决定，请明确说明实际状态。"}};
}
}

void Engine::verifyDirectorReceipt(Store &store, Object &job, const Cancel &cancel) {
    const auto originalJob = job;
    const auto request = job["protected_pending_request"].toObject();
    const auto identity = job["protected_identity_epoch"].toString(), owner = job["protected_account_id"].toString();
    const auto id = request["request_id"].toString();
    const auto projectId = job["project"].toString();
    Object status{{"status", "unverified"}};
    bool adopted = false;
    bool localUndispatched = false;
    try {
        stopped(cancel);
        need(boundMainRequest(store, request, identity), "原回合与当前账号或项目不匹配");
        const auto saved = job["protected_native_receipts"].toObject();
        Object response;
        if (saved["request_id"] == id && saved["request_hash"] == digest(request))
            response = saved["response"].toObject();
        const bool local = job["director_orchestration"] == "harness-local-v1";
        if (local && response.isEmpty()) response = LocalDirectorTurn::receipt(store, request);
        if (local && response.isEmpty()) localUndispatched = LocalDirectorTurn::canResumeUndispatched(store, request);
        const bool fromServer = !local && response.isEmpty();
        if (fromServer) response = pollMainReceipt(store, request, identity, cancel, protectedTransport_, 90000, true, [&](const QString &message) {
            job["receipt_check"] = Object{{"status", "checking"}, {"message", message}};
            store.putJob(job);
            QMetaObject::invokeMethod(this, [this, projectId] { emit changed(projectId); }, Qt::QueuedConnection);
        });
        stopped(cancel);
        sameIdentity(store, identity, owner);
        if (completedMainReceipt(response, request)) {
            auto receipt = saved["request_id"] == id && saved["request_hash"] == digest(request) ? saved : Object{};
            receipt["request_id"] = id;
            receipt["request_hash"] = digest(request);
            receipt["project_revision"] = request["input"].toObject()["current_project"].toObject()["revision"];
            receipt["response"] = response;
            job["protected_native_receipts"] = receipt;
            recordReceipt(job, response, request["seq"].toInt());
            status = {{"status", "available"}, {"message", "已找回原回执。继续原会话时将复用已返回的内容。"}};
            status["source"] = fromServer ? "original_get" : "local_receipt";
            const auto project = store.get(projectId);
            const auto actions = job["actions"].toArray();
            const auto content = Access::publicText(response["content"].toString()).trimmed();
            const bool hasUnappliedWork = !response["tool_calls"].toArray().isEmpty() || response["continue_required"].toBool() ||
                !response["internal_tool_receipts"].toArray().isEmpty() || !job["asset_work_scope"].toObject().isEmpty() ||
                !job["asset_selection_completion"].toObject().isEmpty() || !job["budget_pause"].toObject().isEmpty() ||
                !ProtectedDirector::pendingCommitFailure(actions).isEmpty() || !ProtectedDirector::pendingDirectionStage(store, job).isEmpty() ||
                !unfinishedVideoWork(store, job, content).isEmpty();
            if (!content.isEmpty() && response["finish_reason"] == "stop" && !hasUnappliedWork &&
                project["revision"] == receipt["project_revision"]) {
                auto completed = job;
                ProtectedDirector::applyProof(completed, response, project, job["id"].toString(), "main");
                recordThinkingSummary(completed, response, request["seq"].toInt());
                ProductionOverview::recordDirectorReply(completed, request["seq"].toInt(), content);
                completed["result"] = Object{{"summary", content}, {"actions", actions}, {"revision", project["revision"]}};
                completed["partial_text"] = content;
                completed["protected_seq"] = request["seq"].toInt() + 1;
                completed["protected_tool_results"] = Array{};
                for (const auto key : {"protected_pending_request", "protected_native_receipts", "error", "service_diagnostic", "live_thinking_summary"})
                    completed.remove(key);
                completed["finished"] = nowSeconds();
                job = completed;
                status["status"] = "restored";
                status["message"] = "已找回并显示原回复。";
                adopted = true;
            }
        } else if (response["status"] == "pending" || response["status"] == "unknown")
            status = {{"status", "pending"}, {"message", "原回合暂无完整回执，已保留任务和阶段成果。"}};
        else status["message"] = "返回的原回执不完整或无法核对，已保留原任务。";
    } catch (const std::exception &failure) {
        status["message"] = cancel && cancel->load() ? QString("已停止查询，原任务仍保留。")
            : Access::publicText(QString::fromUtf8(failure.what())).left(240);
        if (const auto *service = dynamic_cast<const ServiceFailure *>(&failure)) {
            status["code"] = service->diagnostic["code"];
            status["http_status"] = service->status;
            if (originalAbsent(*service,request,owner) && boundMainRequest(store,request,identity)) {
                localUndispatched=true;
                status["status"]="not_dispatched";
                status["message"]="已核对原回合尚未受理，可用原请求继续。";
            }
        }
    }
    const auto session = store.setting("canvas-session");
    if (session["account_id"] != owner || session["identity_epoch"] != identity) {
        job = originalJob;
        adopted = false;
        status = {{"status", "unverified"}, {"message", "账号已切换，请登录原账号后重新核对。"}};
    }
    const auto previous = job.take("receipt_lookup_from");
    const bool continueOriginal = job.take("continue_after_receipt_lookup").toBool() &&
        (status["status"] == "available" || localUndispatched) && !(cancel && cancel->load()) &&
        session["account_id"] == owner && session["identity_epoch"] == identity;
    job["status"] = adopted ? QJsonValue("succeeded") : continueOriginal ? QJsonValue("running") : previous;
    if (continueOriginal) {
        job.remove("error");
        job.remove("finished");
        auto task = job["production_task"].toObject();
        if (task["paused"].toBool()) {
            task["paused"] = false;
            job["production_task"] = task;
        }
        status["message"] = localUndispatched ? "正在继续尚未执行的原任务。" : "已找回原回执，正在继续剩余工作。";
    }
    job["receipt_check"] = status;
    store.putJob(job);
}

Object ProtectedDirector::turnResponse(const Object &request, const Response &response) {
    if (response.status >= 400) {
        const auto body = QJsonDocument::fromJson(response.body).object();
        Object diagnostic{{"http_status", response.status}, {"run_id", request["run_id"]},
            {"request_id", request["request_id"]}, {"seq", request["seq"]}};
        for (const auto key : {"status", "error_status", "code", "error", "expected_seq", "usage", "billing", "dispatch_state", "budget_snapshot"})
            if (body.contains(key)) diagnostic[key] = Access::publicValue(body[key]);
        for (const auto key : {"account_id", "owner_scope", "resume_original_post"})
            if (body.contains(key)) diagnostic[key] = body[key];
        if (body["request_id"].isString()) diagnostic["server_request_id"] = body["request_id"];
        auto receipt = body; receipt["run_id"] = request["run_id"];
        Object accounting;
        if (!body.contains("run_id") || body["run_id"] == request["run_id"])
            recordReceipt(accounting, receipt, request["seq"].toInt(), request["role"].toString("main"));
        if (accounting.contains("service_usage")) diagnostic["service_usage"] = accounting["service_usage"];
        const bool knownUnverified = body["status"] == "unverified";
        const bool rangeLimit = response.status == 413 || body["error_status"].toInt() == 413;
        const bool uncertain = !rangeLimit && !knownUnverified && (response.status == 408 || response.status == 409 || response.status == 429 || response.status >= 500);
        QString message;
        if (rangeLimit) {
            const auto detail = Access::publicText(body["error"].toString()).trimmed().left(400);
            message = "导演上下文或本次请求超出服务支持范围（HTTP 413）";
            if (!detail.isEmpty()) message += " · " + detail;
            message += "。原会话与请求已保留，请沿原任务核对后恢复。";
        } else if (body["code"] == "DIRECTOR_SERVICE_QUOTA_UNAVAILABLE") message = "制作服务当前额度不足，请联系服务方处理";
        else if (body["code"] == "API_BUDGET_EXCEEDED") message = "服务返回历史费用限制。已完成内容保留，请更新客户端后从原任务恢复；费用明细会继续记录实际用量。";
        else if (knownUnverified) {
            const auto detail = Access::publicText(body["error"].toString()).trimmed().left(300);
            message = "导演服务已记录本轮未核验，请保留原会话并核对修正结果";
            if (!detail.isEmpty() && detail != message) message += " · 服务回执：" + detail;
        }
        else if (response.status == 401 || response.status == 403) message = "导演服务需要有效的账号登录与使用权限";
        else message = uncertain ? "导演回合结果待核对，请沿原会话与原请求恢复" : "导演服务拒绝本次请求，请核对账号权限与项目输入";
        throw ServiceFailure(message, response.status, uncertain, diagnostic);
    }
    try { return decode(response.body); }
    catch (const Failure &) {
        throw ServiceFailure("原导演回执无法解析，请保留原请求恢复查询", response.status, true,
            {{"run_id", request["run_id"]}, {"request_id", request["request_id"]}, {"seq", request["seq"]}});
    }
}

void ProtectedDirector::applyProof(Object &job, const Object &response, const Object &project,
                                    const QString &runId, const QString &role) {
    const auto selected = ModelSelection::state(project);
    const auto proof = response["model_rule_proof"].toObject();
    if (proof.isEmpty() || selected["status"] != "selected") return;
    need(proof["run_id"] == runId && proof["role"] == role && proof["scope"] == "model_rules" &&
        proof["coverage"].toBool(), "导演服务规则凭据不完整");
    if (selected["status"] != "selected" || proof["selection_id"] != selected["selection_id"] || proof["family"] != selected["family"]) return;
    const auto sources = proof["source_hashes"].toObject();
    const auto basis = proof["rules_basis"].toString(proof["model_rules_basis_hash"].toString());
    need(!sources.isEmpty() && digest(sources) == basis && response["rules"].toObject()["sha256"] == basis,
         "导演服务规则版本凭据无法核对");
    for (auto it = sources.begin(); it != sources.end(); ++it)
        need(it.value().isString() && QRegularExpression("^[a-fA-F0-9]{64}$").match(it.value().toString()).hasMatch(), "导演服务规则摘要无效");
    const QMap<QString, QStringList> required{{"wan3", {"references/wan3-execution.md", "references/wan3-official.md"}},
        {"sd2.5", {"references/seedance25-auto-production.md"}}, {"h3", {"references/h3-execution.md"}}};
    for (const auto &name : required.value(selected["family"].toString()))
        need(!sources[name].toString().isEmpty(), "导演服务规则凭据缺少当前模型必需文档");
    if (selected["family"] == "wan3")
        need(!proof["wan_skill_hash"].toString().isEmpty() && sources["references/wan3-official.md"] == proof["wan_skill_hash"], "Wan3 官方规则摘要不一致");
    job["protected_rule_proof"] = proof;
    job["model_rules_family"] = selected["family"];
    job["model_rules_selection_id"] = selected["selection_id"];
    job["model_rules_basis_hash"] = basis;
    job["protected_rules_package_hash"] = response["rules"].toObject()["package_sha256"];
    if (selected["family"] == "wan3") {
        job["wan_skill_read"] = true;
        job["wan_skill_hash"] = proof["wan_skill_hash"];
        job["wan_rules_selection_id"] = selected["selection_id"];
    }
}

bool ProtectedDirector::rulesReady(const Object &job, const Object &selection) {
    const auto proof = job["protected_rule_proof"].toObject();
    return selection["status"] == "selected" && proof["coverage"].toBool() &&
        proof["family"] == selection["family"] && proof["selection_id"] == selection["selection_id"] &&
        proof["rules_basis"] == job["model_rules_basis_hash"] &&
        proof["scope"] == "model_rules" && proof["role"] == "main" && proof["run_id"] == job["id"] &&
        !proof["run_id"].toString().isEmpty();
}

void ProtectedDirector::mergeUsage(Object &job, const Array &incoming) {
    for (const auto &value : incoming) {
        const auto receipt = value.toObject();
        recordReceipt(job, receipt, receipt["seq"].toInt(), receipt["role"].toString());
    }
}
void ProtectedDirector::mergeRecoveredReview(Store &store, const QString &project, const QString &parentJob, const Object &review) {
    if (parentJob.isEmpty()) return;
    for (int attempt = 0; ; ++attempt) {
        const auto original = store.job(parentJob);
        const auto brief = review["trusted_review_brief"].toObject();
        const auto text = original["payload"].toObject()["text"].toString();
        const bool matchingBrief = brief["job_id"] == parentJob && text == brief["text"].toString();
        need(original["kind"] == "agent" && original["project"] == project &&
            (matchingBrief || (brief.isEmpty() && text.trimmed().isEmpty())), "原恢复审查与父任务范围不匹配");
        auto merged = original; mergeUsage(merged, review["service_usage"].toArray());
        if (original.contains("model_label")) merged["model_label"] = original["model_label"];
        else merged.remove("model_label");
        auto links = merged.value("direction_review_recoveries").toObject();
        links[review["server_run_id"].toString()] = Object{{"status", review["status"]}, {"design_basis", review["design_basis"]},
            {"review_context_basis", review["review_context_basis"]}, {"source_receipts", review["source_receipts"]}};
        merged["direction_review_recoveries"] = links;
        if (merged == original) return;
        if (store.compareSetJob(original, merged)) return;
        need(attempt < 3, "父任务同期更新，原审查费用回执保留，请继续原任务核对");
    }
}

Object ProtectedDirector::pendingCommitFailure(const Array &actions) {
    for (int index = actions.size() - 1; index >= 0; --index) {
        const auto action = actions[index].toObject();
        if (action["tool"] != "commit_direction") continue;
        if (action["status"] == "executed") return {};
        if (action["status"] == "failed") return action;
    }
    return {};
}

namespace {
Object assetRecord(const Array &items, const QString &id) {
    for (const auto &value : items) if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
bool reviewOnlyQuote(const QString &request, const QString &quote, const QString &asset,
                     const QStringList &targets, bool waiting) {
    if (quote.trimmed().isEmpty()) return false;
    const auto clauses = request.split(QRegularExpression("[。！？\\n，,；;]"), Qt::SkipEmptyParts);
    bool exact = false;
    for (const auto &clause : clauses) exact |= clause.trimmed() == quote.trimmed();
    if (!exact) return false;
    const auto text = quote.trimmed().toLower();
    if (QRegularExpression(QString::fromUtf8("(?:不要|不用|无需|不必|别|不需要)(?:再|再次|重复|反复)?(?:等|等待|问|确认|审核|审阅|审批)" )).match(text).hasMatch()) return false;
    for (const auto &prefix : {"此前", "之前", "上一轮", "上次", "原先", "以前", "先前", "原来"})
        if (text.startsWith(QString::fromUtf8(prefix))) return false;
    for (const auto &negative : {"不要只审查", "不能只审查", "不要仅审查", "并非只审查", "不是只审查", "不止审查",
                                "不要等", "不用等", "无需等", "不必等", "不要等待", "不用等待", "无需审核", "不用审核",
                                "已确认", "已经确认", "确认过了", "do not wait", "don't wait"})
        if (text.contains(QString::fromUtf8(negative))) return false;
    bool named = false;
    for (const auto &target : targets) named |= text.contains(target.toLower());
    if (named && !text.contains(asset.toLower())) return false;
    if (waiting) {
        bool human = false, decision = false, pending = false;
        for (const auto &word : {"我", "用户", "人工", "human", "my", "me", "user"}) human |= text.contains(QString::fromUtf8(word));
        for (const auto &word : {"确认", "审核", "审阅", "审批", "选择", "决定", "问我", "confirm", "review", "approval", "choose", "ask"}) decision |= text.contains(QString::fromUtf8(word));
        for (const auto &word : {"后", "再", "每", "需", "要", "等", "待", "问", "先", "请", "未经", "未获", "未得到", "after", "before", "each", "wait", "ask", "please"}) pending |= text.contains(QString::fromUtf8(word));
        return human && decision && pending;
    }
    for (const auto &scope : {"只审查", "仅审查", "只做审查", "仅做审查", "不采用", "不要采用", "暂不采用",
                              "不选用", "不要选用", "review only", "do not adopt"})
        if (text.contains(QString::fromUtf8(scope))) return true;
    bool mentionsAdoption = false;
    for (const auto &action : {"采用", "选用", "定稿", "select", "adopt"})
        mentionsAdoption |= request.contains(QString::fromUtf8(action), Qt::CaseInsensitive);
    if (!mentionsAdoption)
        for (const auto &action : {"审查", "检查", "inspect", "review"})
            if (text.contains(QString::fromUtf8(action))) return true;
    return false;
}
QString handoffRequest(Store &store, const Object &job, const Object &scope) {
    auto sourceId = scope["source_job_id"].toString(job["id"].toString());
    const auto factId = scope["confirmed_decision_id"].toString();
    if (!factId.isEmpty()) {
        const auto fact = assetRecord(store.get(job["project"].toString())["facts"].toArray(), factId);
        if (fact["kind"] != "confirmed_decision" || fact["source_job_id"].toString().isEmpty() ||
            !fact["quote"].toString().contains(scope["request_quote"].toString())) return {};
        sourceId = fact["source_job_id"].toString();
    }
    try {
        const auto source = store.job(sourceId);
        if (source["kind"] != "agent" || source["project"] != job["project"] ||
            !QStringList{"", "user", "codex", "user_interface"}.contains(source["payload"].toObject()["actor"].toString())) return {};
        return source["payload"].toObject()["text"].toString();
    } catch (const Failure &) { return {}; }
}
bool creativeHandoff(Store &store, const Object &job, const Object &scope, const QString &summary) {
    const auto question = scope["question"].toString().trimmed();
    if (question.isEmpty() || !summary.contains(question)) return false;
    auto technical = [](const QString &text) {
        for (const auto &word : {"revision", "read_project", "select_asset_version", "readback", "读取项目", "读取最新", "读取当前", "版本号", "技术收尾", "再说继续"})
            if (text.contains(QString::fromUtf8(word), Qt::CaseInsensitive)) return true;
        return false;
    };
    if (technical(question)) return false;
    const auto options = scope["options"].toArray(); QSet<QString> choices;
    bool completeOptions = options.size() >= 2;
    for (const auto &value : options) {
        const auto text = value.toString().trimmed().toLower();
        if (!value.isString() || text.isEmpty() || choices.contains(text) || technical(text) ||
            QStringList{"继续", "停止", "重试", "跳过", "确认", "采用", "不采用", "continue", "stop", "retry"}.contains(text)) completeOptions = false;
        choices.insert(text);
    }
    if (completeOptions) return true;
    const auto project = store.get(job["project"].toString());
    const auto objects = scope["review_objects"].toArray();
    if (objects.isEmpty()) return false;
    for (const auto &value : objects) {
        const auto object = value.toObject(); const auto id = object["asset_id"].toString();
        if (!value.isObject() || id != scope["asset_id"]) return false;
        const auto versions = job.value("asset_selection_candidates").toObject().value(id).toObject()["reviewed_versions"].toObject();
        const auto reviewed = versions.value(object["version_id"].toString()).toObject();
        const auto asset = assetRecord(project["assets"].toArray(), id);
        if (reviewed.isEmpty() || (!summary.contains(id) && (asset["title"].toString().isEmpty() || !summary.contains(asset["title"].toString())))) return false;
        try { AssetReview::requirePassed(store, project, asset, store.medium(reviewed["media_id"].toString(), job["project"].toString())); }
        catch (const Failure &) { return false; }
    }
    return true;
}
}

Object ProtectedDirector::assetWorkScopeGuide() {
    return {{"registration_tool", "save_direction"}, {"registration_path", "patch.bible.asset_work_scope"},
        {"storage", "current_agent_job_only"},
        {"instruction", "需要完成明确授权的整批资产检查或采用时，单独调用save_direction登记本run工作范围，patch仅含bible.asset_work_scope。填写run_id和source_job_id为当前真实current_user_job_id，request_quote逐字引用本轮授权原话，items含asset_id和steps(generate/review/adopt_passed)。generate仅登记已经实际入队或恢复过的generation_job_id，不新增生成或费用授权；现成候选检查填写media_ids。adopt_passed同时包含review。仅生成时无需登记review。登记后按真实当前basis逐项完成，failed/unverified保留并继续其它就绪候选，passed且已授权采用才选用和read_project读回。未完成事项由原生回执统计，不能用自然语言宣称全批已审。"}};
}

Object ProtectedDirector::registerAssetWorkScope(Store &store, Object &job, const Object &request) {
    const auto id = job.value("id").toString(), pid = job.value("project").toString();
    const auto actual = store.job(id);
    need(actual["kind"] == "agent" && actual["project"] == pid && actual["payload"] == job["payload"],
         "资产工作范围需绑定真实本轮导演任务");
    need(request["run_id"] == id && request["source_job_id"] == id, "资产工作范围需引用本轮真实用户消息，不能引用其他run");
    const auto text = actual["payload"].toObject()["text"].toString(), quote = request["request_quote"].toString();
    need(!quote.trimmed().isEmpty() && quote.size() <= 16000 && text.contains(quote), "资产工作范围原话与本轮真实消息不符");
    const auto actor = actual["payload"].toObject()["actor"].toString();
    need(QStringList{"", "user", "user_interface", "codex"}.contains(actor), "资产工作范围的消息来源无效");
    const auto items = request["items"].toArray();
    need(request["items"].isArray() && !items.isEmpty() && items.size() <= 30, "资产工作范围需有1至30个实际目标");
    const auto project = store.get(pid);
    Array normalized;
    QSet<QString> ids;
    for (const auto &value : items) {
        const auto item = value.toObject(); const auto aid = item["asset_id"].toString();
        const auto asset = assetRecord(project["assets"].toArray(), aid);
        need(value.isObject() && !aid.isEmpty() && !ids.contains(aid) && !asset.isEmpty(), "资产工作范围目标不存在或重复 · " + aid);
        ids.insert(aid);
        QSet<QString> steps;
        for (const auto &step : item["steps"].toArray()) {
            need(step.isString() && QStringList{"generate", "review", "adopt_passed"}.contains(step.toString()) && !steps.contains(step.toString()), "资产工作步骤无效或重复 · " + aid);
            steps.insert(step.toString());
        }
        need(item["steps"].isArray() && !steps.isEmpty() && (!steps.contains("adopt_passed") || steps.contains("review")), "资产采用步骤需包含实际检查 · " + aid);
        Array orderedSteps;
        for (const auto &step : {"generate", "review", "adopt_passed"}) if (steps.contains(step)) orderedSteps.append(step);
        const auto generationId = item["generation_job_id"].toString();
        bool linkedGeneration = false;
        if (!generationId.isEmpty()) {
            const auto generation = store.job(generationId), plan = generation["payload"].toObject()["plan"].toObject();
            need(generation["project"] == pid && generation["kind"] == "generation" && plan["purpose"] == "asset" && plan["target_id"] == aid,
                 "生成任务与资产工作范围不符 · " + aid);
            linkedGeneration = generation["origin_agent_job"] == id;
            for (const auto &entry : job["actions"].toArray()) {
                const auto action = entry.toObject();
                linkedGeneration |= action["status"] == "executed" && action["job_id"] == generationId &&
                    QStringList{"enqueue_generation", "enqueue_asset_batch", "resume_generation_job"}.contains(action["tool"].toString());
            }
            need(linkedGeneration, "只能登记本run实际入队或恢复过的生成任务 · " + aid);
        }
        need(!steps.contains("generate") || linkedGeneration, "generate步骤只登记本run已经实际受理的任务，不授权新生成 · " + aid);
        Array media;
        QSet<QString> seen;
        for (const auto &entry : item["media_ids"].toArray()) {
            const auto mid = entry.toString(); bool belongs = false;
            for (const auto &version : asset["versions"].toArray()) belongs |= version.toObject()["media_id"] == mid;
            need(entry.isString() && !seen.contains(mid) && belongs && store.medium(mid, pid)["kind"] == "image", "候选不属于当前资产 · " + aid);
            if (!generationId.isEmpty()) {
                bool delivered = false;
                for (const auto &output : store.job(generationId)["result"].toObject()["media"].toArray()) delivered |= output.toObject()["id"] == mid;
                need(delivered, "候选不是登记生成任务的实际交付 · " + aid);
            }
            seen.insert(mid); media.append(mid);
        }
        need(!item.contains("media_ids") || (item["media_ids"].isArray() && media.size() <= 16), "media_ids需为最多16个实际候选");
        need(linkedGeneration || !media.isEmpty(), "请登记真实生成任务或明确现成候选media_ids · " + aid);
        normalized.append(Object{{"asset_id", aid}, {"steps", orderedSteps}, {"generation_job_id", generationId}, {"media_ids", media}});
    }
    const Object definition{{"run_id", id}, {"source_job_id", id}, {"request_quote", quote}, {"items", normalized}};
    const auto existing = actual.value("asset_work_scope").toObject();
    if (!existing.isEmpty()) {
        need(existing["definition"] == definition, "本run工作范围已经登记，不能改写目标、步骤或来源");
        job["asset_work_scope"] = existing;
        return {{"revision", project["revision"]}, {"scope_registered", true}, {"reused", true}, {"run_asset_work_scope", assetWorkScopeState(store, job)}};
    }
    Array bindings;
    for (const auto &value : normalized) {
        auto item = value.toObject(); const auto asset = assetRecord(project["assets"].toArray(), item["asset_id"].toString());
        item["design_basis"] = AssetReview::basis(project, asset);
        item["original_adopted"] = asset.value("adopted"); item["original_selection"] = asset.value("selection");
        bindings.append(item);
    }
    auto updated = job;
    updated["asset_work_scope"] = Object{{"schema", "asset-work-scope/1"}, {"definition", definition}, {"items", bindings},
        {"project_id", pid}, {"owner", store.setting("canvas-session")["account_id"]}, {"registered_at", nowSeconds()}};
    need(store.compareSetJob(actual, updated), "本run范围同期更新，请读取原任务后核对");
    job = updated;
    return {{"revision", project["revision"]}, {"scope_registered", true}, {"run_asset_work_scope", assetWorkScopeState(store, job)}};
}

Object ProtectedDirector::assetWorkScopeState(Store &store, const Object &job) {
    const auto scope = job.value("asset_work_scope").toObject();
    if (scope.isEmpty()) return {};
    const auto project = store.get(job["project"].toString());
    Array items;
    int generated = 0, reviewed = 0, adopted = 0, issues = 0, remaining = 0, candidateCount = 0, reviewedCount = 0;
    for (const auto &value : scope["items"].toArray()) {
        const auto binding = value.toObject();
        const auto steps = binding["steps"].toArray();
        const auto aid = binding["asset_id"].toString();
        const auto asset = assetRecord(project["assets"].toArray(), aid);
        Object state{{"asset_id", aid}, {"title", asset["title"]}, {"steps", steps}, {"design_basis", binding["design_basis"]}};
        Array media = binding["media_ids"].toArray();
        QString pending;
        if (scope["owner"] != store.setting("canvas-session")["account_id"] || scope["project_id"] != job["project"])
            pending = "owner_changed";
        else if (asset.isEmpty() || AssetReview::basis(project, asset) != binding["design_basis"]) pending = "design_changed";
        const auto generationId = binding["generation_job_id"].toString();
        if (!generationId.isEmpty()) {
            const auto generation = store.job(generationId);
            const auto status = generation["status"].toString();
            state["generation_job_id"] = generationId; state["generation_status"] = status;
            generated += status == "succeeded" ? 1 : 0;
            if (pending.isEmpty() && QStringList{"queued", "running"}.contains(status)) {
                const auto receipt = generation["protected_media_receipt"].toObject();
                pending = receipt["job"].toObject()["space_blocked"].toBool() ? "space_blocked" : "wait_original_generation";
            } else if (pending.isEmpty() && status != "succeeded") pending = "original_generation_needs_attention";
            if (media.isEmpty()) for (const auto &output : generation["result"].toObject()["media"].toArray()) {
                const QJsonValue delivered = output.toObject().value("id");
                for (const auto &version : asset["versions"].toArray())
                    if (version.toObject()["media_id"] == delivered && !media.contains(delivered)) media.append(delivered);
            }
        }
        Array candidates; QStringList passedVersions; bool allReviewed = !media.isEmpty(), hasIssues = false;
        for (const auto &mid : media) {
            const auto medium = store.medium(mid.toString(), job["project"].toString());
            const auto review = AssetReview::state(project, asset, medium);
            const bool actual = review.contains("id") && review["coverage"] == "actual_image" && !review["sources"].toArray().isEmpty() && !review["checks"].toObject().isEmpty();
            auto status = review.contains("id") ? review["status"].toString() : QString("not_reviewed");
            bool terminal = actual && QStringList{"passed", "failed", "unverified"}.contains(status);
            if (terminal && status == "passed") {
                try { AssetReview::requirePassed(store, project, asset, medium); }
                catch (const Failure &) { terminal = false; status = "stale"; }
            }
            Object candidate{{"media_id", mid}, {"media_sha256", medium["sha256"]}, {"status", status}, {"reviewed", terminal}};
            if (review.contains("id")) { candidate["review_id"] = review["id"]; candidate["evidence"] = review["evidence"]; candidate["checks"] = review["checks"]; }
            for (const auto &version : asset["versions"].toArray()) if (version.toObject()["media_id"] == mid) {
                candidate["version_id"] = version.toObject()["id"];
                if (terminal && status == "passed") passedVersions.append(version.toObject()["id"].toString());
                break;
            }
            ++candidateCount; reviewedCount += terminal ? 1 : 0; allReviewed &= terminal;
            hasIssues |= terminal && status != "passed";
            if (pending.isEmpty() && steps.contains("review") && !terminal)
                pending = review.contains("id") ? "review_receipt_needs_attention" : "inspect_existing_candidate";
            candidates.append(candidate);
        }
        if (pending.isEmpty() && media.isEmpty()) pending = "candidate_missing";
        if (allReviewed) ++reviewed;
        if (hasIssues) ++issues;
        if (pending.isEmpty() && steps.contains("adopt_passed") && !passedVersions.isEmpty()) {
            const auto selected = asset["adopted"].toString();
            if (!passedVersions.contains(selected)) {
                const bool unchanged = asset.value("adopted") == binding.value("original_adopted") && asset.value("selection") == binding.value("original_selection");
                pending = unchanged ? "select_passed_candidate" : "selection_changed";
            } else {
                const auto readback = job.value("asset_work_readback").toObject().value(aid).toObject();
                if (readback["version_id"] != selected || readback["design_basis"] != binding["design_basis"]) pending = "read_project_back";
                else ++adopted;
            }
        }
        state["candidates"] = candidates; state["remaining"] = pending; state["has_issues"] = hasIssues;
        state["current_adopted"] = asset["adopted"];
        remaining += !pending.isEmpty() ? 1 : 0; items.append(state);
    }
    return {{"schema", "asset-work-progress/1"}, {"run_id", job["id"]}, {"items", items}, {"asset_count", items.size()},
        {"generated_asset_count", generated}, {"candidate_count", candidateCount}, {"reviewed_candidate_count", reviewedCount}, {"reviewed_asset_count", reviewed},
        {"adopted_asset_count", adopted}, {"assets_with_issues", issues}, {"remaining_count", remaining},
        {"completion_state", remaining ? "partial" : issues ? "completed_with_issues" : "completed"}};
}

Object ProtectedDirector::scopedAssetGeneration(Store &store, const Object &job, const QString &target) {
    const auto scope = job.value("asset_work_scope").toObject();
    if (scope.isEmpty()) return {};
    for (const auto &value : scope["items"].toArray()) {
        const auto item = value.toObject(); if (item["asset_id"] != target) continue;
        need(!item["generation_job_id"].toString().isEmpty(), "已登记范围仅核对现成候选，不能据此新建付费生成");
        return store.job(item["generation_job_id"].toString());
    }
    throw Failure("本run已登记资产范围不包含此生成目标，不能借收尾扩展付费生成");
}

void ProtectedDirector::requireAssetWorkCandidate(Store &store, const Object &job, const QString &aid,
                                                  const QString &media, bool adopting) {
    const auto scope = job.value("asset_work_scope").toObject();
    if (scope.isEmpty()) return;
    const auto project = store.get(job["project"].toString());
    need(scope["owner"] == store.setting("canvas-session")["account_id"], "资产工作范围属于原账号");
    for (const auto &value : scope["items"].toArray()) {
        const auto item = value.toObject(); if (item["asset_id"] != aid) continue;
        const auto asset = assetRecord(project["assets"].toArray(), aid);
        need(AssetReview::basis(project, asset) == item["design_basis"], "资产设计依据已变化，保留本run原检查范围，不自动付费重审");
        need(item["steps"].toArray().contains(adopting ? "adopt_passed" : "review"), "本run未登记该资产的检查或采用步骤");
        bool bound = item["media_ids"].toArray().contains(media);
        for (const auto &entry : asset["versions"].toArray()) {
            const auto version = entry.toObject();
            bound |= version["media_id"] == media && !item["generation_job_id"].toString().isEmpty() && version["job_id"] == item["generation_job_id"];
        }
        need(bound, "图片不在本run已登记的实际候选范围内");
        return;
    }
    throw Failure("检查或采用目标不在本run已登记资产范围内");
}

void ProtectedDirector::trackAssetReview(Object &job, const Object &project, const Object &review) {
    if (!job.value("asset_work_scope").toObject().isEmpty()) return;
    if (job["kind"] != "agent" || job["project"] != project["id"] || job["id"].toString().isEmpty() ||
        review["kind"] != "asset" || review["status"] != "passed" || review["coverage"] != "actual_image") return;
    const auto asset = assetRecord(project["assets"].toArray(), review["target"].toString());
    QString version;
    for (const auto &value : asset["versions"].toArray()) if (value.toObject()["media_id"] == review["media_id"]) {
        if (!version.isEmpty()) return;
        version = value.toObject()["id"].toString();
    }
    if (version.isEmpty()) return;
    auto tracked = job.value("asset_selection_candidates").toObject();
    const auto old = tracked.value(asset["id"].toString()).toObject();
    auto versions = old.value("reviewed_versions").toObject();
    versions[version] = Object{{"asset_id", asset["id"]}, {"version_id", version}, {"media_id", review["media_id"]},
        {"review_id", review["id"]}, {"design_basis", review["design_basis"]}};
    auto candidate = old;
    if (candidate.isEmpty()) candidate = {{"original_adopted", asset.value("adopted")}, {"original_selection", asset.value("selection")}};
    const auto target = old.value("selected_version_id").toString(version);
    const auto selected = versions.value(target).toObject();
    for (auto field = selected.begin(); field != selected.end(); ++field) candidate[field.key()] = field.value();
    candidate["reviewed_versions"] = versions;
    tracked[asset["id"].toString()] = candidate;
    job["asset_selection_candidates"] = tracked;
}

void ProtectedDirector::trackAssetChoice(Object &job, const QString &asset, const QString &version) {
    auto tracked = job.value("asset_selection_candidates").toObject();
    auto candidate = tracked.value(asset).toObject();
    const auto selected = candidate.value("reviewed_versions").toObject().value(version).toObject();
    if (selected.isEmpty()) return;
    if (candidate["version_id"] != version) candidate.remove("readback_version");
    for (auto field = selected.begin(); field != selected.end(); ++field) candidate[field.key()] = field.value();
    candidate["selected_version_id"] = version; tracked[asset] = candidate; job["asset_selection_candidates"] = tracked;
}

void ProtectedDirector::trackAssetReadback(Object &job, const Object &project) {
    if (!job.value("asset_work_scope").toObject().isEmpty()) {
        Object readback;
        for (const auto &value : job.value("asset_work_scope").toObject()["items"].toArray()) {
            const auto item = value.toObject(); const auto aid = item["asset_id"].toString();
            const auto asset = assetRecord(project["assets"].toArray(), aid);
            readback[aid] = Object{{"version_id", asset["adopted"]}, {"design_basis", AssetReview::basis(project, asset)}};
        }
        job["asset_work_readback"] = readback;
        return;
    }
    auto tracked = job.value("asset_selection_candidates").toObject();
    if (tracked.isEmpty()) return;
    job["asset_selection_read_revision"] = project["revision"];
    for (auto item = tracked.begin(); item != tracked.end(); ++item) {
        auto candidate = item.value().toObject();
        const auto asset = assetRecord(project["assets"].toArray(), item.key());
        if (asset["adopted"] == candidate["version_id"]) candidate["readback_version"] = asset["adopted"];
        else candidate.remove("readback_version");
        item.value() = candidate;
    }
    job["asset_selection_candidates"] = tracked;
}

void ProtectedDirector::requireUnchangedAssetChoice(const Object &job, const Object &asset, const QString &version) {
    if (!job.value("asset_work_scope").toObject().isEmpty()) {
        for (const auto &value : job.value("asset_work_scope").toObject()["items"].toArray()) {
            const auto item = value.toObject(); if (item["asset_id"] != asset["id"]) continue;
            need(item["steps"].toArray().contains("adopt_passed"), "本run该资产只登记检查，不能据此采用");
            need(asset["adopted"] == version || (asset.value("adopted") == item.value("original_adopted") && asset.value("selection") == item.value("original_selection")),
                 "资产采用已同期更新，请保留当前真实选择");
            return;
        }
        throw Failure("采用目标不在本run已登记资产范围内");
    }
    const auto candidate = job.value("asset_selection_candidates").toObject().value(asset["id"].toString()).toObject();
    const auto versions = candidate.value("reviewed_versions").toObject();
    if (candidate.isEmpty() || (candidate["version_id"] != version && !versions.contains(version)) || asset["adopted"] == version) return;
    const auto selection = asset.value("selection").toObject();
    if (selection["source_job_id"] == job["id"] && QStringList{"director", "codex"}.contains(selection["actor"].toString()) &&
        versions.contains(asset["adopted"].toString())) return;
    need(asset.value("adopted") == candidate.value("original_adopted") &&
         asset.value("selection") == candidate.value("original_selection"),
         "该资产的采用决定在本轮审查后已更新，请保留当前选择并核对最新用户要求");
}

Object ProtectedDirector::pendingAssetSelection(Store &store, const Object &job) {
    if (!job.value("asset_work_scope").toObject().isEmpty()) {
        auto state = assetWorkScopeState(store, job);
        if (state["remaining_count"].toInt() == 0) return {};
        state["tool"] = "asset_work_scope";
        state["progress_token"] = digest(state);
        state["instruction"] = "这是本run已登记的实际资产步骤。按remaining逐项补现成候选检查、passed采用和read_project读回。failed/unverified终态保留证据并继续其它目标，不能重复生成或新增收费返修。已有原请求pending只核原编号。所有已登记目标真实完成后再总结，逐目标报告生成、已审及采用，不能把未审声称已审。";
        return state;
    }
    const auto tracked = job.value("asset_selection_candidates").toObject();
    if (tracked.isEmpty()) return {};
    const auto project = store.get(job["project"].toString());
    Array pending;
    const auto scope = job.value("asset_selection_scope").toObject();
    for (auto item = tracked.begin(); item != tracked.end(); ++item) {
        if (QStringList{"review_only", "awaiting_user", "creative_question"}.contains(scope.value(item.key()).toObject()["decision"].toString())) continue;
        auto candidate = item.value().toObject();
        const auto asset = assetRecord(project["assets"].toArray(), item.key());
        try {
            const auto medium = store.medium(candidate["media_id"].toString(), job["project"].toString());
            const auto review = AssetReview::state(project, asset, medium);
            candidate["current_status"] = review["status"];
            candidate["current_review_id"] = review["id"];
            AssetReview::requirePassed(store, project, asset, medium);
            requireUnchangedAssetChoice(job, asset, candidate["version_id"].toString());
            if (asset["adopted"] == candidate["version_id"] && candidate["readback_version"] == asset["adopted"]) continue;
            candidate["remaining"] = asset["adopted"] == candidate["version_id"] ? "readback" : "scope_then_select";
        } catch (const Failure &failure) {
            candidate["remaining"] = "blocked";
            candidate["error"] = Access::publicText(QString::fromUtf8(failure.what()));
        }
        candidate["current_adopted"] = asset["adopted"];
        candidate.remove("original_selection"); pending.append(candidate);
    }
    if (pending.isEmpty()) return {};
    return {{"tool", "select_asset_version"}, {"candidates", pending}, {"revision", project["revision"]},
        {"read_revision", job.value("asset_selection_read_revision")},
        {"progress_token", digest(Object{{"candidates", pending}, {"read_revision", job.value("asset_selection_read_revision")}})},
        {"instruction", "本run实际像素审查通过的候选尚有收尾事项。先依据原用户要求判断是否已授权采用。已授权时正常read_project取得当前revision，调用select_asset_version，再read_project核实际采用。技术读取和常规收尾不需用户再次说继续。此检查不新增制作、费用或采用授权，不代替创作取舍，也不越过阶段人工审核。blocked项按当前真实状态保留，不能采用failed/unverified/stale或覆盖同期用户选择。若原用户确实只审查或要求人审，可返回JSON {summary:用户可读总结,asset_selection_scope:[{asset_id,decision:review_only或awaiting_user,request_quote:真实用户完整分句,source_job_id:可选真实消息,confirmed_decision_id:可选既有确认事实,reason:实际范围}]}。等待只验证原人审要求，不赋采用权；本轮新要求优先，不用过去阶段门替代本轮已授权采用。真实新创作问题可用decision=creative_question，提供question（需逐字包含在summary中）、aspect（style/story/performance/editing/sound/visual/stage_review）、至少两个有实质差异的options或明确已展示的review_objects:[{asset_id,version_id}]。保留问题交用户判断。revision/read_project等可执行技术操作不构成创作问题或人工门。仍未完成时如实保留未完成事实。"}};
}

bool ProtectedDirector::continueAssetSelection(Store &store, Object &job, QString &summary, const Cancel &cancel) {
    auto goal = pendingAssetSelection(store, job);
    if (goal.isEmpty()) return false;
    if (!job.value("asset_work_scope").toObject().isEmpty()) {
        auto modelSummaries = job.value("asset_work_model_summaries").toArray();
        if (job.value("protected_pending_request").toObject().isEmpty() || modelSummaries.isEmpty() ||
            modelSummaries.last().toObject()["text"] != summary || modelSummaries.last().toObject()["protected_seq"] != job.value("protected_seq"))
            modelSummaries.append(Object{{"text", summary}, {"protected_seq", job.value("protected_seq")}});
        job["asset_work_model_summaries"] = modelSummaries;
        job["result"] = assetCompletionResult(store, job, {{"summary", summary}, {"actions", job["actions"]}});
        store.putJob(job);
        bool waiting = true;
        while (waiting) {
            stopped(cancel); waiting = false;
            bool ready = false;
            for (const auto &value : goal["items"].toArray()) {
                const auto remaining = value.toObject()["remaining"].toString();
                waiting |= remaining == "wait_original_generation";
                ready |= QStringList{"inspect_existing_candidate", "select_passed_candidate", "read_project_back"}.contains(remaining);
            }
            waiting &= !ready;
            if (waiting) {
                job["partial_text"] = "正在本地等待本run已受理的原资产任务，原请求和结果保留。";
                store.putJob(job);
                if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
                    QEventLoop events; QTimer::singleShot(100, &events, &QEventLoop::quit); events.exec();
                } else QThread::msleep(100);
                goal = pendingAssetSelection(store, job);
                if (goal.isEmpty()) return false;
            }
        }
        const auto previous = job.value("asset_selection_completion").toObject();
        const auto attempts = previous["progress_token"] == goal["progress_token"] ? previous["attempts"].toInt() : 0;
        job["asset_selection_completion"] = Object{{"progress_token", goal["progress_token"]}, {"attempts", attempts + 1}};
        job["result"] = assetCompletionResult(store, job, {{"summary", summary}, {"actions", job["actions"]}});
        job["partial_text"] = job["result"].toObject()["summary"]; store.putJob(job);
        bool actionable = false;
        for (const auto &value : goal["items"].toArray()) actionable |= QStringList{"inspect_existing_candidate", "select_passed_candidate", "read_project_back"}.contains(value.toObject()["remaining"].toString());
        need(actionable && attempts < 2, "已登记资产工作尚未完成，实际待核或并发变化已保留，请核对真实逐目标状态");
        return true;
    }
    const auto previous = job.value("asset_selection_completion").toObject();
    if (!previous.isEmpty() || summary.trimmed().startsWith('{')) {
        const auto parsed = QJsonDocument::fromJson(summary.toUtf8()).object();
        job["asset_selection_end_reply"] = summary;
        auto scopes = job.value("asset_selection_scope").toObject();
        const auto tracked = job.value("asset_selection_candidates").toObject();
        for (const auto &value : parsed["asset_selection_scope"].toArray()) {
            auto scope = value.toObject(); const auto id = scope["asset_id"].toString();
            if (!tracked.contains(id) || scope["reason"].toString().trimmed().isEmpty()) continue;
            const auto decision = scope["decision"].toString();
            bool valid = false;
            if (QStringList{"review_only", "awaiting_user"}.contains(decision))
                valid = reviewOnlyQuote(handoffRequest(store, job, scope), scope["request_quote"].toString(), id, tracked.keys(), decision == "awaiting_user");
            if (decision == "creative_question") valid = creativeHandoff(store, job, scope, parsed["summary"].toString());
            if (valid) scopes[id] = scope;
        }
        job["asset_selection_scope"] = scopes;
        if (!parsed["summary"].toString().trimmed().isEmpty()) summary = parsed["summary"].toString();
        goal = pendingAssetSelection(store, job);
        if (goal.isEmpty()) { store.putJob(job); return false; }
    }
    const auto attempts = previous["progress_token"] == goal["progress_token"] ? previous["attempts"].toInt() : 0;
    job["asset_selection_completion"] = Object{{"progress_token", goal["progress_token"]}, {"attempts", attempts + 1}};
    job["partial_text"] = "资产审查结果已保留，采用或读回仍有待完成事项。\n\n" + summary;
    job["result"] = Object{{"summary", job["partial_text"]}, {"completion_state", "partial"},
        {"model_summary", summary}, {"asset_selection_progress", goal}, {"actions", job["actions"]}};
    store.putJob(job);
    if (attempts < 2) return true;
    // The remaining work is real, but it does not invalidate the completed reviews or
    // Claude's delivered answer. Report the partial outcome without another model turn.
    auto completion = job["asset_selection_completion"].toObject();
    completion["partial_final"] = true;
    job["asset_selection_completion"] = completion;
    job["partial_text"] = summary;
    auto result = job["result"].toObject();
    result["summary"] = summary;
    job["result"] = result;
    store.putJob(job);
    return false;
}

Object ProtectedDirector::assetCompletionResult(Store &store, const Object &job, Object result) {
    if (!job.value("asset_work_scope").toObject().isEmpty()) {
        const auto state = assetWorkScopeState(store, job);
        result["model_summary"] = result.value("summary");
        auto summaries = job.value("asset_work_model_summaries").toArray();
        if (summaries.isEmpty() || summaries.last().toObject()["text"] != result["summary"] || summaries.last().toObject()["protected_seq"] != job.value("protected_seq"))
            summaries.append(Object{{"text", result["summary"]}, {"protected_seq", job.value("protected_seq")}});
        result["model_summary_history"] = summaries;
        result["completion_state"] = state["completion_state"];
        result["asset_work_progress"] = state;
        QStringList lines{QString("本轮资产范围共%1项，已登记原生成完成%7项，当前依据实际已审%2项、%3张候选，已采用并读回%4项，存在问题%5项，未完成%6项。")
            .arg(state["asset_count"].toInt()).arg(state["reviewed_asset_count"].toInt()).arg(state["reviewed_candidate_count"].toInt())
            .arg(state["adopted_asset_count"].toInt()).arg(state["assets_with_issues"].toInt()).arg(state["remaining_count"].toInt()).arg(state["generated_asset_count"].toInt())};
        for (const auto &value : state["items"].toArray()) {
            const auto item = value.toObject(); QStringList observations;
            const QMap<QString, QString> labels{{"passed", "核验通过"}, {"failed", "需调整"}, {"unverified", "待复核"},
                {"not_reviewed", "未审查"}, {"stale", "依据已变化"}};
            const QMap<QString, QString> remainingLabels{{"owner_changed", "需登录原账号核对"}, {"design_changed", "设计已变化，需重新核对范围"},
                {"space_blocked", "作品已生成，待处理保存容量"}, {"wait_original_generation", "原生成任务仍在处理"},
                {"original_generation_needs_attention", "原生成任务待核对"}, {"review_receipt_needs_attention", "审查回执待核对"},
                {"inspect_existing_candidate", "待核验现成候选"}, {"candidate_missing", "待核对本机候选"},
                {"select_passed_candidate", "通过的候选待选用"}, {"selection_changed", "选用已变化，待核对"}, {"read_project_back", "选用后待读回确认"}};
            const auto candidates = item["candidates"].toArray();
            for (int index = 0; index < candidates.size(); ++index) {
                const auto candidate = candidates[index].toObject();
                const auto label = labels.value(candidate["status"].toString(), "待核对");
                observations.append(candidates.size() > 1 ? QString("候选%1%2").arg(index + 1).arg(label) : label);
            }
            const auto remaining = item["remaining"].toString();
            QString completion = remaining.isEmpty() ? QString("本次登记步骤已完成") : remainingLabels.value(remaining, "仍有事项待核对");
            if (remaining.isEmpty() && item["steps"].toArray().contains("adopt_passed") && !item["current_adopted"].toString().isEmpty() &&
                observations.join(" ").contains("核验通过")) completion = "已选用并读回";
            lines.append(item["title"].toString("资产") + " · " + observations.join(" / ") + " · " + completion);
        }
        result["summary"] = lines.join('\n');
        return result;
    }
    const auto scopes = job.value("asset_selection_scope").toObject();
    if (scopes.isEmpty()) return result;
    result["asset_selection_scope"] = scopes;
    for (const auto &value : scopes)
        if (QStringList{"awaiting_user", "creative_question"}.contains(value.toObject()["decision"].toString())) result["completion_state"] = "waiting_for_user";
    return result;
}

void ProtectedDirector::trackDirectionStage(Object &job, const Object &draft) {
    const auto id = draft["draft_id"].toString();
    auto ids = job.value("direction_draft_ids").toArray();
    if (!ids.contains(id)) ids.append(id);
    job["direction_draft_ids"] = ids;
    job["direction_active_draft"] = id;
}

Object ProtectedDirector::pendingDirectionStage(Store &store, const Object &job) {
    const auto id = job.value("direction_active_draft").toString();
    if (id.isEmpty() || !job.value("direction_draft_ids").toArray().contains(id)) return {};
    const auto draft = store.directionDraft(job["project"].toString(), id);
    const auto expected = draft["expected_counts"].toObject(), patch = draft["patch"].toObject();
    const auto planContract = patch["bible"].toObject()["direction_plan_contract"].toObject();
    const bool completePlan = planContract["schema"] == "direction-production-plan/1" && planContract["complete"] == true;
    if (draft["status"] != "draft" || (expected.isEmpty() && draft["expected_duration"].toDouble() <= 0 && !completePlan)) return {};
    const auto text = job["payload"].toObject()["text"].toString();
    const QRegularExpression partial(QString::fromUtf8(R"((?:只|仅|先)[^。！？\n]{0,16}(?:暂存|写入|保存)[^。！？\n]{0,8}(?:首批|第一批|部分|前[一二三四五六七八九十0-9]+(?:镜|条))|(?:暂存到这里|先到这里等我确认|等我确认后再补齐)|\b(?:only|just)\s+(?:stage|save)\s+(?:the\s+)?(?:first|partial)\b)"), QRegularExpression::CaseInsensitiveOption);
    bool partialPause = false;
    for (auto clause : text.split(QRegularExpression("[。！？\\n，,；;]"), Qt::SkipEmptyParts)) {
        clause = clause.trimmed();
        if (QRegularExpression("^(?:此前|之前|上一轮|上次|原先|以前|先前|原来|目前已|当前已)").match(clause).hasMatch()) continue;
        clause.remove(QRegularExpression("(?:不要|不能|不得|避免|别)(?:仅|只)[^。！？\\n]*"));
        if (partial.match(clause).hasMatch()) partialPause = true;
        const bool waiting = clause.contains("等我确认") || clause.contains("等待我确认");
        const bool negativeCommit = QRegularExpression("(?:不要|暂不|先别|不用|无需).{0,4}commit|do not.{0,6}commit", QRegularExpression::CaseInsensitiveOption).match(clause).hasMatch();
        if (!waiting && !negativeCommit && (clause.contains("commit_direction", Qt::CaseInsensitive) ||
            QRegularExpression("完成全部|补齐全部|继续完成本轮目标|完整完成|全部补齐|全部完成|继续补齐|finish all|complete all", QRegularExpression::CaseInsensitiveOption).match(clause).hasMatch())) partialPause = false;
    }
    if (partialPause) return {};
    auto commitScope = text;
    commitScope.remove(QRegularExpression(QString::fromUtf8(R"((?:不要|暂不|先别|无需|不用)\s*(?:调用\s*)?commit_direction|(?:不要|暂不|先别)\s*提交(?:草稿|镜表|导演设计)|do\s+not\s+(?:call\s+)?commit_direction)"), QRegularExpression::CaseInsensitiveOption));
    commitScope.remove(QRegularExpression("等我确认[^。！？\\n]{0,20}commit_direction", QRegularExpression::CaseInsensitiveOption));
    const bool commit = commitScope.contains("commit_direction", Qt::CaseInsensitive) ||
        QRegularExpression("提交(?:草稿|镜表|导演设计)|提交并读回|保存到正式项目").match(commitScope).hasMatch();
    Object counts, remaining;
    for (auto field = expected.begin(); field != expected.end(); ++field) {
        const auto count = patch[field.key()].toArray().size(); counts[field.key()] = count;
        if (count != field.value().toInt()) remaining[field.key()] = Object{{"actual", count}, {"expected", field.value()}};
    }
    const double duration = DirectionDesign::plannedDuration(patch);
    if (completePlan) {
        Array unfinished;
        for (const auto &value : patch["bible"].toObject()["edit_plan"].toObject()["clips"].toArray())
            if (value.toObject()["kind"] == "scene") unfinished.append(value.toObject()["scene_id"]);
        if (!unfinished.isEmpty()) remaining["unresolved_scenes"] = unfinished;
    }
    if (draft["expected_duration"].toDouble() > 0 && qAbs(duration - draft["expected_duration"].toDouble()) > (completePlan ? .001 : .0001))
        remaining["shot_duration"] = Object{{"actual", duration}, {"expected", draft["expected_duration"]}};
    if (remaining.isEmpty() && !commit) return {};
    Object result{{"tool", "stage_direction"}, {"draft_id", id}, {"draft_revision", draft["draft_revision"]},
        {"counts", counts}, {"expected_counts", expected}, {"expected_duration", draft["expected_duration"]},
        {"actual_duration", duration}, {"remaining", remaining}, {"commit_requested", commit},
        {"progress_token", digest(Object{{"patch", patch}, {"expected_counts", expected}, {"expected_duration", draft["expected_duration"]}})},
        {"instruction", "本run最后活动草稿尚未完成原任务。只按此draft_id及实际回执续写，其他草稿保留且不得混称条目。按真实用户范围补齐登记目标；若目标误含仅继承的既有事实，纠正目标而不重抄确认事实。小批次暂存仍需继续至登记目标齐备。用户要求提交时取得commit_direction成功回执并read_project核正式内容。该提醒不增加费用或创作授权。"}};
    if (expected.contains("facts") && !patch.contains("facts"))
        result["existing_project_facts"] = store.get(job["project"].toString())["facts"].toArray().size();
    Array waiting;
    for (const auto &value : job.value("direction_stage_wait_jobs").toArray()) {
        const auto target = store.job(value.toString());
        if (target["project"] == job["project"] && QStringList{"queued", "running", "unknown"}.contains(target["status"].toString())) waiting.append(value);
    }
    if (!waiting.isEmpty()) result["waiting_job_ids"] = waiting;
    return result;
}

bool ProtectedDirector::continueDirectionStage(Store &store, Object &job) {
    const auto goal = pendingDirectionStage(store, job);
    if (goal.isEmpty()) return false;
    const auto previous = job.value("direction_stage_completion").toObject();
    const auto attempts = previous["progress_token"] == goal["progress_token"] ? previous["attempts"].toInt() : 0;
    job["direction_stage_completion"] = Object{{"progress_token", goal["progress_token"]}, {"attempts", attempts + 1}};
    const QString summary = "导演任务尚未完成，当前草稿的实际暂存进度与缺口已保留，正式项目保持实际版本。";
    job["partial_text"] = summary;
    job["result"] = Object{{"summary", summary}, {"completion_state", "partial"}, {"draft_progress", goal}, {"actions", job["actions"]}};
    store.putJob(job);
    need(goal["waiting_job_ids"].toArray().isEmpty(), "草稿未完成，正在等待已登记原任务，已有成果保留");
    need(attempts < 2, "草稿登记目标仍未完成，自动继续未取得实际推进，已保留原稿与正式项目");
    return true;
}

Object ProtectedDirector::review(Store &store, const QString &runId, const QString &role, const Object &input,
                                 const Cancel &cancel, const std::function<Object(const Object &)> &transport) {
    need(QStringList{"direction_review", "storyboard_review", "asset_review", "film_review", "direction_design", "production_input_review"}.contains(role), "独立审查角色无效");
    const auto session = store.setting("canvas-session");
    const auto identity = session["identity_epoch"].toString();
    const auto bindingName = "protected-review-identity-" + runId;
    auto binding = store.setting(bindingName);
    if (binding.isEmpty()) {
        binding = {{"identity_epoch", identity}, {"account_id", session["account_id"]}};
        store.setSetting(bindingName, binding);
    }
    if (binding["account_id"] != session["account_id"])
        throw ServiceFailure("此独立审查属于原账号，请登录原账号后沿原请求恢复", 409, false);
    if (binding["identity_epoch"].toString() != identity) {
        need(!binding["account_id"].toString().isEmpty() && binding["account_id"] == session["account_id"],
             "此独立审查属于原账号，请登录原账号后沿原请求恢复");
        binding["identity_epoch"] = identity;
        store.setSetting(bindingName, binding);
    }
    if (binding.contains("input_hash") && binding["input_hash"] != digest(input))
        throw ServiceFailure("原独立审查输入已变化，请沿原任务核对", 409, true, {{"run_id", runId}});
    binding["input_hash"] = digest(input);
    store.setSetting(bindingName, binding);
    Object accounting{{"service_usage", binding["service_usage"].toArray()}};
    for (int seq = binding["next_seq"].toInt(); seq < 12; ++seq) {
        sameIdentity(store, identity);
        stopped(cancel);
        const Object request{{"run_id", runId}, {"request_id", requestId(runId, seq)}, {"seq", seq}, {"role", role},
            {"input", input}, {"tool_results", Array{}}};
        Object response;
        try { response = settledTurn(store, request, cancel, transport); }
        catch (const ServiceFailure &failure) {
            auto diagnostic = failure.diagnostic;
            ProtectedDirector::mergeUsage(accounting, diagnostic["service_usage"].toArray());
            diagnostic["service_usage"] = accounting["service_usage"];
            throw ServiceFailure(QString::fromUtf8(failure.what()), failure.status, failure.uncertain, diagnostic);
        }
        if (transport) captureReviewReceipt(store, request, json(response), 200, "mock_transport");
        need(response["run_id"] == runId && response["seq"].toInt(-1) == seq, "独立审查服务回合不匹配");
        recordReceipt(accounting, response, seq, role);
        binding["service_usage"] = accounting["service_usage"];
        binding["status"] = response["status"];
        store.setSetting(bindingName, binding);
        if (response["status"] == "unknown" || response["status"] == "pending")
            throw ServiceFailure("独立审查回合结果待核对，保持原会话", 202, true,
                {{"service_usage", accounting["service_usage"]}, {"run_id", runId}, {"request_id", request["request_id"]},
                 {"seq", seq}, {"status", response["status"]}});
        if (response["status"] != "completed")
            throw ServiceFailure("独立审查能力当前不可用，保留待核验", 503, false,
                {{"service_usage", accounting["service_usage"]}, {"status", response["status"]}, {"source_receipt_key", reviewReceiptKey(request)}});
        if (response["continue_required"].toBool()) {
            binding["next_seq"] = seq + 1;
            store.setSetting(bindingName, binding);
            continue;
        }
        if (!response["tool_calls"].toArray().isEmpty() || response["finish_reason"] != "stop" || response["content"].toString().trimmed().isEmpty())
            throw ServiceFailure("独立审查响应尚未完整结束", 200, false,
                {{"service_usage", accounting["service_usage"]}, {"status", "completed"}, {"source_receipt_key", reviewReceiptKey(request)}});
        auto result = response;
        result["service_usage"] = accounting["service_usage"];
        if (QStringList{"direction_review", "film_review", "direction_design", "production_input_review"}.contains(role)) result["source_receipt_key"] = reviewReceiptKey(request);
        return result;
    }
    throw Failure("独立审查回合达到上限，保留待核验");
}

namespace {
bool nonemptyContractIssues(const QJsonValue &value) {
    return (value.isArray() && !value.toArray().isEmpty()) ||
        (value.isObject() && !value.toObject().isEmpty()) ||
        (value.isString() && !value.toString().trimmed().isEmpty());
}
Object nativeDirectionContractGuard(const Object &job) {
    const auto receipt = job.value("native_direction_contract").toObject();
    if (receipt.isEmpty()) return {};
    const auto task = job.value("production_task").toObject();
    const auto text = job["payload"].toObject()["text"].toString();
    const bool completeScope = !task["paused"].toBool() &&
        (ProductionTask::authorizesDesignCompletion(text) ||
         (!task.isEmpty() && QStringList{"design", "delivery"}.contains(task["kind"].toString()) &&
          QRegularExpression("完整|全部|补齐|可执行|生产|制作|生成|导出").match(text).hasMatch())) &&
        !QRegularExpression("(?:只|仅|先)[^。！？\\n]{0,12}(?:提案|草稿|部分|首批|第一批)").match(text).hasMatch();
    const bool issues = completeScope && nonemptyContractIssues(receipt["native_contract_issues"]);
    if (!issues && !receipt["readback_required"].toBool()) return {};
    Object guard = receipt;
    guard["tool"] = "native_direction_contract";
    guard["instruction"] = "保存回执不等于制作完成。按native_contract_issues与next_actions在本轮已授权范围内自动补齐字段、类型和引用，保留原设计与用户决定；修复后保存并read_project核当前正式版本。读回和技术修复不需询问用户是否开始。direction不能冒充wan_prompt，视频正文须走对应保存工具。此门禁不新增媒体生成、审查费用或采用授权；真实创作选择、明确人审、账号权限或实际余额不足如实保留；项目不设累计预算上限，不要求设置/提高预算，也不因旧上限回执另开人工恢复审批。accepted仅受理，不得称产出、采用或导出。";
    if (!issues) guard["next_actions"] = Array{Object{{"tool", "read_project"}}};
    return guard;
}
bool deliveryAuthorized(const Object &job) {
    const auto task = job.value("production_task").toObject();
    const auto text = job.value("payload").toObject().value("text").toString();
    if (task.value("kind") != "delivery" || task.value("paused").toBool() || !ProductionTask::authorizes(text)) return false;
    auto scope = text;
    scope.remove(QRegularExpression("(?:不要|不用|无需|暂不|先不|不)(?:再|立即)?(?:导出|出片|交付)[^。！？\\n，,；;]*"));
    if (QRegularExpression("(?:只|仅)[^。！？\\n，,；;]{0,12}(?:提案|草稿|设计|生成|剪辑)|提案|报价").match(scope).hasMatch()) return false;
    return QRegularExpression("导出|出片|交付[^。！？\\n]{0,12}(?:成片|审看版|视频)|(?:制作|做出?)[^。！？\\n]{0,12}(?:成片|审看版)").match(scope).hasMatch();
}
bool safeExportFile(const QString &root, const QString &directory, const QString &name) {
    const auto safeName = [](const QString &part) {
        return !part.isEmpty() && part != "." && part != ".." && !part.contains('/') && !part.contains('\\') &&
            !part.contains(':') && QFileInfo(part).fileName() == part;
    };
    if (!safeName(directory) || !safeName(name)) return false;
    const auto base = QFileInfo(root + "/exports").canonicalFilePath();
    const auto folder = QFileInfo(root + "/exports/" + directory).canonicalFilePath();
    if (base.isEmpty() || folder.isEmpty() || !folder.startsWith(base + "/", Qt::CaseInsensitive)) return false;
    const QFileInfo file(folder + "/" + name);
    const auto canonical = file.canonicalFilePath();
    return file.isFile() && file.size() > 0 && canonical.startsWith(folder + "/", Qt::CaseInsensitive);
}
Object deliveryExportState(Store &store, const Object &job) {
    if (!deliveryAuthorized(job)) return {};
    const auto project = store.get(job.value("project").toString());
    Object state{{"tool", "delivery_completion"}, {"status", "not_exported"},
        {"basis", Store::contextHash(project)}, {"artistic_acceptance", "unverified"},
        {"instruction", "本轮已明确授权制作至审看版导出。设计保存、视频accepted或生成成功都不等于出片。按当前真实缺口自主完成适用且已经授权的检查、修复、采用与组接；本提醒不增加费用或采用权限，不代签QA。仅依据真实工具及文件回执汇报draft_exported，不得称最终通过。unknown/failed只核原任务及原因，禁止原样重投或重复付费。"}};
    QString exportId;
    for (const auto &value : job.value("actions").toArray()) {
        const auto action = value.toObject();
        if (action.value("tool") == "export_review" && action.value("status") == "executed" && !action.value("job_id").toString().isEmpty())
            exportId = action.value("job_id").toString();
    }
    if (!exportId.isEmpty()) {
        Object original;
        try { original = store.job(exportId); }
        catch (const Failure &) {
            state["status"] = "original_export_missing";
            state["export_job_id"] = exportId;
            state["next_actions"] = Array{Object{{"tool", "list_jobs"}, {"job_ids", Array{exportId}}, {"original_request_only", true}}};
            return state;
        }
        const auto payload = original.value("payload").toObject();
        if (original.value("project") == job.value("project") && original.value("kind") == "export" && payload.value("final") == false) {
            state["export_job_id"] = exportId;
            state["original_status"] = original.value("status");
            if (original.contains("error")) state["original_error"] = original.value("error");
            const auto status = original.value("status").toString();
            if (QStringList{"queued", "running", "unknown"}.contains(status)) {
                state["status"] = status == "unknown" ? "original_result_unknown" : "waiting_original_job";
                state["next_actions"] = Array{Object{{"tool", status == "unknown" ? "list_jobs" : "wait_for_jobs"},
                    {"job_ids", Array{exportId}}, {"original_request_only", true}}};
                if (status != "unknown") state["wait_job_ids"] = Array{exportId};
                return state;
            }
            if (status == "failed" || status == "cancelled") {
                state["status"] = "original_export_needs_attention";
                state["next_actions"] = Array{Object{{"tool", "list_jobs"}, {"job_ids", Array{exportId}}, {"original_request_only", true}}, Object{{"tool", "read_project"}}};
                return state;
            }
            const auto snapshot = payload.value("snapshot").toObject(), result = original.value("result").toObject();
            const auto report = result.value("report").toObject();
            bool hasPicture = false;
            for (const auto &value : snapshot.value("timeline").toArray()) hasPicture |= value.toObject().value("track") == "video";
            const bool current = hasPicture && snapshot.value("id") == project.value("id") && snapshot.value("timeline") == project.value("timeline") &&
                snapshot.value("spec") == project.value("spec") && Store::contextHash(snapshot) == Store::contextHash(project);
            const bool files = result.value("video") == "review.mp4" && result.value("package") == "delivery.zip" &&
                safeExportFile(store.root(), result.value("directory").toString(), result.value("video").toString()) &&
                safeExportFile(store.root(), result.value("directory").toString(), result.value("package").toString());
            if (status == "succeeded" && current && files && report.value("decoded").toBool()) {
                state["status"] = "draft_exported";
                state["export_result"] = result;
                state["next_actions"] = Array{};
                return state;
            }
            state["status"] = current ? "export_files_unverified" : "export_snapshot_stale";
        } else state["status"] = "export_job_scope_mismatch";
        // An invalid original receipt is not permission to submit a replacement export.
        state["next_actions"] = Array{Object{{"tool", "list_jobs"}, {"job_ids", Array{exportId}}, {"original_request_only", true}},
            Object{{"tool", "read_project"}}};
        return state;
    }
    // Existing accepted tasks are dependencies, not permission to submit replacements.
    Array waiting, uncertain;
    QSet<QString> linked;
    const auto proposal = job.value("native_user_decision").toObject().value("proposal_id").toString();
    for (const auto &value : job.value("actions").toArray()) {
        const auto id = value.toObject().value("job_id").toString(); if (!id.isEmpty()) linked.insert(id);
    }
    for (const auto &value : store.jobs(job.value("project").toString())) {
        const auto child = value.toObject();
        const auto plan = child.value("payload").toObject().value("plan").toObject();
        const bool sameBatch = !proposal.isEmpty() && plan.value("video_submission_proposal") == proposal;
        if (!isVideoGeneration(child) || (!sameBatch && child.value("origin_agent_job") != job.value("id") &&
              !linked.contains(child.value("id").toString()))) continue;
        const auto status = child.value("status").toString();
        if (status == "unknown" || status == "failed" || status == "cancelled") uncertain.append(child.value("id"));
        else if (status == "queued" || status == "running") waiting.append(child.value("id"));
    }
    if (!uncertain.isEmpty() || !waiting.isEmpty()) {
        const bool attention = !uncertain.isEmpty();
        state["status"] = attention ? "original_generation_needs_attention" : "waiting_original_job";
        state["next_actions"] = Array{Object{{"tool", attention ? "list_jobs" : "wait_for_jobs"},
            {"job_ids", attention ? uncertain : waiting}, {"original_request_only", true}}};
        if (!attention) state["wait_job_ids"] = waiting;
        return state;
    }
    Array next;
    const auto issues = DirectionContract::issues(project);
    if (project.value("shots").toArray().isEmpty()) next = Array{Object{{"tool", "read_project"}, {"reason", "按本轮已授权范围补齐真实导演设计，不虚构已制作镜头"}}};
    else if (!issues.isEmpty()) { state["native_contract_issues"] = issues; next = DirectionContract::nextActions(project); }
    else {
        bool missingPrompt = false;
        const auto family = ModelSelection::state(project).value("family").toString();
        for (const auto &value : project.value("shots").toArray()) {
            const auto shot = value.toObject();
            if (shot.value(family == "wan3" ? "wan_prompt" : "video_prompt").toString().trimmed().isEmpty()) missingPrompt = true;
        }
        bool hasVideo = false;
        for (const auto &value : project.value("timeline").toArray()) hasVideo |= value.toObject().value("track") == "video";
        if (missingPrompt && !hasVideo) next = DirectionContract::nextActions(project);
        else if (!hasVideo) next = Array{Object{{"tool", "read_project"}, {"step", "review_and_select_existing_media"}, {"requires_existing_authorization", true}},
            Object{{"tool", "assemble_rough_cut"}, {"requires_real_adopted_media_and_ranges", true}}};
        else try {
            EditPlan::requireComplete(store, project);
            for (const auto &value : project.value("timeline").toArray()) {
                const auto clip = value.toObject(); if (clip.value("track") == "subtitle") continue;
                const auto medium = store.medium(clip.value("media_id").toString(), project.value("id").toString());
                const QFileInfo file(store.mediaPath(medium.value("id").toString(), project.value("id").toString()));
                need(file.isFile() && file.size() > 0, "时间轴片源缺失或为空");
            }
            next = Array{Object{{"tool", "export_review"}, {"scope", "current_timeline_review_only"}}};
        } catch (const Failure &error) {
            state["timeline_issue"] = QString::fromUtf8(error.what());
            next = Array{Object{{"tool", "read_project"}}, Object{{"tool", "assemble_rough_cut"}, {"requires_real_adopted_media_and_ranges", true}}};
        }
    }
    state["next_actions"] = next;
    return state;
}
void recordNativeDirectionContract(Object &job, const QString &tool, const Object &out) {
    if (out.contains("error")) return;
    if (QStringList{"save_direction", "commit_direction"}.contains(tool) && out["revision"].isDouble()) {
        Object receipt{{"source_tool", tool}, {"revision", out["revision"]},
            {"readback_required", out["native_readback"].toObject()["revision"] != out["revision"]}};
        for (const auto *field : {"native_contract_issues", "production_ready", "next_actions"})
            if (out.contains(field)) receipt[field] = out[field];
        job["native_direction_contract"] = receipt;
    } else if (tool == "read_project") {
        auto receipt = job.value("native_direction_contract").toObject();
        const QJsonValue revision = out.value("project").toObject().value("revision");
        if (!receipt.isEmpty() && revision.isDouble() && revision.toInt() >= receipt["revision"].toInt()) {
            receipt["readback_required"] = false;
            for (const auto *field : {"native_contract_issues", "production_ready", "next_actions"})
                if (out.contains(field)) receipt[field] = out[field];
            job["native_direction_contract"] = receipt;
        }
    }
}

Object videoPreparationIssue(const Array &actions) {
    for (qsizetype index = actions.size(); index > 0; --index) {
        const auto action = actions.at(index - 1).toObject();
        if (action.value("tool") == "propose_video_submission")
            return action.value("code") == "VIDEO_PREPARATION_REQUIRED" ? action : Object{};
    }
    return {};
}
}

// 历史审查的长证据是主回合输入体积的主要来源；项目变大后会超出服务端模型上下文。
// 本机存储仍保留全部记录，模型只收到裁决状态、问题与截断后的证据摘要。
static Object reviewCompactedProject(const Object &project) {
    auto copy = project;
    Array reviews;
    for (const auto &value : project.value("reviews").toArray()) {
        const auto review = value.toObject();
        Object compact;
        for (const auto key : {"id", "kind", "status", "phase", "design_basis", "review_context_basis",
                 "observation_protocol", "observation_scope", "server_run_id", "superseded_by", "shot_ids"})
            if (review.contains(key)) compact[key] = review.value(key);
        auto evidence = review.value("evidence").toString();
        if (evidence.size() > 400) evidence = evidence.left(400) + "…";
        if (!evidence.isEmpty()) compact["evidence"] = evidence;
        Array issues;
        for (const auto &issueValue : review.value("issues").toArray()) {
            const auto issue = issueValue.toObject();
            Object kept;
            for (const auto key : {"check_id", "status", "shot_id", "fields", "invalid_asset_ids"})
                if (issue.contains(key)) kept[key] = issue.value(key);
            auto detail = issue.value("evidence").toString();
            if (detail.size() > 300) detail = detail.left(300) + "…";
            if (!detail.isEmpty()) kept["evidence"] = detail;
            auto repair = issue.value("repair").toString();
            if (repair.size() > 200) repair = repair.left(200) + "…";
            if (!repair.isEmpty()) kept["repair"] = repair;
            issues.append(kept);
        }
        if (!issues.isEmpty()) compact["issues"] = issues;
        reviews.append(compact);
    }
    if (project.contains("reviews")) copy["reviews"] = reviews;
    copy["reviews_compacted_for_context"] = Object{{"count", reviews.size()},
        {"note", "历史审查的逐项检查与长证据已按上下文体积截断；完整记录保留在项目版本历史与本机。裁决状态与问题摘要如实保留。"}};
    return copy;
}

bool Engine::reconcileDeliveryAfterMedia(Store &store, const Array &jobs) {
    const auto session = store.setting("canvas-session");
    const auto owner = session.value("account_id").toString();
    if (owner.isEmpty() || session.value("identity_epoch").toString().isEmpty()) return false;
    const auto isDirector = [](const Object &job) {
        return job.value("kind") == "agent" && !job.value("payload").toObject().value("local_answer").toBool();
    };
    const auto tracksDelivery = [&](const Object &job) {
        return isDirector(job) && !ProductionTask::asksStatus(job.value("payload").toObject().value("text").toString());
    };
    Object latest;
    QHash<QString, Object> byId;
    for (const auto &entry : jobs) {
        const auto job = entry.toObject();
        byId.insert(job.value("id").toString(), job);
        if (!isDirector(job)) continue;
        if (job.value("status") == "queued" || job.value("status") == "running") return false;
        if (!tracksDelivery(job)) continue;
        if (latest.isEmpty() || job.value("created").toDouble() > latest.value("created").toDouble()) latest = job;
    }
    if (latest.value("status") != "succeeded" || !deliveryAuthorized(latest) ||
        latest.value("protected_account_id") != owner || latest.value("protected_identity_epoch") != session.value("identity_epoch") ||
        !latest.value("protected_pending_request").toObject().isEmpty() ||
        !latest.value("budget_pause").toObject().isEmpty() || latest.value("workspace_approval").toObject().value("state") == "waiting" ||
        active_.contains(latest.value("id").toString()) || hasWaitingFollowup(store, latest)) return false;
    const auto result = latest.value("result").toObject(), previous = result.value("delivery_completion").toObject();
    const auto wait = previous.value("wait_job_ids").toArray();
    if (result.value("completion_state") != "partial" || previous.value("status") != "waiting_original_job" || wait.isEmpty()) return false;

    const auto project = latest.value("project").toString();
    const auto originalExport = previous.value("export_job_id").toString();
    const auto persist = [&](const Object &updated) {
        return store.compareSetJob(latest, updated, [&] {
            if (store.setting("canvas-session") != session) return false;
            for (const auto &entry : store.jobs(project)) {
                const auto other = entry.toObject();
                if (other.value("id") == latest.value("id") || !isDirector(other)) continue;
                if (other.value("status") == "queued" || other.value("status") == "running" ||
                    (tracksDelivery(other) && other.value("created").toDouble() > latest.value("created").toDouble()))
                    return false;
            }
            return true;
        });
    };
    const auto attention = [&](const QString &id, const QString &status) {
        if (latest.value("delivery_media_attention").toObject() == Object{{"job_id", id}, {"status", status}}) return false;
        auto updated = latest;
        updated["delivery_media_attention"] = Object{{"job_id", id}, {"status", status}};
        return persist(updated);
    };
    bool waiting = false;
    for (const auto &entry : wait) {
        const auto child = byId.value(entry.toString());
        if (child.value("project") != project) return attention(entry.toString(), "missing");
        if (!originalExport.isEmpty()) {
            if (child.value("id") != originalExport || child.value("kind") != "export") return false;
        } else if (!isVideoGeneration(child)) return false;
        const auto status = child.value("status").toString();
        if (status == "queued" || status == "running") { waiting = true; continue; }
        if (status != "succeeded") return attention(entry.toString(), status);
        if (originalExport.isEmpty()) {
            bool available = false;
            for (const auto &entry : child.value("result").toObject().value("media").toArray()) {
                const auto medium = entry.toObject();
                if (medium.value("kind") != "video") continue;
                try { available |= QFileInfo(store.mediaPath(medium.value("id").toString(), project)).size() > 0; }
                catch (const Failure &) {}
            }
            if (!available) return attention(entry.toString(), "missing_media");
        }
    }
    if (waiting) return false;

    const auto current = deliveryExportState(store, latest);
    auto updated = latest;
    updated.remove("delivery_media_attention");
    if (current.value("status") == "draft_exported") {
        auto completed = result;
        completed["summary"] = "本轮审看版已导出，可以打开成片或交付包。";
        completed["completion_state"] = "draft_exported";
        completed["completion_scope"] = "review_export_only";
        completed["artistic_acceptance"] = "unverified";
        completed["delivery_completion"] = current;
        updated["result"] = completed;
        updated["delivery_completion"] = current;
    } else {
        if (!originalExport.isEmpty()) return attention(originalExport, current.value("status").toString());
        if (current.value("status") != "not_exported" || latest.value("delivery_media_resume").isObject()) return false;
        updated["delivery_media_resume"] = Object{{"original_job_ids", wait}};
        updated["delivery_completion"] = current;
        updated["queued_at"] = nowSeconds();
        updated["status"] = "queued";
        updated.remove("finished");
        updated.remove("error");
    }
    return persist(updated);
}

Object Engine::runProtectedAgent(Store &store, Object &job, const Cancel &cancel, const Progress &progress) {
    if (job["unified_workspace"].toBool()) {
        const auto result = UnifiedAgent::run(store,job,appRoot_,cancel,progress);
        if (!result.isEmpty()) return result;
    }
    QSet<QString> acknowledgedTools;
    bool useHarness = !job["workspace_native_fallback"].toBool();
    for (int reconnects = 0;; ++reconnects) {
        try {
            auto result = runProtectedAgentOnce(store, job, cancel, progress, acknowledgedTools, useHarness);
            if (result.contains("harness_tools")) result["harness_tools"] = acknowledgedTools.size();
            if (reconnects > 0) result["harness_recovered"] = true;
            if (!useHarness) result["harness_completion"] = job["workspace_native_fallback"].toBool()
                ? "continued_after_workspace_start_failure" : "continued_from_native_receipts";
            return result;
        } catch (const ServiceFailure &failure) {
            if (!useHarness || failure.diagnostic.value("code") != "HARNESS_LOCAL_WAIT" ||
                (cancel && cancel->load())) throw;
            const auto saved = store.job(job.value("id").toString());
            const auto request = saved.value("protected_pending_request").toObject();
            const auto receipts = saved.value("protected_native_receipts").toObject();
            const auto response = receipts.value("response").toObject();
            const bool locallySettled = receipts.value("request_id") == request.value("request_id") &&
                receipts.value("request_hash") == digest(request) && completedMainReceipt(response, request);
            const bool beforeDispatch = request.value("request_id").isString() &&
                failure.diagnostic.value("not_dispatched_request") == request.value("request_id");
            if (!locallySettled && !beforeDispatch) throw;
            job = saved;
            if (beforeDispatch) {
                job.remove("protected_pending_request");
                store.putJob(job);
            }
            // If restarting the local bridge still fails, resume the same Claude turn in
            // the native driver. Both paths use the same persisted request and tool receipts.
            useHarness = reconnects == 0;
            progress("导演正在接回已经完成的工作");
        }
    }
}

Object Engine::runProtectedAgentOnce(Store &store, Object &job, const Cancel &cancel, const Progress &progress,
                                     QSet<QString> &acknowledgedTools, bool useHarness) {
    const auto pid = job["project"].toString(), runId = job["id"].toString();
    const auto session = store.setting("canvas-session");
    if (!job.contains("protected_identity_epoch")) {
        need(job["protected_pending_request"].toObject().isEmpty() && job["protected_seq"].toInt() == 0,
             "历史导演会话缺少账号归属，请核对原任务后在当前账号发起新工作");
        job["protected_identity_epoch"] = session["identity_epoch"];
        job["protected_account_id"] = session["account_id"];
        store.putJob(job);
    }
    const auto identity = job["protected_identity_epoch"].toString();
    const auto owner = job["protected_account_id"].toString();
    sameIdentity(store, identity, owner);
    const auto handoff = [&](const QJsonValue &actions, const QJsonValue &revision) {
        const auto replies = ProductionOverview::directorReplies(job);
        return Object{{"summary", replies.isEmpty() ? QString{} : replies.last()},
            {"completion_state", "continued_with_user_input"}, {"actions", actions}, {"revision", revision}};
    };
    if (job.value("protected_pending_request").toObject().isEmpty() && hasWaitingFollowup(store, job))
        return handoff(job.value("actions"), store.get(pid).value("revision"));
    std::unique_ptr<HarnessDirectorRuntime> runtime;
    const auto orchestration = job["director_orchestration"].toString(job["payload"].toObject()["director_orchestration"].toString());
    const bool localDirector = orchestration == "harness-local-v1";
    const bool sharedLocalRules = orchestration == "harness-shared-v1";
    const bool workspaceDocuments = WorkspacePermissions::enabledForJob(job);
    if (useHarness && (orchestration == "harness-v1" || localDirector || sharedLocalRules))
        runtime = std::make_unique<HarnessDirectorRuntime>(HarnessDirectorRuntime::installation(appRoot_), runId, cancel, LocalProviders::llmProfile(store));
    const auto finishRuntime = [&](Object result) { return runtime ? runtime->finish(std::move(result)) : result; };
    const auto resumedBudgetPause = job.value("budget_pause").toObject();
    auto actions = job["actions"].toArray();
    auto results = job["protected_tool_results"].toArray();
    int seq = job["protected_seq"].toInt();
    for (;;) {
        stopped(cancel);
        sameIdentity(store, identity, owner);
        const auto project = store.get(pid);
        Object request = job["protected_pending_request"].toObject();
        const bool newRequest = request.isEmpty();
        if (request.isEmpty() && seq > 0 && hasWaitingFollowup(store, job))
            return finishRuntime(handoff(actions, project.value("revision")));
        if (request.isEmpty()) {
            Object input{{"current_project", reviewCompactedProject(project)}};
            if (job["unified_director"].toBool() && job["unified_handoff"].isObject())
                input["workspace_progress"] = job["unified_handoff"];
            else if (job["workspace_native_fallback"].toBool() && seq == 0)
                input["workspace_progress"] = Object{{"suggested_next_step", "本机项目运行器暂不可用。依据原始用户请求和项目附件，用本轮可用工具继续执行。需要目录或桌面操作的部分只如实说明实际完成情况。"}};
            const auto commitFailure = ProtectedDirector::pendingCommitFailure(actions);
            if (!commitFailure.isEmpty()) input["native_completion_guard"] = Object{
                {"tool", "commit_direction"}, {"error", commitFailure["error"]},
                {"instruction", "原生回执确认暂存稿尚未提交成功。沿原draft_id读取并按实际错误最小修复后提交，再read_project核对正式内容。P4共同时间及剪辑计划保存在shots/scenes/bible.edit_plan，timeline仅存真实媒体采用剪辑，保留草稿和已有成果。"}};
            else {
                auto stage = ProtectedDirector::pendingDirectionStage(store, job); stage.remove("progress_token");
                if (!stage.isEmpty()) input["native_completion_guard"] = stage;
            }
            const auto contractGuard = nativeDirectionContractGuard(job);
            if (!contractGuard.isEmpty()) {
                input["native_contract_guard"] = contractGuard;
                if (!input.contains("native_completion_guard")) input["native_completion_guard"] = contractGuard;
            }
            const auto preparation = videoPreparationIssue(actions);
            if (!preparation.isEmpty() && !input.contains("native_completion_guard"))
                input["native_completion_guard"] = Object{{"tool", "propose_video_submission"},
                    {"target_id", preparation.value("target_id")}, {"error", preparation.value("error")},
                    {"instruction", "请按回执修正镜头绑定、当前模型正文或相关素材，再执行当前用户要求的制作。"
                        "项目费用由订单自动记录。技术问题可在原任务里用实际工具继续。"}};
            if (!input.contains("native_completion_guard") && !job.value("asset_selection_completion").toObject().isEmpty()) {
                auto assets = ProtectedDirector::pendingAssetSelection(store, job); assets.remove("progress_token");
                if (!assets.isEmpty()) input["native_completion_guard"] = assets;
            }
            auto videoRecheck = job.value("video_progress_recheck").toObject();
            if (videoRecheck.take("next_seq").toInt(-1) == seq && !input.contains("native_completion_guard"))
                input["native_completion_guard"] = videoRecheck;
            const auto taskBrief = ProductionTask::brief(store, job);
            if (!taskBrief.isEmpty()) {
                input["production_task"] = taskBrief;
                // 资产任务按 P2 取资料，避免已选视频模型的项目一律落到 P1 默认值。
                if (taskBrief["kind"] == "asset") input["stage"] = "P2";
                if (!input.contains("native_completion_guard")) {
                    const auto taskGuard = ProductionTask::guard(store, job);
                    if (!taskGuard.isEmpty()) input["native_completion_guard"] = taskGuard;
                }
            }
            auto delivery = deliveryExportState(store, job);
            if (!delivery.isEmpty() && job.value("delivery_media_resume").isObject())
                delivery["instruction"] = delivery.value("instruction").toString() + "原视频回片后本轮自动恢复，请沿原片做核验、组接和导出。需要新生成时请单独向用户说明。";
            if (!delivery.isEmpty() && delivery.value("status") != "draft_exported") {
                input["delivery_completion"] = delivery;
                if (!input.contains("native_completion_guard")) input["native_completion_guard"] = delivery;
            }
            // Only the native continuation path writes this trusted receipt. Never read it
            // from tool arguments/payload, and do not turn a creative decision into a fee grant.
            const auto nativeDecision = job.value("native_user_decision").toObject();
            if (!nativeDecision.isEmpty()) {
                input["native_user_decision"] = nativeDecision;
                input["native_user_decision_scope"] = nativeDecision.value("kind") == "video_submission_authorization"
                    ? "confirmed_video_submission_scope_only_not_blanket_spend_authorization"
                    : "trusted_user_decision_only_not_new_spend_authorization";
            }
            input["current_user_job_id"] = job["id"];
            if (seq == 0) {
                const auto payload = job.value("payload").toObject();
                auto userRequest = payload.value("text").toString();
                if (payload.value("followup_to").isString())
                    userRequest += "\n\n[工作区] 这是刚才制作期间收到的补充。按这条修改相关成果，保留无关镜头、既有素材、已提交任务和费用记录。";
                const auto reference = payload.value("director_reference").toObject();
                if (!reference.isEmpty())
                    userRequest += "\n\n[工作区选中的成果] " + QString::fromUtf8(json(reference));
                const auto attachments = payload.value("attachments").toArray();
                bool imageAttached = reference.value("kind") == "media" &&
                    store.medium(reference.value("id").toString(), pid).value("kind") == "image";
                for (const auto &id : attachments)
                    imageAttached |= store.medium(id.toString(), pid).value("kind") == "image";
                if (imageAttached)
                    userRequest += "\n\n[工作区] 需要直接使用用户提供的资产原图时，明确分配图片职责，用 define_asset 的 generation.reference_media_ids 关联，再检查并选用候选。风格参考只作风格依据。";
                input["request"] = userRequest;
                input["director_tool_guidance"] = Object{
                    {"project_workflow", ProductionTask::workflowGuidance()},
                    {"video_execution", "用户明确要实际生成视频时，当前自然语言请求就是本轮任务。"
                        "按其内容用enqueue_canvas_generation、enqueue_canvas_batch或enqueue_generation直接执行。"
                        "费用随原订单自动记录，不需要报价卡、预设预算或第二次确认。只询问或只准备时保持只读或只保存。"},
                    {"standalone_video", "用户要单条独立视频时，可读画布目录后新增一个standalone_clip为true的视频节点。"
                        "使用可用provider_model、preset、seconds、generation_mode与实际text，再用enqueue_canvas_generation提交。"
                        "单独文字试片无需建立完整剧本、摄影镜头、角色资产或分镜图。"},
                    {"select_video_model", "由你结合对话理解用户指定、改选或委托的制作模型，直接使用explicit_user保存并继续；"
                        "任意自然表达都可作为来源，原生会关联当前消息。依据历史决定可给出source_job_id。只有比较或咨询时无需更改。"},
                    {"read_canvas", "回答实际可用的制作模型、时长、画幅、分辨率和参考模式时先读取当前目录。"
                        "以本项目可用线路支持值为准。纯比较只读规格，不修改设置或创建任务。"},
                    {"propose_video_submission", "此工具是按实际配置读取费用记录。用户只问费用时可调用；用户已经要求生成时直接排产。"
                        "以队列回执说明排产、正在生成和已归档，不将报价估算说成实际出片。"},
                    {"media_delivery", "交付生成原片时按实际文件元数据报告画幅、帧率和时长。"
                        "工程编辑帧率用于用户明确要求的剪辑导出，原片帧率无需对齐。"}};
                input["attachments"] = attachments;
                input["media"] = store.media(pid);
                Array history;
                int historyCharacters = 0;
                QList<Object> previousJobs;
                for (const auto &value : store.jobs(pid)) {
                    const auto previous = value.toObject();
                    if (previous.value("kind") == "agent" && previous.value("id") != job.value("id") &&
                        previous.value("created").toDouble() <= job.value("created").toDouble() &&
                        previous.value("status") != "queued") previousJobs.append(previous);
                }
                const auto created = [](const Object &previous) {
                    const auto value = previous.value("created");
                    return value.isDouble() && qIsFinite(value.toDouble()) && value.toDouble() > 0 ? value.toDouble() : 0.0;
                };
                std::stable_sort(previousJobs.begin(), previousJobs.end(), [&](const Object &left, const Object &right) {
                    if (created(left) != created(right)) return created(left) < created(right);
                    return left.value("id").toString() < right.value("id").toString();
                });
                for (auto previousIt = previousJobs.crbegin(); previousIt != previousJobs.crend() && history.size() < 12; ++previousIt) {
                    const auto &previous = *previousIt;
                    const auto text = previous["payload"].toObject()["text"].toString();
                    const auto answer = previous["payload"].toObject()["local_answer"].toBool()
                        ? QString{} : ProductionOverview::directorSummary(previous);
                    if (historyCharacters + text.size() + answer.size() > 48000) break;
                    history.prepend(Object{{"job_id", previous["id"]}, {"actor", previous["payload"].toObject()["actor"]},
                        {"request", text}, {"response", answer}});
                    historyCharacters += text.size() + answer.size();
                }
                input["chat_history"] = history;
                Array excerpts;
                for (const auto &id : job["payload"].toObject()["attachments"].toArray())
                    if (store.medium(id.toString(), pid)["kind"] == "document") excerpts.append(Documents::excerpt(store, pid, id.toString(), 0, 4000));
                input["document_excerpts"] = excerpts;
            }
            request = {{"run_id", runId}, {"request_id", requestId(runId, seq)}, {"seq", seq}, {"role", "main"},
                {"input", input}, {"tool_results", results}};
            if (sharedLocalRules) {
                const auto family = ModelSelection::state(project)["family"].toString();
                const auto stage = input["stage"].toString(family.isEmpty() ? "P0A" : "P1");
                request["local_rule_context"] = LocalDirectorTurn::sharedRules(store, stage, family);
            }
            if (seq == 0) {
                auto tools = toolDefinitions(workspaceDocuments)["tools"].toArray();
                if (job["director_orchestration"] != "harness-local-v1") {
                    // The hosted service validates the entire tool declaration, including its description.
                    const QMap<QString, QString> hostedDescriptions{
                        {"propose_video_submission", "视频提交前给当前真实目标生成一次简洁费用提案：内容、模型、数量、规格及可信目录预计费用。只准备和展示，不生成、不自报授权或价格；原生聊天中真实用户自然确认后，自动续原任务执行本批。已批准范围不重复问；新增目标、数量或费用上限变化需新提案。生图直接按用户目标执行，不走本确认"},
                        {"select_video_model", "记录制作的技术模型。默认mode=explicit_user保持真实用户明确选择/委托校验，需source_job_id与quote；提问/比较不冒充选择。新项目未由用户定模型时，总导演可mode=director_proposal依据当前真实原生用户任务，自主建议read_canvas中已配置的具体family+route，用于分析与设计，不必让用户先选技术字段；不冒称用户选择、不覆盖已有用户family/route约束，提议不是视频费用或QA授权。实际视频仍先展示精确批次费用提案获真人确认"},
                        {"resume_generation_job", "按已保存的原任务号恢复查询或下载。适用于结果待核对的已提交生成任务，复用原任务并保留结果，当前已排队、执行或完成的任务直接返回状态"}
                    };
                    for (qsizetype index = 0; index < tools.size(); ++index) {
                        auto tool = tools[index].toObject();
                        auto function = tool["function"].toObject();
                        const auto description = hostedDescriptions.constFind(function["name"].toString());
                        if (description == hostedDescriptions.cend()) continue;
                        function["description"] = *description;
                        tool["function"] = function;
                        tools[index] = tool;
                    }
                }
                if (sharedLocalRules) {
                    for (qsizetype index = tools.size(); index > 0; --index)
                        if (tools[index - 1].toObject()["function"].toObject()["name"] == "read_wan3_skill")
                            tools.removeAt(index - 1);
                }
                request["tools"] = tools;
            }
            job["protected_pending_request"] = request;
            job.remove("workspace_start_pending");
            job["protected_seq"] = seq;
            store.putJob(job);
        }
        progress(QString("导演正在处理 · 第 %1 轮").arg(seq + 1));
        if (runtime) {
            try { runtime->awaitTurn(); }
            catch (const ServiceFailure &failure) {
                auto diagnostic = failure.diagnostic;
                if (newRequest) diagnostic["not_dispatched_request"] = request["request_id"];
                throw ServiceFailure(QString::fromUtf8(failure.what()), failure.status, failure.uncertain, diagnostic);
            }
        }
        const auto savedReceipts = job["protected_native_receipts"].toObject();
        const auto savedResponse = savedReceipts["response"].toObject();
        const bool completedLocally = savedReceipts["request_id"] == request["request_id"] &&
            savedReceipts["request_hash"] == digest(request) &&
            savedResponse["status"] == "completed" && savedResponse["run_id"] == runId && savedResponse["seq"] == seq;
        const auto updateSummary = [&](const QString &value) {
            if ((cancel && cancel->load()) || !boundMainRequest(store, request, identity)) return;
            const auto text = Access::publicText(value).trimmed();
            if (text.isEmpty() || job["live_thinking_summary"].toString() == text) return;
            job["live_thinking_summary"] = text;
            store.putJob(job);
            QMetaObject::invokeMethod(this, [this, pid] { emit changed(pid); }, Qt::QueuedConnection);
        };
        LocalDirectorTurn::Wire localFixture;
        if (localDirector && Access::offlineTest() && protectedTransport_)
            localFixture = [&](const QUrl &url, const QByteArray &body) {
                auto input = decode(body);
                input["_fixture_endpoint"] = url.toString();
                return json(protectedTransport_(input));
            };
        const auto response = completedLocally ? savedResponse : localDirector ?
            LocalDirectorTurn::run(store, request, cancel, localFixture, updateSummary) :
            settledTurn(store, request, cancel, protectedTransport_, updateSummary, [&](const QString &message) {
            job["live_director_wait"] = message;
            progress(message);
        });
        job.remove("live_director_wait");
        job.remove("live_thinking_summary");
        sameIdentity(store, identity, owner);
        need(response["run_id"] == runId && response["seq"].toInt(-1) == seq, "导演服务回合不匹配，原请求已保留");
        recordReceipt(job, response, seq);
        store.putJob(job);
        if (response["status"] == "unknown" || response["status"] == "pending")
            throw ServiceFailure("导演回合结果待核对，请沿原会话恢复", 202, true);
        need(response["status"] == "completed", "导演服务暂时不可用，已保存的项目可以继续查看");
        ProtectedDirector::applyProof(job, response, store.get(pid), runId, "main");
        job["rules"] = response["rules"];
        auto calls = response["tool_calls"].toArray();
        const auto finish = response["finish_reason"].toString();
        need(calls.isEmpty() ? finish == "stop" || response["continue_required"].toBool() : finish == "tool_calls",
             "导演服务返回了未完整结束的工具回合");
        job["partial_text"] = Access::publicText(response["content"].toString());
        ProductionOverview::recordDirectorReply(job, seq, response["content"].toString());
        recordThinkingSummary(job, response, seq);
        results = {};
        auto localReceipts = job["protected_native_receipts"].toObject();
        if (localReceipts["request_id"] != request["request_id"])
            localReceipts = {{"request_id", request["request_id"]}, {"results", Object{}},
                {"project_revision", request["input"].toObject()["current_project"].toObject()["revision"]}};
        localReceipts["response"] = response;
        localReceipts["request_hash"] = digest(request);
        job["protected_native_receipts"] = localReceipts;
        store.putJob(job);
        stopped(cancel);
        if (runtime && !calls.isEmpty()) runtime->offerTools(calls);
        auto recorded = localReceipts["results"].toObject();
        for (const auto &entry : calls) {
            stopped(cancel);
            sameIdentity(store, identity, owner);
            const auto call = entry.toObject(), function = call["function"].toObject();
            const auto name = function["name"].toString();
            need(!call["id"].toString().isEmpty() && !name.isEmpty(), "导演工具回执缺少标识");
            Object out;
            Object arguments;
            const auto callId = call["id"].toString();
            if (runtime) {
                runtime->awaitTool(callId);
                stopped(cancel);
                sameIdentity(store, identity, owner);
            }
            const bool reusedReceipt = recorded.contains(callId);
            if (reusedReceipt) out = recorded[callId].toObject();
            else if (hasWaitingFollowup(store, job)) {
                out = {{"status", "deferred"}};
                actions.append(Object{{"tool", name}, {"status", "deferred"},
                    {"request_id", request["request_id"]}, {"tool_call_id", callId}, {"activity_turn", seq}});
            }
            else try {
                job["live_director_tool"] = name;
                store.putJob(job);
                QMetaObject::invokeMethod(this, [this, pid] { emit changed(pid); }, Qt::QueuedConnection);
                arguments = decode(function["arguments"].toString().toUtf8());
                const auto current = store.get(pid);
                if (current["revision"] != localReceipts["project_revision"] && name != "read_project") {
                    const auto original = store.getRevision(pid, localReceipts["project_revision"].toInt());
                    const auto sent = request.value("input").toObject().value("current_project").toObject();
                    const auto target = arguments.value("target_id").toString(arguments.value("shot_id").toString());
                    const auto promptBasis = sent["revision"] == localReceipts["project_revision"] ? sent : original;
                    if (!Store::canRebaseDirection(original, current) &&
                        (!isShotPromptTool(name) || !Store::canRebaseShotPrompt(promptBasis, current, target)))
                        throw ServiceFailure("项目在服务审查期间已更新，请先读取当前项目后继续", 409, false,
                            {{"code", "PROJECT_REVISION_MISMATCH"}, {"target_id", target},
                             {"request_revision", localReceipts["project_revision"]}, {"current_revision", current["revision"]}});
                    localReceipts["project_revision"] = current["revision"];
                }
                need(localDirector ? LocalDirectorTurn::availableTool(name) :
                     name != "read_wan3_skill" && (sharedLocalRules || name != "read_director_rules"),
                     "当前导演路径未提供此操作");
                if (name == WorkspacePermissions::saveTool || name == WorkspacePermissions::exportTool)
                    need(workspaceDocuments, "当前导演路径未启用工作区文档工具");
                if (name == "stage_direction" && !arguments.contains("revision"))
                    arguments["revision"] = localReceipts["project_revision"];
                if (QStringList{"stage_direction", "save_direction"}.contains(name) && arguments["revision"].isDouble() &&
                    arguments["revision"] != current["revision"] &&
                    Store::canRebaseDirection(store.getRevision(pid, arguments["revision"].toInt()), current))
                    arguments["revision"] = current["revision"];
                if (name == "plan_direction") {
                    const QString waiting = !arguments["plan_id"].toString().isEmpty() ? "正在读取已有导演提案"
                        : arguments["scope"] == "scene" ? "独立导演正在细化当前场次" : "独立导演正在设计全局声画";
                    job["live_director_wait"] = waiting;
                    progress(waiting);
                }
                if (name == WorkspacePermissions::exportTool) {
                    const auto plan = WorkspacePermissions::prepare(store, pid, arguments);
                    const auto previousApproval = job.value("workspace_approval").toObject();
                    const auto target = digest(Array{plan["folder_id"], plan["filename"].toString().toCaseFolded()});
                    const auto approvalId = digest(Array{digest(request), callId, plan});
                    if (job.value("workspace_denied_files").toArray().contains(target)) {
                        out = {{"status", "denied"}, {"message", "用户拒绝保存此副本，项目内文档仍可查看"}};
                    } else {
                        if (!plan["reused"].toBool() && plan["permission_required"].toBool() &&
                            (previousApproval["id"] != approvalId || previousApproval["state"] != "approved")) {
                            job["workspace_approval"] = Object{{"id", approvalId}, {"target", target}, {"state", "waiting"},
                                {"filename", plan["filename"]}, {"directory", plan["directory"]},
                                {"replaces", !plan["previous_sha256"].toString().isEmpty()}};
                            store.putJob(job);
                            throw ServiceFailure("等待确认文件操作", 202, true, {{"code", "WORKSPACE_APPROVAL_REQUIRED"}});
                        }
                        out = WorkspacePermissions::copy(store, pid, arguments, plan);
                    }
                    job.remove("workspace_approval");
                } else out = callTool(store, pid, name, arguments, job, cancel);
                if (QStringList{"save_direction", "commit_direction"}.contains(name) && out["revision"].isDouble()) {
                    // A local readback is free and deterministic; do not require another user/model turn.
                    const auto readback = callTool(store, pid, "read_project", {}, job, cancel);
                    const QJsonValue revision = readback.value("project").toObject().value("revision");
                    out["native_readback"] = Object{{"tool", "read_project"}, {"revision", revision},
                        {"matches_saved_revision", revision == out["revision"]}};
                }
                if (name == "plan_direction" && out["status"] == "pending" &&
                    out["plan_id"].isString() && out["server_run_id"].isString()) {
                    const QString message = "独立导演结果待核对。已保留原提案和费用记录，请从原任务查询。";
                    job["partial_text"] = message;
                    throw ServiceFailure(message, 202, true, {{"code", "DIRECTION_ORIGINAL_RESULT_PENDING"},
                        {"plan_id", out["plan_id"]}, {"design_run_id", out["server_run_id"]}, {"service_usage", out["service_usage"]}});
                }
                Object action{{"tool", name}, {"status", out["status"] == "denied" ? "denied" : "executed"},
                    {"request_id", request["request_id"]}, {"tool_call_id", callId}, {"activity_turn", seq}};
                if (isShotPromptTool(name) || name == "enqueue_generation") {
                    action["target_id"] = arguments.value("target_id").toString(arguments.value("shot_id").toString());
                    action["purpose"] = arguments.value("purpose");
                    if (!out.value("error").toString().isEmpty()) {
                        action["status"] = "failed";
                        action["error"] = out["error"];
                    }
                }
                if (QStringList{"save_direction", "commit_direction", "define_asset", "select_asset_version"}.contains(name) &&
                    out.value("revision").toInt() == current.value("revision").toInt() + 1) {
                    action["before_revision"] = current["revision"];
                    action["after_revision"] = out["revision"];
                }
                if (QStringList{"generation", "inspect", "export"}.contains(out["kind"].toString())) action["job_id"] = out["id"];
                if (name == "save_workspace_document" && out["status"] == "saved")
                    action["document_id"] = out["media_id"];
                actions.append(action);
                if (name == "enqueue_asset_batch") {
                    for (const auto &entry : out["jobs"].toArray()) {
                        const auto child = entry.toObject();
                        if (child["kind"] == "generation" && child["id"].isString())
                            actions.append(Object{{"tool", name}, {"status", "executed"}, {"job_id", child["id"]}, {"activity_turn", seq}});
                    }
                }
                for (const auto &entry : out["items"].toArray()) {
                    const auto item = entry.toObject();
                    if (name == "enqueue_canvas_batch") actions.append(Object{{"tool", name},
                        {"status", item["status"] == "rejected" ? "failed" : "executed"}, {"job_id", item["job_id"]},
                        {"node_id", item["node_id"]}, {"error", item["error"]}, {"activity_turn", seq}});
                }
            } catch (const std::exception &error) {
                const auto service = dynamic_cast<const ServiceFailure *>(&error);
                if (service && (service->diagnostic["code"] == "DIRECTION_ORIGINAL_RESULT_PENDING" ||
                                service->diagnostic["code"] == "WORKSPACE_APPROVAL_REQUIRED")) throw;
                if (name == WorkspacePermissions::exportTool) job.remove("workspace_approval");
                out = {{"error", Access::publicText(QString::fromUtf8(error.what()))}};
                if (const auto *missing=dynamic_cast<const DirectionContract::MissingAsset *>(&error)) {
                    out=missing->repair;
                    out["error"]=Access::publicText(QString::fromUtf8(error.what()));
                    out["revision"]=store.get(pid)["revision"];
                }
                if (service) {
                    out["service_diagnostic"] = service->diagnostic;
                    out["error_status"] = service->status;
                    for (const auto key : {"code", "error_status", "dispatch_state"})
                        if (service->diagnostic.contains(key)) out[key] = service->diagnostic[key];
                }
                Object action{{"tool", name}, {"status", "failed"}, {"error", out["error"]},
                    {"request_id", request["request_id"]}, {"tool_call_id", callId}, {"activity_turn", seq}};
                if (isShotPromptTool(name) || name == "enqueue_generation") {
                    action["target_id"] = arguments.value("target_id").toString(arguments.value("shot_id").toString());
                    action["purpose"] = arguments.value("purpose");
                }
                if (out.value("code") == "VIDEO_PREPARATION_REQUIRED") {
                    action["code"] = out.value("code");
                    action["target_id"] = service->diagnostic.value("target_id");
                }
                actions.append(action);
            }
            job.remove("live_director_tool");
            job.remove("live_director_wait");
            const bool budgetBlocked = toolBudgetBlocked(out);
            if (budgetBlocked) {
                Object action{{"tool", name}, {"status", "blocked"}, {"code", out["code"]},
                    {"error_status", 402}, {"dispatch_state", out["dispatch_state"]},
                    {"request_id", request["request_id"]}, {"tool_call_id", callId}, {"receipt", out}, {"activity_turn", seq}};
                int actionIndex = -1;
                for (int index = actions.size() - 1; index >= 0; --index)
                    if (actions[index].toObject()["request_id"] == request["request_id"] &&
                        actions[index].toObject()["tool_call_id"] == callId) { actionIndex = index; break; }
                if (actionIndex < 0) actions.append(action);
                else actions[actionIndex] = action;
            }
            recordNativeDirectionContract(job, name, out);
            results.append(Object{{"tool_call_id", call["id"]}, {"content", out}});
            recorded[callId] = out;
            if (name == "commit_direction" && out["revision"].isDouble()) job["direction_commit_repair_attempts"] = 0;
            localReceipts["results"] = recorded;
            const bool savedShotPrompt = isShotPromptTool(name) &&
                out.value("prompt_saved").toBool() && out.value("shot_id").isString();
            if (out["revision"].isDouble() && (savedShotPrompt ||
                QStringList{"update_project_settings", "select_script_source", "import_director_plan", "save_direction", "commit_direction",
                    "define_asset", "select_asset_version", "select_storyboard", "select_video_model"}.contains(name)))
                localReceipts["project_revision"] = out["revision"];
            if (name == "inspect_image" && out["revision"].isDouble() && out["project_base_revision"].isDouble() &&
                Store::canRebaseDirection(store.getRevision(pid, localReceipts["project_revision"].toInt()),
                                         store.getRevision(pid, out["revision"].toInt())))
                localReceipts["project_revision"] = out["revision"];
            job["protected_native_receipts"] = localReceipts;
            job["actions"] = actions;
            job["protected_tool_results"] = results;
            store.putJob(job);
            if (runtime) {
                runtime->completeTool(out);
                acknowledgedTools.insert(request["request_id"].toString() + '/' + callId);
            }
            QMetaObject::invokeMethod(this, [this, pid] { emit changed(pid); }, Qt::QueuedConnection);
            if (budgetBlocked && reusedReceipt && resumedBudgetPause.value("request_id") == request.value("request_id") &&
                resumedBudgetPause.value("tool_call_id") == callId) {
                // Only the exact historical project-cap refusal proved not dispatched may
                // deactivate its synthetic pause. Preserve all evidence; never resubmit here.
                job["legacy_project_limit_pause"] = resumedBudgetPause;
                job.remove("budget_pause");
                store.putJob(job);
            }
            // A retired project cap is not a new user-approval boundary. Keep its real
            // error tool_result and let Main proceed, without a budget setter/resume loop.
            // Unknown dispatch and genuine balance/permission errors retain their normal paths.
        }
        job.remove("protected_pending_request");
        job.remove("protected_native_receipts");
        job["protected_seq"] = ++seq;
        job["protected_tool_results"] = results;
        // Keep the settled receipt recoverable until the final response or the next
        // work checkpoint is saved together with its new sequence number.
        if (!calls.isEmpty() || response["continue_required"].toBool()) store.putJob(job);
        if (hasWaitingFollowup(store, job))
            return finishRuntime(handoff(actions, store.get(pid).value("revision")));
        if (calls.isEmpty() && !response["continue_required"].toBool()) {
            need(!response["content"].toString().isEmpty(), "导演服务没有返回可用回复");
            const auto commitFailure = ProtectedDirector::pendingCommitFailure(actions);
            if (!commitFailure.isEmpty()) {
                const auto attempts = job["direction_commit_repair_attempts"].toInt();
                job["direction_commit_repair_attempts"] = attempts + 1;
                job["partial_text"] = "暂存稿尚未提交成功，原草稿和正式项目已保留。";
                store.putJob(job);
                need(attempts < 2, "暂存稿提交尚未成功，自动恢复已停止，原草稿和正式项目保留 · " + commitFailure["error"].toString());
                progress("提交尚未成功 · 正按原生回执恢复草稿");
                continue;
            }
            if (ProtectedDirector::continueDirectionStage(store, job)) { progress("草稿尚未完成 · 沿当前活动草稿继续"); continue; }
            const auto preparation = videoPreparationIssue(actions);
            if (!preparation.isEmpty() && !job.value("video_preparation_continued").toBool()) {
                job["video_preparation_continued"] = true;
                store.putJob(job);
                progress("导演正在补齐视频提交前的制作条件");
                continue;
            }
            const auto contractGuard = nativeDirectionContractGuard(job);
            if (!contractGuard.isEmpty()) {
                auto basis = contractGuard;
                basis.remove("revision"); // Re-saving the same defects is not progress.
                const auto token = digest(basis);
                const auto previous = job.value("native_contract_completion").toObject();
                const int attempts = previous["progress_token"] == token ? previous["attempts"].toInt() : 0;
                const int total = previous["total"].toInt();
                job["native_contract_completion"] = Object{{"progress_token", token}, {"attempts", attempts + 1}, {"total", total + 1}};
                job["partial_text"] = "导演内容已保留，原生字段修复或正式版本读回尚未完成。";
                job["result"] = Object{{"summary", job["partial_text"]}, {"completion_state", "partial"},
                    {"native_contract_guard", contractGuard}, {"actions", actions}};
                store.putJob(job);
                need(attempts < 2 && total < 8, "原生字段修复或读回尚未完成，已保留具体缺项与原项目；自动续行达到有界上限");
                progress("按原生契约补齐并读回 · 无需重复授权技术修复");
                continue;
            }
            auto summary = job["partial_text"].toString();
            const bool workScope = !job.value("asset_work_scope").toObject().isEmpty();
            if (workScope) {
                job["protected_pending_request"] = request;
                job["protected_seq"] = seq - 1;
                store.putJob(job);
            }
            if (ProtectedDirector::continueAssetSelection(store, job, summary, cancel)) {
                if (workScope) { job.remove("protected_pending_request"); job["protected_seq"] = seq; store.putJob(job); }
                progress("核对原任务范围 · 完成资产采用与读回"); continue;
            }
            if (workScope) { job.remove("protected_pending_request"); job["protected_seq"] = seq; store.putJob(job); }
            if (job["asset_selection_completion"].toObject().value("partial_final").toBool()) {
                auto partial = job["result"].toObject();
                partial["revision"] = store.get(pid).value("revision");
                return finishRuntime(partial);
            }
            job["partial_text"] = summary;
            auto delivery = deliveryExportState(store, job);
            if (!delivery.isEmpty()) {
                job["delivery_completion"] = delivery;
                const auto waitIds = delivery.value("wait_job_ids").toArray();
                if (!waitIds.isEmpty()) {
                    stopped(cancel);
                    job["direction_stage_wait_jobs"] = waitIds;
                    store.putJob(job);
                    // Allow an in-flight local receipt to land. The scheduler reconciles
                    // later receipts by original job ID after this turn returns.
                    constexpr int receiptGraceMs = 100;
                    if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
                        QEventLoop events;
                        QTimer::singleShot(receiptGraceMs, &events, &QEventLoop::quit);
                        events.exec();
                    } else {
                        QThread::msleep(receiptGraceMs);
                    }
                    stopped(cancel);
                    delivery = deliveryExportState(store, job);
                    job["delivery_completion"] = delivery;
                }
                if (delivery.value("status") == "draft_exported") {
                    store.putJob(job);
                    return finishRuntime({{"summary", "本轮审看版已真实导出；艺术采用、听检及最终QA未因此签认。"},
                        {"model_summary", summary}, {"completion_state", "draft_exported"},
                        {"completion_scope", "review_export_only"}, {"artistic_acceptance", "unverified"},
                        {"delivery_completion", delivery}, {"actions", actions}, {"revision", store.get(pid).value("revision")}});
                }
                auto basis = delivery; basis.remove("export_job_id"); basis.remove("wait_job_ids");
                const auto token = digest(basis);
                const auto previous = job.value("delivery_continuation").toObject();
                const int attempts = previous.value("progress_token") == token ? previous.value("attempts").toInt() : 0;
                const int total = previous.value("total").toInt();
                const bool noNewTools = total > 0 && previous.value("action_count").toInt() == actions.size();
                job["delivery_continuation"] = Object{{"progress_token", token}, {"attempts", attempts + 1},
                    {"total", total + 1}, {"action_count", actions.size()}};
                const QString retained = "已保留本轮成果，但尚未取得匹配当前项目的真实审看版导出文件。";
                job["partial_text"] = retained;
                job["result"] = Object{{"summary", retained}, {"model_summary", summary}, {"completion_state", "partial"},
                    {"delivery_completion", delivery}, {"actions", actions}, {"revision", store.get(pid).value("revision")}};
                store.putJob(job);
                if (attempts >= 2 || total >= 8 || noNewTools || !delivery.value("wait_job_ids").toArray().isEmpty())
                    return finishRuntime(job.value("result").toObject());
                progress("审看版尚未导出 · 按真实缺口继续已授权步骤");
                continue;
            }
            auto videoWork = unfinishedVideoWork(store, job, response.value("content").toString());
            if (!videoWork.isEmpty()) {
                const auto checkpoint = videoWork.take("progress_token");
                auto checked = job.value("video_progress_rechecks").toArray();
                if (!checked.contains(checkpoint)) {
                    checked.append(checkpoint);
                    job["video_progress_rechecks"] = checked;
                    videoWork["next_seq"] = seq;
                    job["video_progress_recheck"] = videoWork;
                    store.putJob(job);
                    progress("正在沿原任务核对镜头保存与排产进度");
                    continue;
                }
            }
            job.remove("video_progress_recheck");
            // 资产制作完成以真实建档和排产回执为准。
            auto task = job["production_task"].toObject();
            const auto taskState = ProductionTask::state(store, job);
            if (task["kind"] == "asset" && !taskState.isEmpty() && !taskState["complete"].toBool() && !task["paused"].toBool()) {
                const auto attempts = task["continuations"].toInt();
                const bool awaitingOriginal = taskState["remaining_count"] == 0 && !taskState["recovery_job_ids"].toArray().isEmpty();
                job["partial_text"] = taskState["line"].toString() + "\n\n" + summary;
                if (!awaitingOriginal && attempts < 2) {
                    task["continuations"] = attempts + 1;
                    job["production_task"] = task;
                    store.putJob(job);
                    progress("尚未取得制作回执 · 已交回原任务继续");
                    continue;
                }
                job["partial_text"] = awaitingOriginal ? taskState["line"] :
                    QJsonValue(taskState["line"].toString() + "\n\n本轮没有取得完整生成任务回执，可在制作队列核对。\n\n" + summary);
            }
            job["partial_text"] = job["partial_text"].toString();
            auto completion = ProtectedDirector::assetCompletionResult(store, job, {{"summary", job["partial_text"]},
                {"actions", actions}, {"revision", store.get(pid)["revision"]}});
            if (!videoWork.isEmpty()) completion["video_work_remaining"] = videoWork;
            if (!taskState.isEmpty()) {
                completion["production_task"] = taskState;
                completion["completion_state"] = taskState["complete"].toBool() ? "submitted" : "incomplete";
                if (task["kind"] == "design") {
                    const auto receipt = job.value("native_direction_contract").toObject();
                    const bool savedAndRead = QStringList{"save_direction", "commit_direction"}.contains(receipt.value("source_tool").toString()) &&
                        receipt.value("revision").isDouble() && receipt.value("revision").toInt() > 0 &&
                        receipt.contains("readback_required") && !receipt.value("readback_required").toBool();
                    if (savedAndRead) {
                        const auto text = job.value("payload").toObject().value("text").toString();
                        const bool draftOnly = QRegularExpression("(?:只|仅|先|保存|暂存)[^。！？\\n]{0,12}(?:提案|草稿|部分|首批|第一批)").match(text).hasMatch();
                        completion["completion_state"] = draftOnly ? "saved_draft" :
                            nonemptyContractIssues(receipt.value("native_contract_issues")) ? "partial" : "design_saved";
                        // This is persistence evidence, never a film, media or independent-review verdict.
                        completion["completion_scope"] = "design_persistence_only";
                        completion["native_direction_contract"] = receipt;
                    }
                }
            }
            return finishRuntime(completion);
        }
    }
}

