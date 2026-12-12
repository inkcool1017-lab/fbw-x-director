#include "harness-director-turn.h"
#include "access.h"

#include <QUuid>

namespace {
void need(bool condition, const QString &message) { if (!condition) throw Failure(message); }
}

Object runHarnessDirectorTurn(Store &store, HarnessSdk &sdk, const Object &request, const Cancel &cancel) {
    // Only an authenticated first-party response may supply production rule or billing proof.
    need(Access::offlineTest(), "Harness 受保护服务适配尚未启用");
    const auto runId = request["run_id"].toString();
    const auto id = request["request_id"].toString();
    const auto account = store.setting("canvas-session")["account_id"].toString();
    const auto job = store.job(runId);
    const auto project = job["project"].toString();
    need(!id.isEmpty() && !account.isEmpty() && !project.isEmpty() && job["kind"] == "agent" &&
         job["protected_account_id"] == account && request["role"] == "main" &&
         request["input"].toObject()["current_project"].toObject()["id"] == project,
         "Harness 回合与当前项目或账号不匹配");
    auto wire = request;
    wire.remove("_http_method");
    wire.remove("_http_path");
    need(job["protected_pending_request"] == wire, "Harness 回合与原始导演请求不匹配");

    const QString sessionKey = "harness-director-session/" + runId;
    auto session = store.setting(sessionKey);
    if (session.isEmpty() && !request.contains("_http_method")) {
        const Object binding{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"project", project}, {"account", account}};
        store.compareSetSetting(sessionKey, {}, binding);
        session = store.setting(sessionKey);
    }
    need(!session["id"].toString().isEmpty() && session["project"] == project && session["account"] == account,
         "导演任务缺少可核对的 Harness 原会话");

    const auto sessionId = session["id"].toString();
    const auto key = "harness-director-receipt/" + id;
    auto receipt = store.setting(key);
    const Object basis{{"run_id", runId}, {"request_id", id}, {"session_id", sessionId}, {"account", account},
        {"project", project}, {"request_hash", digest(wire)}};
    if (!receipt.isEmpty()) {
        need(receipt["basis"] == basis, "Harness 原回执与当前请求不匹配");
        const auto response = receipt["response"].toObject();
        if (!response.isEmpty()) return response;
        throw ServiceFailure("Harness 原回合结果待核对，已保留原会话和消息编号", 202, true);
    }
    if (request.contains("_http_method")) throw ServiceFailure("Harness 原回合尚无可核对回执", 404, true);
    if (cancel && cancel->load()) throw Failure("已停止导演任务");
    receipt = {{"basis", basis}, {"state", "dispatching"}};
    if (!store.compareSetSetting(key, {}, receipt)) throw ServiceFailure("Harness 原回合已存在，请核对原回执", 202, true);

    try {
        const auto turn = sdk.run(sessionId, QString::fromUtf8(json(wire)), [&](const QString &messageId) {
            auto next = receipt;
            next["state"] = "acknowledged";
            next["message_id"] = messageId;
            need(store.compareSetSetting(key, receipt, next), "Harness 原回执已变化");
            receipt = next;
        }, {}, [&] { return cancel && cancel->load(); });
        const auto response = QJsonDocument::fromJson(turn["text"].toString().toUtf8()).object();
        need(response["run_id"] == runId && response["request_id"] == id && response["seq"] == request["seq"] &&
             response["status"] == "completed" && response["tool_calls"].isArray(), "Harness 回执格式或身份不匹配");
        auto next = receipt;
        next["state"] = "completed";
        next["response"] = response;
        need(store.compareSetSetting(key, receipt, next), "Harness 完成回执已变化");
        return response;
    } catch (const std::exception &error) {
        throw ServiceFailure("Harness 回合已登记，结果待核对，请沿原请求恢复", 202, true,
            {{"harness_diagnostic", Access::publicText(QString::fromUtf8(error.what())).left(200)}});
    }
}
