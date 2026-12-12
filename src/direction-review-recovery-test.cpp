#include "direction-review.h"
#include "model-selection.h"
#include "access.h"

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
QString sha(const QByteArray &value) { return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex()); }
Object verdict(const Object &design) {
    Array checks;
    for (const auto &key : DirectionReview::requirements(design).keys()) checks.append(Object{{"check_id", key},
        {"status", "passed"}, {"observed", "对应镜号的连续交接与当前冻结状态"}, {"evidence", "原始分项实际依据 · " + key}, {"repair", ""}});
    return {{"type", "direction_review"}, {"checks", checks}};
}
Object seal(Object envelope, const Object &request, const Object &response) {
    const auto bytes = json(response), input = json(request["input"]);
    envelope["request"] = request; envelope["response"] = response; envelope["input_hash"] = digest(request);
    envelope["raw_response"] = QString::fromUtf8(bytes); envelope["raw_response_sha256"] = sha(bytes);
    envelope["raw_input_json"] = QString::fromUtf8(input); envelope["raw_input_sha256"] = sha(input);
    return envelope;
}
}

Array directionRecoveryTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    QTemporaryDir directory; Store store(directory.path());
    auto project = store.create("原计量设计回执离线恢复"); const auto pid = project["id"].toString();
    project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
    Array shots;
    for (int i = 1; i <= 9; ++i) shots.append(Object{{"id", QString("S%1").arg(i)}, {"duration", 15. / 9},
        {"intent", "核对物体交接"}, {"camera", "同侧中景"}, {"action", "手仍在当前动作阶段"}, {"sound", "连续环境声"},
        {"continuity", "支撑与接触状态连续"}, {"geometry_prompt", "当前入点冻结姿态"}, {"asset_ids", Array{}}});
    project = store.save(pid, project["revision"].toInt(), {{"shots", shots}}, "原设计");
    const auto design = DirectionReview::input(project, {}); const auto basis = digest(design);
    const QString run = "direction-paid-offline", owner = "original-owner";
    store.setSetting("canvas-session", {{"account_id", owner}, {"identity_epoch", "fixture"}});
    store.setSetting("protected-review-identity-" + run, {{"account_id", owner}, {"identity_epoch", "fixture"}});
    const Object request{{"run_id", run}, {"request_id", run + "-0"}, {"seq", 0}, {"role", "direction_review"},
        {"input", Object{{"current_project", Object{{"id", pid}}}, {"design", design},
            {"required_checks", DirectionReview::requirements(design)}, {"part", 1}, {"parts", 1}}}, {"tool_results", Array{}}};
    const Object usage{{"prompt_tokens", 34917}, {"completion_tokens", 4785}};
    const Object billing{{"schema", "desktop-api-cost/1"}, {"ledger_ref", "original-ledger"}, {"currency", "CNY"},
        {"usage_cost_micros", 54057}, {"actual_charge_micros", QJsonValue()}};
    const Object response{{"run_id", run}, {"seq", 0}, {"status", "completed"}, {"finish_reason", "stop"},
        {"continue_required", false}, {"tool_calls", Array{}}, {"content", QString::fromUtf8(json(verdict(design)))}, {"usage", usage}, {"billing", billing}};
    auto old = DirectionReview::verdict(design, {}); old["id"] = "old-parser"; old["kind"] = "direction";
    old["observation_protocol"] = "direction-review/legacy";
    old["service_usage"] = Array{Object{{"run_id", run}, {"seq", 0}, {"role", "direction_review"}, {"usage", usage}, {"billing", billing}}};
    project = store.save(pid, project["revision"].toInt(), {{"reviews", Array{old}}}, "旧解析失败");
    old = project["reviews"].toArray().first().toObject();
    const auto envelope = seal({{"schema", "stored-direction-review-recovery/1"}, {"owner_scope", owner},
        {"run_id", run}, {"request_id", run + "-0"}, {"seq", 0}}, request, response);
    const auto file = directory.path() + "/receipt.dpapi";
    auto save = [&](const Object &value) { writeBytes(file, Access::protect(json(value))); };
    save(envelope);
    test("已计量25项缺摘要原回执离线重解保留全部分项且预览零写入", [&] {
        const auto before = store.get(pid); const auto result = DirectionReview::recoverStored(store, pid, file);
        need(result["status"] == "stale" && result["recorded_status"] == "passed" &&
            !result["current_observation_protocol_matches"].toBool() && result["checks"].toArray().size() == 25 && result["current_design_matches"].toBool() &&
            result["service_usage"].toArray() == old["service_usage"].toArray() && store.get(pid) == before && store.jobs(pid).isEmpty(),
            "离线预览丢失原检查或写入任务/项目");
        need(!result["evidence"].toString().isEmpty() && readBytes(file).startsWith("FBWX-DPAPI-1\n"), "原证据摘要或加密来源缺失");
    });
    test("离线缺摘要失败与未知分项原样保留且缺一项不会通过", [&] {
        auto value = verdict(design); auto entries = value["checks"].toArray(); auto failed = entries[0].toObject();
        failed["status"] = "failed"; failed["repair"] = "修正冻结相位"; entries[0] = failed;
        auto pending = entries[1].toObject(); pending["status"] = "unverified"; entries[1] = pending; value["checks"] = entries;
        auto changed = response; changed["content"] = QString::fromUtf8(json(value)); save(seal(envelope, request, changed));
        const auto result = DirectionReview::recoverStored(store, pid, file);
        need(result["status"] == "failed" && result["checks"].toArray().first().toObject() == failed &&
            result["checks"].toArray()[1].toObject()["status"] == "unverified", "缺摘要改写真实返修结论");
        value = verdict(design); entries = value["checks"].toArray(); entries.removeLast(); value["checks"] = entries;
        changed["content"] = QString::fromUtf8(json(value)); save(seal(envelope, request, changed));
        need(DirectionReview::recoverStored(store, pid, file)["status"] == "unverified", "24项被当完整25项");
        save(envelope);
    });
    test("原设计回执拒绝SHA账号计量来源与新用户范围错配", [&] {
        auto denied = [&](const Object &value) {
            save(value); const auto before = store.get(pid); bool rejected = false;
            try { DirectionReview::recoverStored(store, pid, file, true); } catch (const Failure &) { rejected = true; }
            need(rejected && store.get(pid) == before, "来源不匹配仍被离线采纳");
        };
        auto changed = envelope; changed["raw_response_sha256"] = QString(64, '0'); denied(changed);
        changed = envelope; changed["input_hash"] = QString(64, '0'); denied(changed);
        changed = envelope; changed["owner_scope"] = "other-owner"; denied(changed);
        auto anotherResponse = response; auto anotherBill = billing; anotherBill["ledger_ref"] = "another-ledger";
        anotherResponse["billing"] = anotherBill; denied(seal(envelope, request, anotherResponse));
        auto anotherRequest = request; auto input = request["input"].toObject(), modified = design;
        modified["trusted_review_brief"] = Object{{"job_id", "invented"}, {"text", "新要求"}};
        input["design"] = modified; anotherRequest["input"] = input; denied(seal(envelope, anotherRequest, response));
        save(envelope);
    });
    test("设计变化后离线恢复只归档原范围并标stale且幂等不重复计量", [&] {
        auto current = store.get(pid); auto updated = current["shots"].toArray(); auto shot = updated[0].toObject();
        shot["action"] = "当前用户已改变动作"; updated[0] = shot;
        current = store.save(pid, current["revision"].toInt(), {{"shots", updated}}, "当前新设计");
        const auto result = DirectionReview::recoverStored(store, pid, file, true);
        need(result["status"] == "stale" && result["recorded_status"] == "passed" && !result["current_design_matches"].toBool() &&
            result["design_basis"] == basis && DirectionReview::state(store.get(pid), {})["status"] == "stale", "旧回执冒充当前设计已通过");
        const auto before = store.get(pid); const auto reused = DirectionReview::recoverStored(store, pid, file, true);
        need(reused["reused"].toBool() && store.get(pid) == before && store.jobs(pid).isEmpty() &&
            before["reviews"].toArray().last().toObject()["service_usage"].toArray().size() == 1 &&
            before["reviews"].toArray().first().toObject() == old, "重复恢复改写原记录或重复计量");
    });
    test("真实父任务范围的离线恢复保留contextSHA与DPAPI原件且重复恢复幂等", [&] {
        const auto current = store.get(pid); const auto original = DirectionReview::input(current, {});
        const auto parent = store.enqueue(pid, "agent", {{"text", "本轮冻结图核实际入点"}});
        const Object brief{{"job_id", parent["id"]}, {"text", parent["payload"].toObject()["text"]}};
        const QString nextRun = "direction-with-brief", protocol = "direction-review/2";
        auto scoped = original; scoped["trusted_review_brief"] = brief;
        const auto context = digest(Object{{"design", original}, {"trusted_review_brief", brief}, {"observation_protocol", protocol}});
        auto nextRequest = request; nextRequest["run_id"] = nextRun; nextRequest["request_id"] = nextRun + "-0";
        auto input = nextRequest["input"].toObject(); input["design"] = scoped; input["required_checks"] = DirectionReview::requirements(original); nextRequest["input"] = input;
        auto nextResponse = response; nextResponse["run_id"] = nextRun; nextResponse["content"] = QString::fromUtf8(json(verdict(original)));
        auto nextBilling = billing; nextBilling["ledger_ref"] = "brief-ledger"; nextResponse["billing"] = nextBilling;
        auto pending = DirectionReview::verdict(original, {}); pending["id"] = "with-brief-parser"; pending["kind"] = "direction";
        pending["trusted_review_brief"] = brief; pending["observation_protocol"] = protocol; pending["review_context_basis"] = context;
        pending["service_usage"] = Array{Object{{"run_id", nextRun}, {"seq", 0}, {"role", "direction_review"}, {"usage", usage}, {"billing", nextBilling}}};
        auto reviews = current["reviews"].toArray(); reviews.append(pending);
        store.save(pid, current["revision"].toInt(), {{"reviews", reviews}}, "原带用户范围审查");
        store.setSetting("protected-review-identity-" + nextRun, {{"account_id", owner}, {"identity_epoch", "fixture"}});
        auto nextEnvelope = envelope; nextEnvelope["run_id"] = nextRun; nextEnvelope["request_id"] = nextRun + "-0";
        save(seal(nextEnvelope, nextRequest, nextResponse));
        const auto restored = DirectionReview::recoverStored(store, pid, file, true);
        need(restored["status"] == "stale" && restored["recorded_status"] == "passed" &&
            restored["observation_protocol"] == protocol && !restored["current_observation_protocol_matches"].toBool() &&
            restored["review_context_basis"] == context && restored["trusted_review_brief"].toObject() == brief,
             "恢复丢失真实用户范围或contextSHA");
        const auto before = store.get(pid); const auto reused = DirectionReview::recoverStored(store, pid, file, true);
        const auto source = store.setting(restored["source_receipts"].toArray().first().toObject()["key"].toString());
        need(reused["reused"].toBool() && store.get(pid) == before && source["request"].toObject() == nextRequest &&
            source["raw_response_sha256"] == sha(json(nextResponse)), "带用户范围重复恢复未幂等或未保留加密原回执");
    });
    return checks;
}
