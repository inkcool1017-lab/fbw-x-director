#include "window.h"
#include "frame.h"
#include "support-report.h"
#include "billing.h"
#include "project-budget.h"
#include "canvas-providers.h"
#include "documents.h"
#include "image-production.h"
#include "license.h"
#include "local-provider.h"
#include "engine-discovery.h"
#include "onboarding-wizard.h"
#include "workflow-engine.h"
#include "pack-registry.h"
#include "production-quality.h"
#include "team-bundle.h"
#include "usage-analytics.h"
#include "memory-bank.h"
#include "mcp-bridge.h"
#include "local-media-adapter.h"
#include "local-production-grant.h"
#include "direction-review.h"
#include "direction-trial.h"
#include "video-submission.h"
#include "production-input-review.h"
#include "image-inspection.h"
#include "audio-inspection.h"
#include "native-audio-transcription.h"
#include "model-selection.h"
#include "native-protected-director.h"
#include "harness-director-runtime.h"
#include "native-protected-media.h"
#include "asset-inspection.h"
#include "production-run.h"
#include "production-overview.h"
#include "film-review.h"
#include "direction-design.h"
#include "edit-plan.h"
#include <QtGui/QImage>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <windows.h>

namespace {
void require(bool condition, const QString &message) {
    if (!condition)
        throw Failure(message);
}
QString id(const Object &o) { return o["id"].toString(); }
Object patch(Store &store, const Object &p, const Object &change) {
    auto project = p;
    auto changes = change;
    if (changes.contains("bible")) {
        auto bible = changes["bible"].toObject();
        bible["video_model_selection"] = project["bible"].toObject()["video_model_selection"];
        changes["bible"] = bible;
    }
    return store.save(id(project), project["revision"].toInt(), changes, "native self-test");
}
Object selectedFixture(Store &store, Object project, const QString &family = "wan3") {
    return ModelSelection::choose(store, id(project), project["revision"].toInt(), family, {}, {{"actor", "user_interface"}});
}
} // namespace
int runSelfTests(const QString &appRoot, const QString &skillRoot, const QString &report) {
    QTemporaryDir temp;
    require(temp.isValid(), "无法建立自测临时目录");
    Store store(temp.path() + "/production");
    store.setStoryboardImagesPaused(false, "已有图文流程兼容回归显式启用");
    Array checks;
    int failures = 0;
    auto test = [&](const QString &name, const std::function<void()> &fn) {
        writeBytes(report, json(Object{{"running", name}, {"checks", checks}}, true));
        try {
            fn();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &e) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(e.what())}});
            ++failures;
        }
    };
    auto rejected = [&](const std::function<void()> &fn) {
        bool failed = false;
        try {
            fn();
        } catch (const Failure &) {
            failed = true;
        }
        require(failed, "错误输入未被拒绝");
    };
    test("后台保存制作回执时可并行读项目库", [&] {
        QTemporaryDir directory;
        Store writer(directory.path());
        writer.setSetting("receipt", {{"status", "running"}});
        const QString readerName = uid("read-receipts");
        {
            Store reader(directory.path(), readerName);
            QSqlQuery query(QSqlDatabase::database(readerName, false));
            require(query.exec("PRAGMA journal_mode") && query.next() && query.value(0) == "wal", "本机项目库未使用并发日志");
            query.finish();
            require(query.exec("SELECT body FROM settings") && query.next(), "无法建立并发读取");
            writer.setSetting("receipt", {{"status", "completed"}});
            query.finish();
            require(reader.setting("receipt")["status"] == "completed", "进行中的读取挡住了媒体回执提交");
        }
    });
    test("已受理媒体本地回执中断后自动沿原编号恢复并尊重停止操作", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        const auto project = data.create("付款后接回原片")["id"].toString();
        data.setSetting("canvas-session", {{"account_id", "media-owner"}, {"identity_epoch", "media-session"}});
        const auto record = [&](const QString &owner, bool stopped) {
            const auto request = QUuid::createUuid().toString(QUuid::Id128);
            auto job = data.enqueue(project, "generation", {{"protected_media", Object{
                {"request_id", request}, {"account_id", owner}, {"identity_epoch", "media-session"}}}});
            job["status"] = "unknown";
            job["external_id"] = request;
            job["started"] = 100;
            job["protected_media_attempted"] = true;
            job["protected_media_request"] = Object{{"request_id", request}, {"project_id", project}};
            job["protected_media_receipt"] = Object{{"request_id", request}, {"status", "running"}};
            data.putJob(job);
            if (stopped) data.setSetting("explicit-stop/" + job["id"].toString(), {{"source", "user"}, {"started", job["started"]}});
            return job;
        };
        const auto active = record("media-owner", false);
        const auto stopped = record("media-owner", true);
        const auto other = record("other-owner", false);
        data.recoverJobs();
        const auto state = [&](const Object &job) { return data.job(job["id"].toString()); };
        require(state(active)["status"] == "queued" && state(active)["external_id"] == active["external_id"] &&
            state(stopped)["status"] == "unknown" && state(other)["status"] == "unknown" && data.jobs(project).size() == 3,
            "接回原单时覆盖了用户停止、账号身份或请求编号");
    });
    test("再次退出后自动核对同一导演请求并保留人工决定", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        const auto project = data.create("重复重启测试")["id"].toString();
        data.setSetting("canvas-session", {{"account_id", "director-owner"}, {"identity_epoch", "director-session"}});
        const auto record = [&](bool stopped, bool awaitingPermission) {
            auto job = data.enqueue(project, "agent", {});
            job["status"] = "unknown";
            job["started"] = 100;
            job["stop_source"] = "client_exit";
            job["protected_account_id"] = "director-owner";
            job["protected_pending_request"] = Object{{"role", "main"}, {"run_id", job["id"]},
                {"request_id", job["id"].toString() + "-18"}};
            job["receipt_check"] = Object{{"status", "unverified"}};
            if (awaitingPermission) job["workspace_approval"] = Object{{"state", "waiting"}};
            data.putJob(job);
            if (stopped) data.setSetting("explicit-stop/" + job["id"].toString(), {{"source", "user"}, {"started", job["started"]}});
            return job;
        };
        const auto interrupted = record(false, false);
        const auto stopped = record(true, false);
        const auto awaitingPermission = record(false, true);
        data.recoverJobs();
        const auto updated = data.job(interrupted["id"].toString());
        require(updated["status"] == "queued" && updated["continue_after_receipt_lookup"] == true &&
            updated["protected_pending_request"] == interrupted["protected_pending_request"] &&
            data.job(stopped["id"].toString())["status"] == "unknown" &&
            data.job(awaitingPermission["id"].toString())["status"] == "unknown",
            "退出恢复丢失了原请求、用户停止或文件权限决定");
    });
    test("导演忙时收下补充与成果引用，旧回合在派发前交接，重启后保留原输入", [&] {
        QTemporaryDir directory;
        Store archive(directory.path());
        auto project = selectedFixture(archive, archive.create("聊天补充隔离"));
        project = patch(archive, project, {{"shots", Array{Object{{"id", "S1"}, {"title", "第二镜"}, {"duration", 2}}}}});
        archive.setSetting("canvas-session", {{"account_id", "followup-owner"}, {"identity_epoch", "followup-session"}});
        const auto projectId = id(project);
        Engine engine(directory.path(), appRoot, skillRoot); engine.timer_.stop();
        auto first = engine.startAgent(projectId, "先整理这段", "导测试", {});
        first["status"] = "running"; archive.putJob(first);
        const Object reference{{"kind", "shots"}, {"id", "S1"}, {"title", "第二镜"}};
        auto next = engine.startAgent(projectId, "改近景，其他照旧", "导测试", {}, {}, true, reference);
        require(next["status"] == "queued" && next["payload"].toObject()["followup_to"] == first["id"] &&
            next["payload"].toObject()["director_reference"] == reference && Engine::hasWaitingFollowup(archive, first),
            "补充意见或当前成果引用未保存");
#if !FBWX_DEVELOPER_BUILD
        bool sent = false;
        engine.protectedTransport_ = [&](const Object &) { sent = true; return Object{}; };
        const auto handoff = engine.runProtectedAgent(archive, first, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        require(!sent && handoff["completion_state"] == "continued_with_user_input" && handoff["summary"].toString().isEmpty(),
            "无模型答复的交接生成了回复或额外调用");
#endif
        Store reopened(directory.path());
        require(reopened.job(id(next))["payload"] == next["payload"], "重开后补充消息丢失");
        engine.cancel(id(next));
        require(reopened.job(id(next))["status"] == "cancelled" && !Engine::hasWaitingFollowup(reopened, first), "撤回补充仍中断了原任务");
    });
#if !FBWX_DEVELOPER_BUILD
    test("模型请求已派发时收到补充，保存原答复并顺延旧工具，不重复模型请求", [&] {
        QTemporaryDir directory;
        Store archive(directory.path());
        const auto projectId = id(selectedFixture(archive, archive.create("在途导演交接")));
        archive.setSetting("canvas-session", {{"account_id", "handoff-owner"}, {"identity_epoch", "handoff-session"}});
        Engine engine(archive.root(), appRoot, skillRoot); engine.timer_.stop();
        const bool harness = HarnessDirectorRuntime::available(appRoot);
        auto previous = engine.startAgent(projectId, "先登记一个旧道具", "Sonnet 5.5", {}, harness ? "harness-v1" : "");
        previous["status"] = "running"; archive.putJob(previous);
        int requests = 0;
        Object followup;
        engine.protectedTransport_ = [&](const Object &request) {
            ++requests;
            followup = engine.startAgent(projectId, "沿用刚才的设定，先把道具改成雨伞", "Sonnet 5.5", {},
                harness ? "harness-v1" : "", true);
            const auto arguments = QString::fromUtf8(json(Object{{"asset_id", "old-prop"}, {"title", "旧道具"},
                {"kind", "prop"}, {"description", "木箱"}}));
            const Object tool{{"id", "old-work"}, {"type", "function"},
                {"function", Object{{"name", "define_asset"}, {"arguments", arguments}}}};
            return Object{{"status", "completed"}, {"run_id", request["run_id"]}, {"seq", request["seq"]},
                {"content", "原设定中的道具是木箱。"}, {"tool_calls", Array{tool}}, {"finish_reason", "tool_calls"}};
        };
        engine.execute(id(previous), std::make_shared<std::atomic_bool>(false));
        const auto saved = archive.job(id(previous));
        const auto result = saved.value("result").toObject();
        const auto actions = result.value("actions").toArray();
        require(requests == 1 && !followup.isEmpty() && archive.job(id(followup)).value("status") == "queued" &&
            saved.value("status") == "succeeded" && result.value("completion_state") == "continued_with_user_input" &&
            result.value("summary") == "原设定中的道具是木箱。" && actions.size() == 1 &&
            actions.first().toObject().value("status") == "deferred" && archive.get(projectId).value("assets").toArray().isEmpty() &&
            (!harness || (result.value("harness_tools").toInt() == 1 && !result.contains("harness_completion"))),
            "在途交接丢失答复、执行了旧工具或未正常结束 · " + saved.value("error").toString());
        engine.protectedTransport_ = [&](const Object &request) {
            ++requests;
            const auto input = request.value("input").toObject();
            const auto history = input.value("chat_history").toArray();
            require(input.value("request").toString().startsWith("沿用刚才的设定，先把道具改成雨伞") &&
                history.size() == 1 && history.first().toObject().value("response") == "原设定中的道具是木箱。",
                "Claude 未收到完整补充或客户端交接文字混入了模型历史");
            return Object{{"status", "completed"}, {"run_id", request["run_id"]}, {"seq", request["seq"]},
                {"content", "新方案会使用雨伞。"}, {"tool_calls", Array{}}, {"finish_reason", "stop"}};
        };
        engine.execute(id(followup), std::make_shared<std::atomic_bool>(false));
        const auto next = archive.job(id(followup));
        require(requests == 2 && next.value("status") == "succeeded" &&
            ProductionOverview::directorReplies(next) == QStringList{"新方案会使用雨伞。"},
            "补充未由 Claude 回复或产生了额外代答");
    });
#endif
    test("聊天撤回只恢复指向的镜头字段，保留后来的人工作业", [&] {
        QTemporaryDir directory;
        Store archive(directory.path());
        auto project = selectedFixture(archive, archive.create("局部撤回隔离"));
        auto shots = Array{Object{{"id", "S1"}, {"title", "近处"}, {"duration", 2}, {"camera", "中景"}},
            Object{{"id", "S2"}, {"title", "远处"}, {"duration", 2}, {"camera", "全景"}}};
        project = patch(archive, project, {{"shots", shots}});
        const auto before = project.value("revision").toInt();
        auto first = shots[0].toObject(); first["camera"] = "近景"; shots[0] = first;
        project = patch(archive, project, {{"shots", shots}});
        auto prior = archive.enqueue(id(project), "agent", {{"text", "把第一镜改近景"}});
        prior["status"] = "succeeded";
        prior["actions"] = Array{Object{{"tool", "save_direction"}, {"status", "executed"},
            {"before_revision", before}, {"after_revision", project["revision"]}}};
        archive.putJob(prior);
        auto second = shots[1].toObject(); second["camera"] = "俯拍全景"; shots[1] = second;
        project = patch(archive, project, {{"shots", shots}});
        auto restore = archive.enqueue(id(project), "agent", {{"text", "恢复上一版"},
            {"director_reference", Object{{"kind", "shots"}, {"id", "S1"}}}});
        const auto result = Engine::undoDirectorEdit(archive, restore);
        const auto restored = archive.get(id(project)).value("shots").toArray();
        require(result["completion_state"] == "revision_restored" && restored[0].toObject()["camera"] == "中景" &&
            restored[1].toObject()["camera"] == "俯拍全景", "撤回覆盖了无关镜头或未还原目标字段");
        const auto repeated = Engine::undoDirectorEdit(archive, restore);
        require(repeated.value("revision").toInt() == result.value("revision").toInt(), "重复撤回再次写项目");
    });
#if FBWX_DEVELOPER_BUILD
    test("Main实际系统提示保持局部保序与默认完整替换语义一致", [&] {
        const auto instruction = Engine::agentInstructions();
        require(instruction.contains("merge_arrays=true") && instruction.contains("保留既有顺序、未修改字段与其他条目") &&
            instruction.contains("默认false时这三个数组完整替换") && instruction.contains("facts始终按id合并") &&
            !instruction.contains("shots/timeline/facts/scenes 数组为完整替换"), "Main仍使用过期的数组保存契约");
    });
    test("Main费用事实提示覆盖语言视觉独立审查与未核账扣款", [&] {
        const auto instruction = Engine::agentInstructions();
        require(instruction.contains("语言对话、读图视觉、独立审查与媒体生成") && instruction.contains("list_jobs") &&
            instruction.contains("billing/service_usage") && instruction.contains("actual_charge_micros为null或缺失") &&
            instruction.contains("尚未生成媒体不能推断免费") && instruction.contains("不能无依据声称免费、没有API计量或实际扣款0"),
            "费用说明遗漏实际计量或将待核账当成免费");
    });
#endif
    test("list_jobs在零媒体生成时仍公开本run语言视觉独立审查真实计量", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        const auto pid = data.create("对话审查费用事实回归")["id"].toString();
        auto current = data.enqueue(pid, "agent", {{"text", "仅核对设计与参考图"}});
        Array receipts;
        int sequence = 0;
        for (const auto &role : {"main", "vision", "direction_review"}) {
            const Object billing{{"currency", "CNY"}, {"ledger_ref", QString("ledger-%1").arg(sequence)},
                {"usage_cost_micros", 12000 + sequence}, {"actual_charge_micros", QJsonValue()},
                {"reserved_amount_micros", 20000}, {"settlement", "pending_reconciliation"}, {"credential", "fixture-private"}};
            receipts.append(Object{{"run_id", current["id"]}, {"seq", sequence++}, {"role", role},
                {"usage", Object{{"prompt_tokens", 20}, {"completion_tokens", 10}}}, {"billing", billing}});
        }
        current["service_usage"] = receipts; data.putJob(current);
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto result = executor.callTool(data, pid, "list_jobs", {}, current);
        const auto jobs = result["jobs"].toArray();
        require(jobs.size() == 1 && jobs.first().toObject()["id"] == current["id"], "费用回执没有绑定当前原生任务");
        const auto actual = jobs.first().toObject()["service_usage"].toArray();
        require(actual.size() == 3 && !json(result).contains("fixture-private"), "未生成媒体时丢失API回执或泄露凭据");
        for (int index = 0; index < actual.size(); ++index) {
            const auto receipt = actual[index].toObject(), billing = receipt["billing"].toObject();
            require(receipt["run_id"] == current["id"] && receipt["seq"] == index && receipt["role"] == receipts[index].toObject()["role"] &&
                billing["ledger_ref"] == QString("ledger-%1").arg(index) && billing["currency"] == "CNY" &&
                billing["usage_cost_micros"] == 12000 + index && billing["actual_charge_micros"].isNull() &&
                billing["reserved_amount_micros"] == 20000 && billing["settlement"] == "pending_reconciliation",
                "原run计量、币种、预留或实际扣款未知状态被改写");
        }
    });
    test("read_project费用汇总复用真实账本原币金额且保留未知及隐私边界", [&] {
        auto readSummary = [&](Store &data, const QString &pid) {
            Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop(); Object caller;
            return Access::publicValue(executor.callTool(data, pid, "read_project", {}, caller)["billing_summary"]).toObject();
        };
        QTemporaryDir directory; Store data(directory.path());
        const auto pid = data.create("项目权威费用读取")["id"].toString();
        const Object paid{{"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"ledger_ref", "cost-real"},
            {"usage_cost_micros", 2932178}, {"reserved_amount_micros", 0}, {"actual_charge_micros", QJsonValue::Null},
            {"settlement", "pending_reconciliation"}, {"state", "metered"}, {"updated", 2}, {"credential", "billing-secret-sentinel"}};
        auto usd = paid; usd["currency"] = "USD"; usd["ledger_ref"] = "cost-usd"; usd["settlement"] = "provider_confirmed";
        usd["actual_charge_micros"] = 50000; usd["usage_cost_micros"] = 50000; usd["refund_amount_micros"] = 0;
        const Object quote{{"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"ledger_ref", "quote-only"},
            {"estimated_amount_micros", 25400000}, {"state", "quoted"}, {"updated", 2}};
        auto estimate = paid; estimate["ledger_ref"] = "estimated-only"; estimate["usage_cost_micros"] = 8000000;
        estimate["usage_cost_estimate"] = true;
        const Object legacy{{"unit", "credits"}, {"ledger_ref", "old-credits"}, {"charged_credits", 900}};
        auto current = data.enqueue(pid, "agent", {}); Array entries; int sequence = 0;
        for (const auto &bill : Array{paid, paid, usd, quote, estimate, legacy})
            entries.append(Object{{"run_id", current["id"]}, {"role", "main"}, {"seq", sequence++}, {"billing", bill}});
        current["service_usage"] = entries; current["billing"] = paid; data.putJob(current);
        const auto originalJobs = digest(data.jobs(pid));
        const auto summary = readSummary(data, pid);
        const auto totals = summary["totals"].toObject(), cny = totals["CNY"].toObject(), dollars = totals["USD"].toObject();
        require(cny["metered"].toObject()["micros"] == 2932178 && cny["metered"].toObject()["amount"] == "¥2.932178" &&
            cny["reserved"].toObject()["micros"] == 0 && cny["reserved"].toObject()["amount"] == "¥0" &&
            cny["charged"].toObject()["micros"].isNull() && cny["charged"].toObject()["amount"] == "待回执" &&
            cny["refunded"].toObject()["micros"].isNull(), "费用读取重复累计、手算错位、混入预估或伪造未知现金");
        require(dollars["charged"].toObject()["micros"] == 50000 && dollars["charged"].toObject()["amount"] == "US$0.05" &&
            dollars["refunded"].toObject()["amount"] == "US$0" && summary["legacy"] == 1 && summary["pending"] == 3 &&
            summary["deduplicated_receipts"] == 5 && !summary.contains("rows") && !json(summary).contains("billing-secret-sentinel") &&
            digest(data.jobs(pid)) == originalJobs, "币种、待回执、历史账或隐私及原始任务保真失败");
        Object evidence{{"synthetic_summary", summary}, {"actual_project_verified", false}};
        const auto fixturePath = appRoot + "/acceptance/billing-ledger-fixture.json";
        if (QFileInfo::exists(fixturePath)) {
            const auto fixture = QJsonDocument::fromJson(readBytes(fixturePath)).object();
            QTemporaryDir actualDirectory; Store actual(actualDirectory.path());
            const auto actualPid = actual.create("只读真实账回执离线对照")["id"].toString();
            for (const auto &value : fixture["jobs"].toArray()) {
                auto recorded = value.toObject(); recorded["project"] = actualPid; actual.putJob(recorded);
            }
            const auto actualJobs = digest(actual.jobs(actualPid));
            const auto observed = readSummary(actual, actualPid);
            const auto values = observed["totals"].toObject()["CNY"].toObject();
            const auto expected = fixture["expected"].toObject();
            for (const auto &field : {"metered", "reserved"}) {
                const auto amount = values[field].toObject();
                const auto expectedMicros = expected[QString(field) + "_micros"];
                require(amount["micros"] == expectedMicros && amount["amount"] == Billing::amount(expectedMicros, "CNY"),
                        "真实项目本机权威汇总与服务端原始账快照不一致");
            }
            require(values["metered"].toObject()["micros"] == 2932178 && values["metered"].toObject()["amount"] == "¥2.932178" &&
                digest(actual.jobs(actualPid)) == actualJobs, "真实项目金额或只读离线任务保真失败");
            evidence["actual_project_verified"] = true; evidence["actual_summary"] = observed;
            evidence["expected"] = expected;
            evidence["fixture_sha256"] = QString::fromLatin1(QCryptographicHash::hash(readBytes(fixturePath), QCryptographicHash::Sha256).toHex());
        }
        writeBytes(appRoot + "/acceptance/billing-summary-verification.json", json(evidence, true));
    });
#if FBWX_DEVELOPER_BUILD
    auto readModelRules = [&](Engine &executor, Store &data, const QString &pid, Object &job) {
        int offset = 0;
        for (;;) {
            const auto page = executor.callTool(data, pid, "read_director_rules", {{"stage", "P1"}, {"offset", offset}}, job);
            if (!page["next_offset"].isDouble()) break;
            offset = page["next_offset"].toInt();
        }
    };
#endif
    Object p;
    test("资产generation正常工具逐字段合并并显式清空两类参考", [&] {
        QTemporaryDir directory; Store data(directory.path());
        auto project = data.create("资产参考合并契约"); const auto pid = id(project);
        const Object base{{"id", "BASE"}, {"title", "材质来源"}, {"kind", "prop"}, {"description", "完整来源物"}, {"versions", Array{}}, {"adopted", ""}};
        const Object asset{{"id", "TARGET"}, {"title", "碎片"}, {"kind", "prop"}, {"description", "不规则碎片"},
            {"versions", Array{}}, {"adopted", ""},
            {"generation", Object{{"reference_asset_ids", Array{"BASE"}}, {"reference_media_ids", Array{"historical"}}, {"aspect_ratio", "1:1"}}}};
        project = patch(data, project, {{"assets", Array{base, asset}}});
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop(); Object caller;
        auto update = [&](const Object &generation) {
            executor.callTool(data, pid, "define_asset", {{"asset_id", "TARGET"}, {"title", "碎片"}, {"kind", "prop"},
                {"description", "不规则碎片"}, {"generation", generation}}, caller);
            return data.get(pid)["assets"].toArray().last().toObject();
        };
        auto changed = update({{"reference_media_ids", Array{"new-historical"}}});
        require(changed["generation"].toObject()["reference_asset_ids"].toArray() == Array{"BASE"} &&
            changed["generation"].toObject()["reference_media_ids"].toArray() == Array{"new-historical"} &&
            changed["generation"].toObject()["aspect_ratio"] == "1:1", "新参考错误地清除旧字段或旧字段被隐式覆盖");
        changed = update({{"reference_asset_ids", Array{}}, {"reference_media_ids", Array{}}});
        require(changed["generation"].toObject()["reference_asset_ids"].toArray().isEmpty() &&
            changed["generation"].toObject()["reference_media_ids"].toArray().isEmpty() && changed["generation"].toObject()["aspect_ratio"] == "1:1",
            "显式清空参考无效或丢失无关规格");
        for (const auto &value : executor.directorTools()["tools"].toArray()) {
            const auto function = value.toObject()["function"].toObject();
            if (function["name"] == "define_asset") require(function["description"].toString().contains("逐字段合并") &&
                function["description"].toString().contains("显式传入[]"), "公开工具说明遗漏实际合并和清空契约");
        }
    });
#if FBWX_DEVELOPER_BUILD
    DirectorLicense::runTests(checks);
#endif
    test("问题报告保留中断证据，过滤无关项目、请求正文、密钥和地址", [&] {
        Object action{{"tool","save_direction"},{"status","failed"},{"error","镜头 S01 的 asset_ids 引用不存在的资产 woman_station"}};
        Object job{{"project","prj-one"},{"id","job-one"},{"kind","agent"},{"stop_source","client_exit"},
            {"actions",Array{action}},{"protected_pending_request",Object{{"request_id","r-123"},{"seq",3},{"body","SECRET_BODY"}}},
            {"payload",Object{{"text","示例 sk-example88888888"}}}};
        auto other = job; other["project"]="prj-two"; other["id"]="job-foreign";
        Array events;
        for(int n=0;n<93;++n) SupportReport::recordNetwork(events,"/api/desktop/director/SECRET_PATH?q=SECRET_QUERY","finished",503);
        const auto report=[&](bool chat) {return SupportReport::snapshot({{"id","prj-one"}},Array{job,other},events,"stage-0",chat,"sample");};
        const auto basic=json(report(false)), optional=json(report(true));
        require(events.size()==80 && basic.contains("woman_station") && basic.contains("client_exit") && basic.contains("r-123") &&
                !basic.contains("user_text") && !basic.contains("job-foreign") && !basic.contains("SECRET") &&
                optional.contains("user_text") && !optional.contains("sk-example"), "报告证据或数据边界错误");
    });
    test("创建与读取兼容 schema 2 的项目", [&] {
        p = store.create("原生导演台验证", "角色推开木门，另一人回头。\n她说：\"等等。\"");
        require(store.get(id(p)) == p && p["schema"] == 2, "文档往返不一致");
        p = selectedFixture(store, p);
    });
    test("原稿与未知字段保真", [&] {
        require(store.get(id(p))["source"] == p["source"], "原稿改变");
        auto spec = p["spec"].toObject();
        spec["custom_format"] = "preserved";
        p = patch(store, p, {{"spec", spec}});
        require(store.get(id(p))["spec"].toObject()["custom_format"] == "preserved", "扩展字段丢失");
    });
    test("并发版本冲突拒绝覆盖", [&] {
        rejected([&] { store.save(id(p), 1, {{"title", "stale"}}, "stale"); });
        require(store.get(id(p))["title"] == p["title"], "发生旧版本覆盖");
    });
    test("保存事务回滚", [&] {
        auto before = store.get(id(p));
        rejected([&] { patch(store, p, {{"title", ""}}); });
        require(store.get(id(p)) == before, "失败保存改变了项目");
    });
    test("制作画幅验证", [&] {
        auto spec = p["spec"].toObject();
        spec["width"] = 1279;
        rejected([&] { patch(store, p, {{"spec", spec}}); });
    });
#if FBWX_DEVELOPER_BUILD
    {
        QTemporaryDir settingsDirectory;
        Store settingsStore(settingsDirectory.path());
        Engine settingsEngine(settingsDirectory.path(), appRoot, skillRoot);
        settingsEngine.timer_.stop();
        auto settingsProject = settingsStore.create("项目规格工具验证", "保留用户原稿");
        settingsProject = selectedFixture(settingsStore, settingsProject);
        auto spec = settingsProject["spec"].toObject();
        spec["custom_format"] = "preserve-extension";
        settingsProject = patch(settingsStore, settingsProject, {{"spec", spec}});
        Object settingsJob;
        auto update = [&](const Object &changes, int revision) {
            return settingsEngine.callTool(settingsStore, id(settingsProject), "update_project_settings",
                                           {{"revision", revision}, {"changes", changes}}, settingsJob);
        };
        test("Agent 公开项目规格修改工具", [&] {
            bool found = false;
            for (const auto &value : settingsEngine.toolDefinitions()["tools"].toArray()) {
                const auto function = value.toObject()["function"].toObject();
                if (function["name"] == "update_project_settings") {
                    const auto fields = function["parameters"].toObject()["properties"].toObject()
                                            ["changes"].toObject()["properties"].toObject();
                    found = fields.contains("width") && fields.contains("height") && fields.contains("fps") &&
                            fields.contains("targetDuration") && fields.contains("kind");
                }
            }
            require(found, "项目规格工具定义未提供给模型");
        });
        test("Agent 实际保存竖屏和目标时长并保留其他内容", [&] {
            const auto previous = settingsProject;
            settingsProject = update({{"width", 720}, {"height", 1280}, {"targetDuration", 75}},
                                     settingsProject["revision"].toInt());
            const auto actual = settingsStore.get(id(settingsProject));
            require(actual["spec"].toObject()["width"] == 720 && actual["spec"].toObject()["height"] == 1280 &&
                        actual["spec"].toObject()["targetDuration"] == 75 &&
                        actual["spec"].toObject()["fps"] == previous["spec"].toObject()["fps"] &&
                        actual["spec"].toObject()["custom_format"] == "preserve-extension" &&
                        actual["source"] == previous["source"] && actual["analysis"] == previous["analysis"],
                    "项目规格未正确落盘或覆盖了未修改字段");
        });
        test("项目规格重复调用保持同一版本", [&] {
            const auto historySize = settingsStore.history(id(settingsProject)).size();
            const auto actual = update({{"width", 720}, {"targetDuration", 75}}, settingsProject["revision"].toInt());
            require(actual == settingsProject && settingsStore.history(id(settingsProject)).size() == historySize,
                    "相同规格产生了额外写入");
        });
        test("项目规格工具支持单独更改帧率和作品形态", [&] {
            settingsProject = update({{"fps", 30}, {"kind", "剧情短片"}}, settingsProject["revision"].toInt());
            const auto actual = settingsProject["spec"].toObject();
            require(actual["fps"] == 30 && actual["kind"] == "剧情短片" && actual["targetDuration"] == 75 &&
                        actual["width"] == 720 && actual["height"] == 1280,
                    "部分规格更新丢失其他设置");
        });
        test("项目规格工具拒绝旧版本覆盖", [&] {
            rejected([&] { update({{"width", 1080}}, settingsProject["revision"].toInt() - 1); });
            require(settingsStore.get(id(settingsProject)) == settingsProject, "旧版本写入覆盖了当前规格");
        });
        test("无效规格整笔回滚并保留未知扩展字段", [&] {
            const QList<Object> invalid = {{{"width", 721}}, {{"fps", 29}}, {{"targetDuration", 0}},
                {{"targetDuration", -1}}, {{"targetDuration", "75"}}, {{"targetDuration", QJsonValue()}},
                {{"kind", 1}}, {{"height", 5000}}, {{"height", 1280}, {"unknown", true}}, {}};
            for (const auto &changes : invalid) {
                rejected([&] { update(changes, settingsProject["revision"].toInt()); });
                require(settingsStore.get(id(settingsProject)) == settingsProject, "无效规格改变了已保存项目");
            }
        });
        test("画幅修改使旧分镜核验与生成请求重新待核对", [&] {
            Object shot{{"id", "FORMAT_SHOT"}, {"duration", 4}, {"asset_ids", Array{}},
                        {"imageReview", "旧画幅下已核验"}, {"wan_prompt", "旧画幅请求"},
                        {"wan_prompt_basis", "old-basis"}};
            settingsProject = patch(settingsStore, settingsProject, {{"shots", Array{shot}}});
            settingsProject = update({{"width", 1080}, {"height", 1920}}, settingsProject["revision"].toInt());
            const auto actual = settingsProject["shots"].toArray().first().toObject();
            require(actual["imageReview"].toString().isEmpty() && !actual.contains("wan_prompt") &&
                        !actual.contains("wan_prompt_basis"), "旧画幅的核验或请求仍被当成当前有效结果");
        });
        test("制作规格变化后未提交的旧任务在联网前拒绝执行", [&] {
            Object plan{{"purpose", "storyboard"}, {"project_spec", settingsProject["spec"]}};
            Object queued{{"project", id(settingsProject)}, {"payload", Object{{"plan", plan}}}};
            settingsProject = update({{"fps", 24}}, settingsProject["revision"].toInt());
            QString error;
            try {
                settingsEngine.generate(settingsStore, queued, std::make_shared<std::atomic_bool>(false),
                                        [](const QString &) {});
            } catch (const Failure &failure) {
                error = QString::fromUtf8(failure.what());
            }
            require(error == "项目制作规格已修改，请按当前规格重新排产", "旧规格任务未在规格检查处拦截");
        });
    }
#else
    test("普通版开放本地导演工具并保持私有规则受保护", [&] {
        QTemporaryDir directory;
        Store data(directory.path());
        Engine executor(directory.path(), appRoot, skillRoot);
        executor.timer_.stop();
        auto project = data.create("普通版权限回归");
        Object job;
        bool readable = false;
        for (const auto &tool : executor.toolDefinitions()["tools"].toArray()) {
            const auto name = tool.toObject()["function"].toObject()["name"].toString();
            readable |= name == "read_project";
            require(name != "read_wan3_skill", "普通版暴露独立私有技能读取");
        }
        require(readable, "普通版缺少本地项目工具");
        rejected([&] { executor.callTool(data, id(project), "read_director_rules", {{"stage", "P1"}}, job); });
        require(data.get(id(project)) == project, "普通版被拒绝调用仍修改了项目");
    });
#endif
    test("重复编号拒绝", [&] {
        Array scenes{Object{{"id", "SC01"}}, Object{{"id", "SC01"}}};
        rejected([&] { patch(store, p, {{"scenes", scenes}}); });
    });
    test("原文事实需要真实引用", [&] {
        rejected([&] {
            patch(
                store, p,
                {{"facts",
                  Array{Object{
                      {"id", "F01"}, {"kind", "source_fact"}, {"text", "事件"}, {"quote", "原稿不存在"}}}}});
        });
    });
    test("阶段产物保存", [&] {
        p = patch(
            store, p,
            {{"facts", Array{Object{{"id", "F01"}, {"kind", "confirmed_decision"}, {"text", "用户确认"}}}},
             {"scenes", Array{Object{{"id", "SC01"}, {"title", "门口"}, {"direction", "读到相互反应"}}}}});
    });
    test("Agent 保留用户确认", [&] {
        rejected([&] { store.save(id(p), p["revision"].toInt(), {{"facts", Array{}}}, "agent", true); });
    });
    test("Agent 无法代签审阅", [&] {
        rejected([&] { store.save(id(p), p["revision"].toInt(), {{"reviews", Array{}}}, "agent", true); });
    });
    Object m;
    test("实际媒体导入与 SHA-256", [&] {
        QImage image(320, 180, QImage::Format_RGB32);
        image.fill(QColor("#e7e5dd"));
        auto path = temp.path() + "/fixture.png";
        require(image.save(path), "测试图片保存失败");
        m = store.ingest(id(p), path, probeMedia(path, appRoot + "/tools/ffmpeg.exe"));
        require(m["kind"] == "image" && QFileInfo::exists(store.mediaPath(id(m))), "实际媒体未入库");
        require(m["sha256"].toString().size() == 64, "摘要缺失");
    });
    test("WebP 参考图原生解码", [&] {
        QImage image(appRoot + "/reference/rhine-39.webp");
        require(!image.isNull(), "WebP 参考图解码组件缺失");
    });
    test("跨项目媒体引用拒绝", [&] {
        auto other = store.create("另一个项目");
        rejected([&] { store.medium(id(m), id(other)); });
    });
    test("资产版本与摄影镜头保存", [&] {
        Object a{{"id", "A01"},
                 {"title", "人物"},
                 {"kind", "character"},
                 {"description", "用户提供的角色"},
                 {"versions", Array{Object{{"id", "V01"}, {"media_id", m["id"]}, {"label", "母板"}}}},
                 {"adopted", "V01"}};
        Object shot{{"id", "S01"},
                    {"title", "开门"},
                    {"scene_id", "SC01"},
                    {"duration", 4},
                    {"intent", "看见另一人的反应"},
                    {"action", "推开木门"},
                    {"camera", "中景"},
                    {"geometry_prompt", "镜头入点人物的手仍握住未打开的门把，门与身体空间关系明确"},
                    {"sound", "门轴声"},
                    {"continuity", "手留在门把上"},
                    {"asset_ids", Array{"A01"}},
                    {"storyboard", m["id"]},
                    {"imageReview", "实际图文核验依据"}};
        p = patch(store, p, {{"assets", Array{a}}, {"shots", Array{shot}}});
    });
    test("主资产先于几何参考且缺实际正文不冒充就绪", [&] {
        auto plan = store.compile(id(p), "S01");
        require(plan["references"].toArray().first().toObject()["role"] == "character" &&
                    plan["references"].toArray().last().toObject()["role"] == "geometry",
                "参考职责或顺序错误");
        const auto missing = plan["missing"].toArray();
        require(missing.size() == 1 && missing.first().toString().contains("实际生成正文") &&
                    plan["status"] == "draft" && !plan["input_ready"].toBool(),
                "只有完整原生设计而没有实际Wan正文，不应冒充可执行；参考职责和顺序应保持");
    });
    test("制作进度元数据更新保留已核对分镜与编译依据", [&] {
        const auto before = store.compile(id(p), "S01");
        auto bible = p["bible"].toObject();
        bible["production_status"] = Object{{"P4", "已核对"}};
        p = patch(store, p, {{"bible", bible}});
        require(store.compile(id(p), "S01")["basis"] == before["basis"] &&
                    p["shots"].toArray().first().toObject()["imageReview"] == "实际图文核验依据",
                "进度文字改变摄影依据或清除了实际分镜核对");
    });
    test("不可覆盖原始素材版本", [&] {
        auto a = p["assets"].toArray().first().toObject();
        a["versions"] = Array{};
        a["adopted"] = "";
        rejected([&] { patch(store, p, {{"assets", Array{a}}}); });
    });
    test("Wan3 正文保存保留当前设计依据", [&] {
        auto plan = store.compile(id(p), "S01");
        auto shots = p["shots"].toArray();
        auto shot = shots.first().toObject();
        shot["wan_prompt"] = "【核心任务】\n生成已确认的开门镜头。\n【情节概要】\n1. 人物推开木门。";
        shot["wan_prompt_basis"] = plan["basis"];
        shot["wan_skill_sha256"] = "fixture-skill-hash";
        shots[0] = shot;
        p = patch(store, p, {{"shots", shots}});
        auto saved = p["shots"].toArray().first().toObject();
        require(!saved["wan_prompt"].toString().isEmpty() &&
                    saved["wan_prompt_basis"] == store.compile(id(p), "S01")["basis"],
                "保存 Wan3 正文时误清除了已整理请求");
    });
    {
        QTemporaryDir draftDirectory;
        Store draftStore(draftDirectory.path());
        auto project = selectedFixture(draftStore, draftStore.create("已有镜表局部暂存回归"));
        const Object first{{"id", "S01"}, {"scene_id", "SC01"}, {"duration", 1},
            {"title", "保留标题"}, {"intent", "看见衣袖"}, {"action", "抬眼"},
            {"camera", "固定中景"}, {"geometry_prompt", "入点原图"},
            {"sound", "雨声"}, {"continuity", "檐下站立"}, {"imageReview", ""},
            {"extension", Object{{"label", "保留扩展"}, {"enabled", true}}}};
        const Object second{{"id", "S02"}, {"scene_id", "SC02"}, {"duration", 2},
            {"intent", "回应"}, {"action", "转头"}, {"camera", "固定近景"},
            {"geometry_prompt", "第二镜入点"}, {"imageReview", ""}};
        const Object decision{{"id", "USER_DECISION"}, {"kind", "confirmed_decision"},
            {"text", "保留三句原台词"}, {"annotation", "保留确认依据"}};
        const Object scene{{"id", "SC01"}, {"title", "檐下"}, {"location", "公交站"}};
        const Object clip{{"id", "CAPTION"}, {"track", "subtitle"}, {"start", 0},
            {"in", 0}, {"out", 1}, {"shot_id", "S01"}, {"text", "保留字幕"}};
        project = patch(draftStore, project, {{"shots", Array{first, second}},
            {"scenes", Array{scene, Object{{"id", "SC02"}, {"title", "街边"}}}},
            {"facts", Array{decision}}, {"timeline", Array{clip}}});
        const auto pid = id(project);
        const auto revision = project["revision"].toInt();
        auto stage = [&](const QString &draftId, int projectRevision, int draftRevision, const Object &changes,
                         const Object &counts = Object{}, double duration = 0, const QString &note = QString{}) {
            return draftStore.stageDirection(pid, draftId, projectRevision, draftRevision, changes, counts, duration, note);
        };
        const Object partial{{"shots", Array{Object{{"id", "S01"}, {"geometry_prompt", "修正后的入点"}}}}};
        Object staged;
        test("已有镜头首次局部暂存继承当前完整字段且不带入其他镜号", [&] {
            staged = stage("partial", revision, 0, partial,
                {{"shots", 2}}, 3, "修正冻结入点");
            auto expected = first;
            expected["geometry_prompt"] = "修正后的入点";
            const auto shots = staged["patch"].toObject()["shots"].toArray();
            require(shots == Array{expected} && draftStore.get(pid) == project,
                    "局部暂存丢失原镜字段或隐式加入其他镜头");
        });
        test("已有记录分批暂存优先保留已暂存修改并支持显式覆盖", [&] {
            staged = stage("partial", revision, staged["draft_revision"].toInt(),
                {{"shots", Array{Object{{"id", "S01"}, {"action", "先看袖再抬眼"},
                    {"extension", QJsonValue(QJsonValue::Null)}}, Object{{"id", "S02"}}}}});
            auto expected = first;
            expected["geometry_prompt"] = "修正后的入点";
            expected["action"] = "先看袖再抬眼";
            expected["extension"] = QJsonValue(QJsonValue::Null);
            require(staged["patch"].toObject()["shots"].toArray() == Array{expected, second},
                    "后续批次覆盖了已暂存字段或忽略显式值");
            const auto saved = draftStore.commitDirection(pid, "partial", staged["draft_revision"].toInt());
            require(saved["shots"] == staged["patch"].toObject()["shots"] && saved["facts"] == project["facts"] &&
                        saved["scenes"] == project["scenes"] && saved["timeline"] == project["timeline"],
                    "局部镜表提交丢失其他阶段内容");
            project = saved;
        });
        test("场次事实和时间轴局部暂存仅继承同数组同编号记录", [&] {
            const auto draft = stage("arrays", project["revision"].toInt(), 0,
                {{"scenes", Array{Object{{"id", "SC01"}, {"title", "新场次名"}}}},
                 {"facts", Array{Object{{"id", "USER_DECISION"}}}},
                 {"timeline", Array{Object{{"id", "CAPTION"}, {"text", "新字幕"}}}}});
            auto expectedScene = scene;
            expectedScene["title"] = "新场次名";
            auto expectedClip = clip;
            expectedClip["text"] = "新字幕";
            const auto values = draft["patch"].toObject();
            require(values["scenes"] == Array{expectedScene} && values["facts"] == Array{decision} &&
                        values["timeline"] == Array{expectedClip} && draftStore.get(pid) == project,
                    "数组间串用编号、丢失基准字段或带入未暂存条目");
        });
        test("新镜号保持独立且缺时长时返回具体镜号", [&] {
            const Object incoming{{"id", "NEW"}, {"geometry_prompt", "新镜入点"}};
            const auto draft = stage("new-shot", project["revision"].toInt(), 0,
                {{"shots", Array{incoming}}}, {{"shots", 1}}, 1);
            require(draft["patch"].toObject()["shots"].toArray() == Array{incoming},
                    "新镜号错误继承了其他镜头字段");
            QString error;
            try { draftStore.commitDirection(pid, "new-shot", draft["draft_revision"].toInt()); }
            catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
            require(error.contains("duration") && error.contains("NEW") && draftStore.get(pid) == project &&
                        draftStore.directionDraft(pid, "new-shot") == draft,
                    "缺时长诊断缺少镜号或失败提交污染已有数据");
        });
        test("局部暂存重试幂等且旧批次不能回退新内容", [&] {
            const auto currentRevision = project["revision"].toInt();
            const auto initial = stage("retry", currentRevision, 0, partial);
            require(stage("retry", currentRevision, 0, partial) == initial,
                    "相同暂存重试增加了版本");
            const auto updated = stage("retry", currentRevision, 1,
                {{"shots", Array{Object{{"id", "S01"}, {"geometry_prompt", "最新冻结图"}}}}});
            rejected([&] { stage("retry", currentRevision, 0, partial); });
            require(draftStore.directionDraft(pid, "retry") == updated && draftStore.get(pid) == project,
                    "旧请求回退暂存内容或修改了项目");
        });
        test("局部暂存保留用户决定保护并原子拒绝改写", [&] {
            const auto draft = stage("protected-fact", project["revision"].toInt(), 0,
                {{"facts", Array{Object{{"id", "USER_DECISION"}, {"text", "篡改确认"}}}}});
            rejected([&] { draftStore.commitDirection(pid, "protected-fact", draft["draft_revision"].toInt()); });
            require(draftStore.get(pid) == project && draftStore.directionDraft(pid, "protected-fact") == draft,
                    "继承字段绕过了用户决定保护或失败后丢失暂存稿");
        });
        test("局部暂存拒绝并发设计变更且不覆盖当前镜表", [&] {
            const auto draft = stage("concurrent-partial", project["revision"].toInt(), 0, partial);
            auto shots = project["shots"].toArray();
            auto changed = shots.first().toObject();
            changed["action"] = "用户最新动作";
            shots[0] = changed;
            const auto oldRevision = project["revision"].toInt();
            project = patch(draftStore, project, {{"shots", shots}});
            rejected([&] { stage("concurrent-partial", oldRevision,
                draft["draft_revision"].toInt(), {{"shots", Array{Object{{"id", "S02"}}}}}); });
            rejected([&] { draftStore.commitDirection(pid, "concurrent-partial", draft["draft_revision"].toInt()); });
            require(draftStore.get(pid) == project && draftStore.directionDraft(pid, "concurrent-partial") == draft,
                    "局部继承回退了并发设计或改变旧暂存稿");
        });
        test("仅提交已暂存条目仍支持镜表整组替换和删除旧镜", [&] {
            const auto draft = stage("subset", project["revision"].toInt(), 0,
                {{"shots", Array{Object{{"id", "S02"}, {"geometry_prompt", "仅保留第二镜"}}}},
                 {"timeline", Array{}}}, {{"shots", 1}, {"timeline", 0}}, 2);
            const auto saved = draftStore.commitDirection(pid, "subset", draft["draft_revision"].toInt());
            const auto shots = saved["shots"].toArray();
            require(shots.size() == 1 && shots.first().toObject()["id"] == "S02" &&
                        shots.first().toObject()["duration"] == 2 && saved["timeline"].toArray().isEmpty(),
                    "局部继承改变了镜表整组替换或显式空列表语义");
        });
    }
    test("视频画布时长别名统一实际准备秒数且冲突拒绝不改变画布", [&] {
        QTemporaryDir directory, application;
        Store data(directory.path());
        const auto pid = id(data.create("视频时长入口回归"));
        data.setSetting("generation", {{"base_url", "http://127.0.0.1:1"}, {"workflow", Object{}}});
        data.setSetting("canvas-session", {{"identity_epoch", "duration-fixture"}});
        data.setSetting("desktop-media-catalog", {{"identity_epoch", "duration-fixture"}, {"models", Array{Object{
            {"id", "comfy-video"}, {"name", "本地时长回归"}, {"output", "video"}, {"configured", true},
            {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}}}}}});
        Engine executor(data.root(), application.path(), skillRoot); executor.timer_.stop();
        Object caller;
        auto upsert = [&](const QString &node, const Object &incoming, const QString &type = "video") {
            return executor.callTool(data, pid, "upsert_canvas_node", {{"canvas_revision", data.canvas(pid)["revision"].toInt(0)},
                {"node_id", node}, {"type", type}, {"data", incoming}}, caller);
        };
        auto preparedSeconds = [&](const QString &node) {
            const auto prepared = executor.callTool(data, pid, "prepare_canvas_generation", {{"node_id", node}}, caller);
            return prepared["duration"].toInt();
        };
        auto nodeData = [&](const QString &node) {
            return CanvasCore::node(data.canvas(pid)["document"].toObject(), node)["data"].toObject();
        };
        const Object base{{"text", "本地准备输入"}, {"provider_model", "comfy-video"}, {"generation_mode", "text"}};
        auto nine = base; nine["duration"] = 9;
        upsert("G2", nine);
        auto four = base; four["duration_seconds"] = 4;
        upsert("G3", four);
        require(nodeData("G2")["seconds"] == 9 && preparedSeconds("G2") == 9 &&
            nodeData("G3")["seconds"] == 4 && preparedSeconds("G3") == 4, "别名未进入实际准备秒数");
        upsert("G2", {{"duration_seconds", 4}});
        require(nodeData("G2")["duration"] == 9 && nodeData("G2")["seconds"] == 4 && preparedSeconds("G2") == 4,
            "本次时长与旧媒体字段错误冲突或未覆盖canonical秒数");
        upsert("G2", {{"seconds", 12}});
        require(preparedSeconds("G2") == 12, "标准seconds被旧别名干扰");
        upsert("G2", {{"seconds", 12}, {"duration", 12}, {"duration_seconds", 12}});
        require(preparedSeconds("G2") == 12, "一致的显式别名错误拒绝");
        const auto beforeConflict = data.canvas(pid);
        for (const auto &incoming : QList<Object>{{{"seconds", 9}, {"duration", 4}},
                                                 {{"duration", 9}, {"duration_seconds", 4}}}) {
            rejected([&] { upsert("G2", incoming); });
            require(data.canvas(pid) == beforeConflict, "冲突时长改变了画布或revision");
        }
        for (const auto &invalid : Array{"9", QJsonValue(), true, 0, -1, Object{}, Array{}}) {
            for (const auto key : {"seconds", "duration", "duration_seconds"}) {
                rejected([&] { upsert("G2", {{key, invalid}}); });
                require(data.canvas(pid) == beforeConflict, "非法秒数改变了画布或revision");
            }
        }
        upsert("default_video", base);
        require(!nodeData("default_video").contains("seconds") && preparedSeconds("default_video") == 5,
            "未传时长改变了既有默认值");
        auto old = data.canvas(pid), document = old["document"].toObject();
        auto nodes = document["nodes"].toArray();
        for (int index = 0; index < nodes.size(); ++index) {
            auto node = nodes[index].toObject();
            if (node["id"] != "default_video") continue;
            auto fields = node["data"].toObject();
            fields["duration"] = 90; fields["duration_seconds"] = 80;
            node["data"] = fields; nodes[index] = node;
        }
        document["nodes"] = nodes; old["document"] = document;
        data.saveCanvas(pid, old["revision"].toInt(), old);
        upsert("default_video", {{"text", "仅修改正文"}});
        require(!nodeData("default_video").contains("seconds") && preparedSeconds("default_video") == 5 &&
            nodeData("default_video")["duration"] == 90 && nodeData("default_video")["duration_seconds"] == 80,
            "旧媒体元数据被当作本次生成时长");
        const Object image{{"seconds", 3}, {"duration", 9}, {"duration_seconds", "素材元数据"}};
        upsert("image_metadata", image, "image");
        require(nodeData("image_metadata")["seconds"] == 3 && nodeData("image_metadata")["duration"] == 9 &&
            nodeData("image_metadata")["duration_seconds"] == "素材元数据", "视频秒数规则误改图像节点");
        upsert("G2", {{"duration", 1.5}});
        require(nodeData("G2")["seconds"] == 1.5, "入口提前改变了后续模型范围和整数校验职责");
        writeBytes(appRoot + "/acceptance/canvas-duration-verification.json", json(Object{{"passed", true},
            {"duration_prepared_seconds", 9}, {"duration_seconds_prepared_seconds", 4}, {"canonical_prepared_seconds", 12},
            {"conflicts_preserve_revision", true}, {"invalid_inputs_preserve_revision", true},
            {"legacy_metadata_preserved", true}, {"image_metadata_preserved", true}, {"model_validation_unchanged", true}}, true));
    });
    test("暂存事实按id合并保留用户决定并严格核验真实引用及重试", [&] {
        QTemporaryDir directory; Store data(directory.path());
        const Object decision{{"id", "D0"}, {"kind", "confirmed_decision"}, {"text", "保留原台词"}};
        const Object sourceFact{{"id", "F0"}, {"kind", "source_fact"}, {"text", "原文任务"}, {"quote", "甲取杯"}, {"extra", true}};
        auto make = [&](const QString &title) {
            auto project = selectedFixture(data, data.create(title, "甲取杯。乙回头。"));
            return patch(data, project, {{"facts", Array{decision, sourceFact}},
                {"scenes", Array{Object{{"id", "SC1"}}, Object{{"id", "SC2"}}}}});
        };
        auto stagedProject = make("暂存事实合并"), directProject = make("正常事实合并");
        const auto pid = id(stagedProject), directPid = id(directProject);
        Engine executor(data.root(), appRoot, skillRoot); executor.timer_.stop();
        Object caller{{"payload", Object{{"actor", "codex"}}}};
        auto direct = [&](const Array &facts) {
            executor.callTool(data, directPid, "save_direction", {{"revision", directProject["revision"]},
                {"patch", Object{{"facts", facts}}}}, caller);
            directProject = data.get(directPid);
        };
        const Array append{Object{{"id", "P1"}, {"kind", "proposal"}, {"text", "新增提案"}}};
        auto draft = data.stageDirection(pid, "append", stagedProject["revision"].toInt(), 0, {{"facts", append}}, {{"facts", 1}}, 0, {});
        stagedProject = data.commitDirection(pid, "append", draft["draft_revision"].toInt()); direct(append);
        require(stagedProject["facts"] == directProject["facts"] && stagedProject["facts"].toArray().size() == 3,
                "append事实误删用户决定或与正常save_direction不一致");
        const auto historyBeforeRepeat = data.history(pid);
        require(data.commitDirection(pid, "append", draft["draft_revision"].toInt()) == stagedProject && data.history(pid) == historyBeforeRepeat,
                "重复commit新增了事实或历史版本");
        draft = data.stageDirection(pid, "empty", stagedProject["revision"].toInt(), 0, {{"facts", Array{}}}, {{"facts", 0}}, 0, {});
        stagedProject = data.commitDirection(pid, "empty", draft["draft_revision"].toInt()); direct({});
        const Array partial{Object{{"id", "F0"}, {"text", "更新原文任务描述"}}};
        draft = data.stageDirection(pid, "partial-facts", stagedProject["revision"].toInt(), 0, {{"facts", partial}}, {{"facts", 1}}, 0, {});
        stagedProject = data.commitDirection(pid, "partial-facts", draft["draft_revision"].toInt()); direct(partial);
        require(stagedProject["facts"] == directProject["facts"] && stagedProject["facts"].toArray().first() == decision &&
            stagedProject["facts"].toArray()[1].toObject()["quote"] == "甲取杯" && stagedProject["facts"].toArray()[1].toObject()["extra"] == true,
            "空/部分事实更新改变了confirmed保护、源引用或扩展字段");
        draft = data.stageDirection(pid, "reject-confirmed", stagedProject["revision"].toInt(), 0,
            {{"facts", Array{Object{{"id", "D0"}, {"text", "修改用户决定"}}}}}, {{"facts", 1}}, 0, {});
        rejected([&] { data.commitDirection(pid, "reject-confirmed", draft["draft_revision"].toInt()); });
        require(data.get(pid) == stagedProject && data.directionDraft(pid, "reject-confirmed") == draft,
                "confirmed修改失败后状态变化");
        draft = data.stageDirection(pid, "reject-confirmed", stagedProject["revision"].toInt(), draft["draft_revision"].toInt(),
            {{"facts", Array{decision}}}, {}, 0, {});
        stagedProject = data.commitDirection(pid, "reject-confirmed", draft["draft_revision"].toInt());
        draft = data.stageDirection(pid, "counts", stagedProject["revision"].toInt(), 0,
            {{"facts", Array{Object{{"id", "P2"}, {"kind", "proposal"}, {"text", "第二提案"}}}}}, {{"facts", 2}}, 0, {});
        rejected([&] { data.commitDirection(pid, "counts", draft["draft_revision"].toInt()); });
        require(data.get(pid) == stagedProject && data.directionDraft(pid, "counts") == draft, "暂存数量校验被最终旧facts数量绕过");
        rejected([&] { data.stageDirection(pid, "counts", stagedProject["revision"].toInt(), draft["draft_revision"].toInt(),
            {{"facts", Array{Object{{"id", "P3"}, {"kind", "proposal"}, {"text", "第三提案"}}}}}, {{"facts", 3}}, 0, {}); });
        draft = data.stageDirection(pid, "counts", stagedProject["revision"].toInt(), draft["draft_revision"].toInt(),
            {{"facts", Array{Object{{"id", "P3"}, {"kind", "proposal"}, {"text", "第三提案"}}}}}, {}, 0, {});
        stagedProject = data.commitDirection(pid, "counts", draft["draft_revision"].toInt());
        require(stagedProject["facts"].toArray().size() == 5, "补齐后重试未保留原事实或新事实重复");
        draft = data.stageDirection(pid, "replace-scenes", stagedProject["revision"].toInt(), 0,
            {{"scenes", Array{Object{{"id", "SC2"}, {"title", "仅保留第二场"}}}}}, {{"scenes", 1}}, 0, {});
        const auto beforeScenes = stagedProject["facts"];
        stagedProject = data.commitDirection(pid, "replace-scenes", draft["draft_revision"].toInt());
        require(stagedProject["scenes"].toArray().size() == 1 && stagedProject["facts"] == beforeScenes, "facts合并改变了scenes完整替换语义");
        Object evidence{{"synthetic_passed", true}, {"actual_draft_verified", false}};
        const auto fixturePath = appRoot + "/acceptance/actual-draft-fixture.dpapi";
        if (QFileInfo::exists(fixturePath)) {
            const auto fixture = QJsonDocument::fromJson(Access::unprotect(readBytes(fixturePath))).object();
            QTemporaryDir actualDirectory; Store actual(actualDirectory.path());
            auto project = selectedFixture(actual, actual.create("真实draft-B离线复现", fixture["source"].toString()));
            const auto actualPid = id(project); QMap<QString, QString> jobs, media;
            for (const auto &value : fixture["messages"].toArray()) {
                const auto message = value.toObject();
                jobs[message["id"].toString()] = actual.enqueue(actualPid, "agent", {{"text", message["text"]}})["id"].toString();
            }
            for (const auto &value : fixture["media"].toArray()) {
                const auto document = value.toObject();
                const auto bytes = QByteArray::fromBase64(document["base64"].toString().toLatin1());
                require(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) == document["sha256"], "真实源文档fixture损坏");
                const auto file = actualDirectory.path() + "/document-" + QString::number(media.size()) + document["suffix"].toString();
                writeBytes(file, bytes);
                media[document["id"].toString()] = actual.ingest(actualPid, file, {{"kind", "document"}})["id"].toString();
            }
            auto remap = [&](const Array &facts) {
                Array result;
                for (const auto &value : facts) {
                    auto fact = value.toObject();
                    if (fact.contains("source_job_id")) fact["source_job_id"] = jobs.value(fact["source_job_id"].toString());
                    if (fact.contains("source_media_id")) fact["source_media_id"] = media.value(fact["source_media_id"].toString());
                    result.append(fact);
                }
                return result;
            };
            project = patch(actual, project, {{"facts", remap(fixture["base_facts"].toArray())}});
            const auto originalProject = project;
            auto actualDraft = actual.stageDirection(actualPid, "actual-B", project["revision"].toInt(), 0,
                {{"facts", remap(fixture["invalid_facts"].toArray())}}, {{"facts", 8}}, 0, {});
            QString error;
            try { actual.commitDirection(actualPid, "actual-B", actualDraft["draft_revision"].toInt()); }
            catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
            require(error.contains("用户决定需引用本项目真实用户消息与原文") && actual.get(actualPid) == project &&
                actual.directionDraft(actualPid, "actual-B") == actualDraft, "真实D17错误引号绕过引用保护或失败污染状态");
            actualDraft = actual.stageDirection(actualPid, "actual-B", project["revision"].toInt(), actualDraft["draft_revision"].toInt(),
                {{"facts", remap(fixture["valid_facts"].toArray())}}, {}, 0, {});
            project = actual.commitDirection(actualPid, "actual-B", actualDraft["draft_revision"].toInt());
            for (const auto &fact : originalProject["facts"].toArray()) require(project["facts"].toArray().contains(fact), "真实draft-B丢失或改写旧事实");
            require(project["facts"].toArray().size() == originalProject["facts"].toArray().size() + 8 &&
                actual.commitDirection(actualPid, "actual-B", actualDraft["draft_revision"].toInt()) == project,
                "真实8项新事实未精确合并或重复commit新增事实");
            evidence["actual_draft_verified"] = true; evidence["actual_staged_facts"] = 8;
            evidence["actual_original_facts"] = originalProject["facts"].toArray().size();
            evidence["actual_final_facts"] = project["facts"].toArray().size(); evidence["invalid_quote_rejected"] = true;
            evidence["fixture_sha256"] = QString::fromLatin1(QCryptographicHash::hash(readBytes(fixturePath), QCryptographicHash::Sha256).toHex());
        }
        writeBytes(appRoot + "/acceptance/facts-commit-verification.json", json(evidence, true));
    });
    {
        QTemporaryDir directory;
        Store data(directory.path());
        auto project = selectedFixture(data, data.create("自动制作当前像素闸门"));
        data.setStoryboardImagesPaused(false, "已有图文像素审查回归显式启用");
        const auto pid = id(project);
        const auto file = directory.path() + "/review.png";
        QImage pixels(64, 64, QImage::Format_RGB32);
        pixels.fill(QColor("#749377"));
        require(pixels.save(file), "像素闸门夹具保存失败");
        const auto media = data.ingest(pid, file, {{"kind", "image"}, {"width", 64}, {"height", 64}});
        Object asset{{"id", "BASE"}, {"title", "旧母板"}, {"kind", "character"}, {"description", "当前母板设定"},
            {"versions", Array{Object{{"id", "V1"}, {"media_id", media["id"]}}}}, {"adopted", "V1"}};
        const Object child{{"id", "CHILD"}, {"title", "状态变体"}, {"kind", "character"}, {"description", "依赖母板"},
            {"generation", Object{{"reference_asset_ids", Array{"BASE"}}}}, {"versions", Array{}}, {"adopted", ""}};
        Object shot{{"id", "SHOT"}, {"duration", 3}, {"intent", "观察当前动作"}, {"action", "抬眼"},
            {"camera", "固定中景"}, {"sound", "环境声"}, {"continuity", "站立"},
            {"geometry_prompt", "动作入点"}, {"asset_ids", Array{"BASE"}}, {"storyboard", media["id"]},
            {"imageReview", "旧便笺核对"}};
        project = patch(data, project, {{"assets", Array{asset, child}}, {"shots", Array{shot}}});
        Engine executor(data.root(), appRoot, skillRoot);
        executor.timer_.stop();
        auto assetReview = [&](const QString &status) {
            auto reviews = project["reviews"].toArray();
            reviews.append(Object{{"id", uid("review")}, {"kind", "asset"}, {"target", "BASE"},
                {"media_id", media["id"]}, {"media_sha256", media["sha256"]},
                {"design_basis", AssetReview::basis(project, asset)}, {"status", status}, {"coverage", "actual_image"},
                {"sources", Array{Object{{"media_id", media["id"]}, {"sha256", media["sha256"]}}}},
                {"evidence", "隔离夹具的当前图片观察"}});
            project = patch(data, project, {{"reviews", reviews}});
        };
        auto boardReview = [&](const QString &status, const QString &method) {
            auto reviews = project["reviews"].toArray();
            reviews.append(Object{{"id", uid("review")}, {"kind", "storyboard"}, {"target", "SHOT"},
                {"media_id", media["id"]}, {"media_sha256", media["sha256"]},
                {"design_basis", Store::storyboardBasis(project, shot)}, {"status", status}, {"method", method},
                {"evidence", "隔离夹具的几何图像观察"}});
            project = patch(data, project, {{"reviews", reviews}});
        };
        test("旧资产和文字分镜可读但自动制作必须补当前像素审查", [&] {
            data.requireStoryboardReviews(project, Array{"SHOT"});
            QString error;
            try { data.requireAutomaticProduction(project, "SHOT", "video", Array{"SHOT"}); }
            catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
            require(error.contains("inspect_image") && error.contains("BASE") && error.contains(media["id"].toString()),
                    "自动制作仍沿用无审查的旧资产或缺少可执行修复指引");
        });
        test("明确人工资产选择保留手动能力且自动制作继续核实际QC", [&] {
            auto manual = asset;
            manual["selection"] = Object{{"actor", "user_interface"}, {"media_id", media["id"]},
                {"design_basis", AssetReview::basis(project, asset)}};
            AssetReview::requireForProduction(data, project, manual, media);
            rejected([&] { AssetReview::requireForProduction(data, project, manual, media, true); });
        });
        test("自动变体和分镜在排产前核母板且worker提交前再次核验", [&] {
            const auto count = data.jobs(pid).size();
            rejected([&] { executor.enqueueGeneration(data, pid, "CHILD", "asset", true); });
            rejected([&] { executor.enqueueGeneration(data, pid, "SHOT", "storyboard", true); });
            require(data.jobs(pid).size() == count, "缺母板QC仍创建付费制作任务");
            Object queued{{"project", pid}, {"payload", Object{{"plan", Object{{"automatic_director", true},
                {"purpose", "asset"}, {"media_type", "image"}, {"target_id", "CHILD"}}}}}};
            QString error;
            try { executor.generate(data, queued, {}, {}); }
            catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
            require(error.contains("inspect_image") && !queued["submitted"].toBool(),
                    "worker未在真实提交之前复查自动任务母板");
        });
        test("自动视频不接受旧文字便笺或缺少分镜的免审路径", [&] {
            assetReview("passed");
            rejected([&] { data.requireAutomaticProduction(project, "SHOT", "video", Array{"SHOT"}); });
            auto missing = project;
            auto empty = shot;
            empty["storyboard"] = "";
            missing["shots"] = Array{empty};
            data.requireStoryboardReviews(missing, Array{"SHOT"});
            rejected([&] { data.requireAutomaticProduction(missing, "SHOT", "video", Array{"SHOT"}); });
            rejected([&] { data.requireAutomaticProduction(project, "node", "video"); });
        });
        test("自动视频仅接受当前SHA与设计绑定的实际分镜记录", [&] {
            boardReview("passed", "");
            rejected([&] { data.requireAutomaticProduction(project, "SHOT", "video", Array{"SHOT"}); });
            boardReview("passed", "direct_pixel_review");
            data.requireAutomaticProduction(project, "SHOT", "video", Array{"SHOT"});
            auto changed = project;
            auto updated = shot;
            updated["geometry_prompt"] = "新的取景";
            changed["shots"] = Array{updated};
            rejected([&] { data.requireAutomaticProduction(changed, "SHOT", "video", Array{"SHOT"}); });
            const auto path = data.mediaPath(media["id"].toString(), pid);
            const auto original = readBytes(path);
            writeBytes(path, "different pixels");
            rejected([&] { data.requireAutomaticProduction(project, "SHOT", "video", Array{"SHOT"}); });
            writeBytes(path, original);
        });
        test("仅当前候选全部真实QC失败时允许同导演任务新候选", [&] {
            Object completed{{"status", "succeeded"}, {"result", Object{{"media", Array{media}}}}};
            require(!Engine::failedGenerationCandidate(data, pid, completed, "BASE", "asset"), "合格候选允许重复生成");
            assetReview("failed");
            require(Engine::failedGenerationCandidate(data, pid, completed, "BASE", "asset"), "明确失败候选无法定向重生");
            completed["status"] = "unknown";
            require(!Engine::failedGenerationCandidate(data, pid, completed, "BASE", "asset"), "未知任务被当作可重投失败");
            completed["status"] = "succeeded";
            require(!Engine::failedGenerationCandidate(data, pid, completed, "SHOT", "video"), "视频完成去重被放开");
            asset["description"] = "改过设计后的候选";
            project = patch(data, project, {{"assets", Array{asset, child}}});
            require(!Engine::failedGenerationCandidate(data, pid, completed, "BASE", "asset"), "旧basis的失败被用于新设计重投");
        });
        test("同导演活动未知和合格任务去重而明确失败候选产生新原请求", [&] {
            const auto toolsRoot = directory.path() + "/app";
            const Object model{{"id", "fixture-image"}, {"name", "隔离图像模型"}, {"output", "image"},
                {"configured", true}, {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 1},
                {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
                {"default_for", Array{"asset"}}, {"formats", Array{"provider"}},
                {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
#if FBWX_DEVELOPER_BUILD
            writeBytes(toolsRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{model}}})));
#endif
            data.setSetting("canvas-session", {{"identity_epoch", "repair-fixture"}, {"account_id", "repair-owner"}});
            data.setSetting("desktop-media-catalog", {{"models", Array{model}}, {"at", nowSeconds()}, {"identity_epoch", "repair-fixture"}});
            Engine producer(data.root(), toolsRoot, skillRoot);
            producer.timer_.stop();
            auto director = data.enqueue(pid, "agent", {{"text", "修复实际失败的候选"}});
            auto original = producer.enqueueGeneration(data, pid, "BASE", "asset", true);
            original["origin_agent_job"] = director["id"];
            const Object args{{"target_id", "BASE"}, {"purpose", "asset"}};
            const auto before = data.jobs(pid).size();
            for (const auto &status : {"queued", "running", "unknown"}) {
                original["status"] = status;
                data.putJob(original);
                require(producer.callTool(data, pid, "enqueue_generation", args, director)["id"] == original["id"],
                        "活动或未知任务重复提交");
            }
            original["status"] = "succeeded";
            original["result"] = Object{{"media", Array{media}}};
            data.putJob(original);
            assetReview("passed");
            require(producer.callTool(data, pid, "enqueue_generation", args, director)["id"] == original["id"] &&
                        data.jobs(pid).size() == before, "合格候选被重复生成");
            assetReview("failed");
            const auto fresh = producer.callTool(data, pid, "enqueue_generation", args, director);
            const auto created = data.job(fresh["id"].toString());
            require(fresh["id"] != original["id"] && created["payload"].toObject()["plan"].toObject()["automatic_director"].toBool() &&
                        data.jobs(pid).size() == before + 1 && !created["submitted"].toBool(), "明确QC失败未建立一次新的候选请求");
#if !FBWX_DEVELOPER_BUILD
            require(created["payload"].toObject()["protected_media"].toObject()["request_id"] !=
                        original["payload"].toObject()["protected_media"].toObject()["request_id"], "新候选复用了旧服务请求键");
#endif
            require(producer.callTool(data, pid, "enqueue_generation", args, director)["id"] == fresh["id"] &&
                        data.jobs(pid).size() == before + 1, "修复任务再次调用没有复用新活动候选");
            auto terminal = created;
            terminal["status"] = "succeeded"; terminal["result"] = Object{{"media", Array{media}}}; data.putJob(terminal);
            assetReview("failed");
            asset["description"] = "保留全身与已正确的身体，只修正脸部局部";
            asset["generation"] = Object{{"reference_media_ids", Array{media["id"]}}, {"aspect_ratio", "1:1"}};
            project = patch(data, project, {{"assets", Array{asset, child}}});
            require(AssetReview::state(project, asset, media)["status"] == "stale", "定义改变后未保留旧失败的过期状态");
            const Object batchArgs{{"asset_ids", Array{"BASE"}}};
            const auto batch = producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director);
            require(batch["failures"].toArray().isEmpty() && batch["jobs"].toArray().size() == 1, "新定义没有通过正常批次入口入队");
            const auto revisedId = batch["jobs"].toArray().first().toObject()["id"].toString();
            auto revised = data.job(revisedId);
            const auto revisedPlan = revised["payload"].toObject()["plan"].toObject();
            require(revisedId != fresh["id"].toString() && data.jobs(pid).size() == before + 2 &&
                revisedPlan["prompt"].toString().contains("保留全身") && revisedPlan["references"].toArray().size() == 1 &&
                revisedPlan["references"].toArray().first().toObject()["media"].toObject()["id"] == media["id"] &&
                project["assets"].toArray().first().toObject()["adopted"] == "V1",
                "旧stale失败吞掉新请求、局部参考丢失或强制采用失败图片");
            require(producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director)["jobs"].toArray().first().toObject()["id"] == revisedId,
                    "新计划再次入队没有复用其活动任务");
            asset["description"] = "保留全身，只修脸部并保持发型";
            project = patch(data, project, {{"assets", Array{asset, child}}});
            for (const auto &status : {"queued", "unknown"}) {
                revised["status"] = status; data.putJob(revised);
                require(producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director)["jobs"].toArray().first().toObject()["id"] == revisedId &&
                    data.jobs(pid).size() == before + 2, "计划变化导致活动或未知请求被盲目重投");
            }
            revised["status"] = "succeeded"; revised["result"] = Object{{"media", Array{media}}}; data.putJob(revised);
            const auto nextBatch = producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director);
            auto latest = data.job(nextBatch["jobs"].toArray().first().toObject()["id"].toString());
            require(latest["id"] != revisedId && data.jobs(pid).size() == before + 3, "实际新提示仍复用终结旧任务");
            latest["status"] = "succeeded"; latest["result"] = Object{{"media", Array{media}}}; data.putJob(latest);
            assetReview("passed");
            require(producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director)["jobs"].toArray().first().toObject()["id"] == latest["id"],
                    "同计划已合格候选没有保持去重");
            auto replacementModel = model; replacementModel["id"] = "fixture-image-v2";
#if FBWX_DEVELOPER_BUILD
            writeBytes(toolsRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{replacementModel}}})));
#endif
            data.setSetting("desktop-media-catalog", {{"models", Array{replacementModel}}, {"identity_epoch", "repair-fixture"}});
            const auto rerouted = producer.callTool(data, pid, "enqueue_asset_batch", batchArgs, director);
            const auto routed = data.job(rerouted["jobs"].toArray().first().toObject()["id"].toString());
            require(routed["id"] != latest["id"] && routed["payload"].toObject()["plan"].toObject()["model_route"] == "fixture-image-v2",
                    "实际模型线路变化仍复用旧生成任务");
        });
    }
    {
        QTemporaryDir directory;
        Store data(directory.path());
        auto project = selectedFixture(data, data.create("保序局部导演修改"));
        const auto pid = id(project);
        const Object first{{"id", "Z"}, {"duration", 1}, {"scene_id", "SC1"}, {"title", "首镜"}, {"camera", "固定"}};
        const Object middle{{"id", "B"}, {"duration", 2}, {"scene_id", "SC1"}, {"title", "第二镜"}};
        const Object last{{"id", "A"}, {"duration", 3}, {"scene_id", "SC2"}, {"title", "第三镜"}, {"geometry_prompt", "原入点"}};
        const Object fact{{"id", "USER"}, {"kind", "confirmed_decision"}, {"text", "保留原台词"}};
        const Object clip{{"id", "TITLE"}, {"track", "subtitle"}, {"start", 0}, {"in", 0}, {"out", 1},
            {"shot_id", "Z"}, {"text", "旧字幕"}};
        project = patch(data, project, {{"shots", Array{first, middle, last}},
            {"scenes", Array{Object{{"id", "SC1"}, {"title", "原场次"}}, Object{{"id", "SC2"}}}},
            {"timeline", Array{clip}}, {"facts", Array{fact}}});
        Engine executor(data.root(), appRoot, skillRoot);
        executor.timer_.stop();
        Object caller{{"payload", Object{{"actor", "codex"}}}};
        auto save = [&](const Object &changes, bool merge = true) {
            executor.callTool(data, pid, "save_direction", {{"revision", project["revision"]},
                {"patch", changes}, {"merge_arrays", merge}, {"note", "保序部分字段回归"}}, caller);
            project = data.get(pid);
        };
        test("保序部分修改即使先传末镜也保持原镜序及未修改字段", [&] {
            save({{"shots", Array{Object{{"id", "A"}, {"geometry_prompt", "新入点"}},
                Object{{"id", "Z"}, {"action", "新动作"}}}}});
            const auto shots = project["shots"].toArray();
            require(shots.size() == 3 && shots[0].toObject()["id"] == "Z" && shots[1].toObject() == middle &&
                shots[2].toObject()["id"] == "A" && shots[0].toObject()["camera"] == "固定" &&
                shots[2].toObject()["duration"] == 3 && shots[2].toObject()["title"] == "第三镜" &&
                project["facts"].toArray() == Array{fact}, "部分字段修改重排镜头、丢字段或改写用户决定");
        });
        test("场次时间轴同编号保序合并且新增编号仅追加", [&] {
            save({{"scenes", Array{Object{{"id", "SC1"}, {"location", "新地点"}}, Object{{"id", "SC3"}}}},
                {"timeline", Array{Object{{"id", "TITLE"}, {"text", "新字幕"}}}},
                {"shots", Array{Object{{"id", "NEW"}, {"duration", 1}, {"scene_id", "SC3"}}}}});
            const auto scenes = project["scenes"].toArray();
            const auto timeline = project["timeline"].toArray();
            require(scenes.size() == 3 && scenes[0].toObject()["title"] == "原场次" &&
                scenes[0].toObject()["location"] == "新地点" && scenes.last().toObject()["id"] == "SC3" &&
                timeline.size() == 1 && timeline[0].toObject()["shot_id"] == "Z" && timeline[0].toObject()["out"] == 1 &&
                project["shots"].toArray().last().toObject()["id"] == "NEW", "局部合并丢失原字段或新编号插入原序列");
        });
        test("保序模式拒绝重复编号无效结构与旧CAS且失败不改项目", [&] {
            const auto before = project;
            for (const auto &field : {"scenes", "shots", "timeline"}) {
                rejected([&] { save({{field, Array{Object{{"id", "DUP"}}, Object{{"id", "DUP"}}}}}); });
                rejected([&] { save({{field, "invalid"}}); });
                rejected([&] { save({{field, Array{Object{{"title", "缺编号"}}}}}); });
            }
            rejected([&] { executor.callTool(data, pid, "save_direction", {{"revision", project["revision"].toInt() - 1},
                {"merge_arrays", true}, {"patch", Object{{"shots", Array{Object{{"id", "A"}, {"title", "旧请求"}}}}}}, {"note", "旧CAS"}}, caller); });
            require(data.get(pid) == before, "无效合并或旧版本覆盖了项目");
        });
        test("保序模式仍原子保护已确认事实且空数组保留既有条目", [&] {
            const auto before = project;
            rejected([&] { save({{"facts", Array{Object{{"id", "USER"}, {"text", "改掉原台词"}}}},
                {"shots", Array{Object{{"id", "A"}, {"title", "不应落盘"}}}}}); });
            require(data.get(pid) == before, "保序合并绕过用户事实保护或出现半笔修改");
            save({{"shots", Array{}}, {"scenes", Array{}}, {"timeline", Array{}}});
            require(project["shots"] == before["shots"] && project["scenes"] == before["scenes"] &&
                project["timeline"] == before["timeline"], "保序空列表删除了当前产物");
        });
        test("默认完整替换保留明确重排和删除的原行为", [&] {
            const auto current = project["shots"].toArray();
            const Array replacement{current[2], current[0], current[3]};
            executor.callTool(data, pid, "save_direction", {{"revision", project["revision"]},
                {"patch", Object{{"shots", replacement}}}, {"note", "明确整组重排并删除第二镜"}}, caller);
            project = data.get(pid);
            require(project["shots"].toArray() == replacement && project["facts"].toArray() == Array{fact},
                    "默认替换被暗改为合并或编号排序");
        });
    }
#if FBWX_DEVELOPER_BUILD
    {
        QTemporaryDir draftDirectory;
        Store draftStore(draftDirectory.path());
        Engine executor(draftDirectory.path(), appRoot, skillRoot);
        executor.timer_.stop();
        auto project = draftStore.create("长镜表暂存回归");
        project = ModelSelection::choose(draftStore, id(project), project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        auto spec = project["spec"].toObject();
        spec["targetDuration"] = 75;
        Array originalShots;
        for (int i = 1; i <= 19; ++i)
            originalShots.append(Object{{"id", QString("S%1").arg(i, 2, 10, QChar('0'))}, {"duration", 75. / 19}});
        const Object originalClip{{"id", "CAPTION"}, {"track", "subtitle"}, {"start", 0},
            {"in", 0}, {"out", 1}, {"shot_id", "S19"}, {"text", "保留字幕"}};
        project = patch(draftStore, project, {{"shots", originalShots}, {"spec", spec}, {"timeline", Array{originalClip}}});
        const auto pid = id(project);
        Object job;
        readModelRules(executor, draftStore, pid, job);
        auto call = [&](const QString &name, const Object &args) { return executor.callTool(draftStore, pid, name, args, job); };
        Object staged;
        test("长镜表分批暂存和重试保持项目完整", [&] {
            Array batch;
            for (int i = 1; i <= 3; ++i)
                batch.append(Object{{"id", QString("N%1").arg(i, 2, 10, QChar('0'))}, {"duration", 2.5}});
            const Object args{{"draft_id", "multi"}, {"revision", project["revision"]}, {"draft_revision", 0},
                {"patch", Object{{"shots", batch}}}, {"expected_counts", Object{{"shots", 30}}},
                {"expected_duration", 75}, {"note", "30镜整组提交"}};
            staged = call("stage_direction", args);
            require(staged["counts"].toObject()["shots"] == 3 && call("stage_direction", args) == staged &&
                draftStore.get(pid) == project, "暂存或重试修改了当前镜表");
        });
        test("暂存未齐时拒绝提交并保留进度", [&] {
            rejected([&] { call("commit_direction", {{"draft_id", "multi"}, {"draft_revision", staged["draft_revision"]}}); });
            require(draftStore.get(pid) == project && draftStore.directionDraft(pid, "multi")["status"] == "draft", "不完整暂存污染项目");
        });
        test("暂存条目按编号合并并支持恢复分页", [&] {
            staged = call("stage_direction", {{"draft_id", "multi"}, {"revision", project["revision"]},
                {"draft_revision", staged["draft_revision"]}, {"patch", Object{{"shots", Array{Object{{"id", "N01"}, {"title", "新机位"}}}}}}});
            const auto page = call("read_direction_draft", {{"draft_id", "multi"}, {"field", "shots"}, {"limit", 1}});
            require(staged["counts"].toObject()["shots"] == 3 && page["next_offset"] == 1 &&
                page["shots"].toArray().first().toObject()["duration"] == 2.5, "暂存合并丢字段或重复条目");
        });
        test("完整镜表与关联时间轴一笔校验提交", [&] {
            for (int start = 4; start <= 30; start += 3) {
                Array batch;
                for (int i = start; i < start + 3; ++i)
                    batch.append(Object{{"id", QString("N%1").arg(i, 2, 10, QChar('0'))}, {"duration", 2.5}});
                staged = call("stage_direction", {{"draft_id", "multi"}, {"revision", project["revision"]},
                    {"draft_revision", staged["draft_revision"]}, {"patch", Object{{"shots", batch}}}});
            }
            rejected([&] { call("commit_direction", {{"draft_id", "multi"}, {"draft_revision", staged["draft_revision"]}}); });
            require(draftStore.get(pid) == project, "悬空时间轴引用未回滚");
            auto clip = originalClip;
            clip["shot_id"] = "N30";
            staged = call("stage_direction", {{"draft_id", "multi"}, {"revision", project["revision"]},
                {"draft_revision", staged["draft_revision"]}, {"patch", Object{{"timeline", Array{clip}}, {"bible", Object{{"multicam", "完成"}}}}}});
            const auto saved = call("commit_direction", {{"draft_id", "multi"}, {"draft_revision", staged["draft_revision"]}});
            require(saved["shot_count"] == 30 && saved["shot_duration"] == 75 && saved["revision"].toInt() == project["revision"].toInt() + 1 &&
                draftStore.get(pid)["timeline"].toArray().first().toObject()["shot_id"] == "N30", "整组提交结果不正确");
            project = draftStore.get(pid);
        });
        test("暂存提交重试幂等且拒绝旧暂存版本", [&] {
            const auto historySize = draftStore.history(pid).size();
            call("commit_direction", {{"draft_id", "multi"}, {"draft_revision", staged["draft_revision"]}});
            rejected([&] { call("commit_direction", {{"draft_id", "multi"}, {"draft_revision", staged["draft_revision"].toInt() - 1}}); });
            require(draftStore.history(pid).size() == historySize && draftStore.get(pid) == project, "重复提交增加了历史版本");
        });
        test("暂存提交拒绝覆盖并发项目修改", [&] {
            const auto pending = call("stage_direction", {{"draft_id", "concurrent"}, {"revision", project["revision"]},
                {"draft_revision", 0}, {"patch", Object{{"analysis", Object{{"structure", "草稿"}}}}}});
            project = patch(draftStore, project, {{"title", "用户手工修改"}});
            rejected([&] { call("commit_direction", {{"draft_id", "concurrent"}, {"draft_revision", pending["draft_revision"]}}); });
            require(draftStore.get(pid) == project && draftStore.directionDraft(pid, "concurrent")["status"] == "draft", "并发修改被覆盖或草稿丢失");
        });
        test("暂存拒绝重复条目和无效结构并整批回滚", [&] {
            const Object first{{"id", "N01"}, {"duration", 1}};
            const QList<Object> invalid{{{"shots", Array{first, first}}}, {{"shots", "invalid"}}, {{"source", "覆盖"}}};
            for (const auto &change : invalid)
                rejected([&] { call("stage_direction", {{"draft_id", "invalid"}, {"revision", project["revision"]},
                    {"draft_revision", 0}, {"patch", change}}); });
            require(draftStore.directionDraft(pid, "invalid").isEmpty() && draftStore.get(pid) == project, "无效暂存留下了半笔数据");
        });
        test("导演工具按原任务恢复且重试幂等", [&] {
            auto submitted = draftStore.enqueue(pid, "generation", {{"plan", Object{{"purpose", "video"}}}});
            submitted["status"] = "unknown";
            submitted["submitted"] = true;
            submitted["external_id"] = "existing-provider-task";
            draftStore.putJob(submitted);
            const auto count = draftStore.jobs(pid).size();
            const Object args{{"job_id", submitted["id"]}};
            call("resume_generation_job", args);
            call("resume_generation_job", args);
            const auto actual = draftStore.job(id(submitted));
            require(actual["status"] == "queued" && actual["external_id"] == submitted["external_id"] &&
                actual["submitted"].toBool() && draftStore.jobs(pid).size() == count, "恢复任务发生了重新提交或新增任务");
            auto preflight = draftStore.enqueue(pid, "generation", {{"plan", Object{{"purpose", "asset"}}}});
            preflight["status"] = "failed";
            draftStore.putJob(preflight);
            const auto originalCount = draftStore.jobs(pid).size();
            const Object preflightArgs{{"job_id", preflight["id"]}};
            call("resume_generation_job", preflightArgs);
            call("resume_generation_job", preflightArgs);
            const auto recovered = draftStore.job(id(preflight));
            require(recovered["status"] == "queued" && recovered["payload"] == preflight["payload"] &&
                draftStore.jobs(pid).size() == originalCount, "未提交失败未沿原计划幂等恢复");
            auto attempted = draftStore.enqueue(pid, "generation", {{"plan", Object{{"purpose", "asset"}}}});
            attempted["status"] = "failed";
            attempted["protected_media_attempted"] = true;
            draftStore.putJob(attempted);
            rejected([&] { call("resume_generation_job", {{"job_id", attempted["id"]}}); });
            require(draftStore.job(id(attempted))["status"] == "failed", "尝试过提交的任务被误当作未提交");
            const auto other = draftStore.create("另一个项目");
            const auto foreign = draftStore.enqueue(id(other), "generation", {});
            rejected([&] { call("resume_generation_job", {{"job_id", foreign["id"]}}); });
        });
    }
    test("Wan3 画布请求支持分组别名、旧字段及真实节点并可实际编译排产", [&] {
        QTemporaryDir queueDirectory, appDirectory;
        Store queueStore(queueDirectory.path());
        writeBytes(appDirectory.path() + "/local-config/wan.dpapi", "fixture-only-not-used-for-network");
        Engine executor(queueDirectory.path(), appDirectory.path(), skillRoot);
        executor.timer_.stop();
        auto project = queueStore.create("Wan3 画布回归");
        project = selectedFixture(queueStore, project);
        const auto pid = id(project);
        auto bible = project["bible"].toObject();
        bible["generation_groups"] = Array{Object{{"id", "G01"}, {"video_canvas_node", "video_G01"}}};
        project = patch(queueStore, project, {{"bible", bible}});
        Object origin;
        auto call = [&](const QString &name, const Object &args) { return executor.callTool(queueStore, pid, name, args, origin); };
        call("upsert_canvas_node", {{"canvas_revision", 0}, {"node_id", "video_G01"}, {"type", "video"},
            {"data", Object{{"name", "开门段落"}, {"text", "人物推开门"}, {"provider_model", "sd25-15s"}, {"preset", "720p-9_16"},
                {"seconds", 15}, {"generation_mode", "reference"}}}});
        const auto medium = queueStore.ingest(pid, store.mediaPath(id(m)), m);
        auto state = queueStore.canvas(pid);
        call("attach_canvas_media", {{"canvas_revision", state["revision"]}, {"node_id", "master"}, {"media_id", medium["id"]}});
        state = queueStore.canvas(pid);
        call("connect_canvas_nodes", {{"canvas_revision", state["revision"]}, {"source", "master"}, {"target", "video_G01"}, {"role", "subject"}});
        const QString prompt = "【核心任务】\n生成15秒竖屏开门段落。参考图1保持身份。\n【情节概要】\n1. 人物推开门。";
        rejected([&] { call("save_wan3_prompt", {{"target_id", "G01"}, {"prompt", prompt}}); });
        call("read_wan3_skill", {});
        auto receipt = call("save_wan3_prompt", {{"target_id", "G01"}, {"prompt", prompt}});
        require(receipt["target_type"] == "canvas_video" && receipt["node_id"] == "video_G01" && receipt["prompt_saved"].toBool(), "分组别名未保存到实际视频节点");
        const auto revision = receipt["canvas_revision"];
        receipt = call("save_wan3_prompt", {{"shot_id", "video_G01"}, {"prompt", prompt}});
        require(receipt["canvas_revision"] == revision && CanvasCore::node(queueStore.canvas(pid)["document"].toObject(), "video_G01")["data"].toObject()["provider_model"] == "sd25-15s", "旧字段不兼容、重复保存增版或意外切换生成入口");
        queueStore.setSetting("wan-api", {{"enabled", true}, {"aspect_ratio", "16:9"}, {"resolution", "720p"}});
        call("upsert_canvas_node", {{"canvas_revision", revision}, {"node_id", "video_G01"}, {"type", "video"},
            {"data", Object{{"provider_model", "director-video"}, {"preset", "9:16"}}}});
        const auto plan = executor.prepareCanvas(queueStore, pid, "video_G01");
        require(plan["prompt"] == prompt && plan["references"].toArray().size() == 1 && plan["prompt_format"] == "wan3" &&
            plan["output_name"] == "开门段落", "模型切换后的正文、参考或人类可读结果名称不一致");
        const auto prepared = call("prepare_canvas_generation", {{"node_id", "video_G01"}});
        const auto reference = prepared["ordered_references"].toArray().first().toObject();
        require(prepared["prompt"] == prompt && reference["slot"] == 1 && reference["media_id"] == medium["id"] &&
            reference["sha256"] == medium["sha256"] && reference["role"] == "subject" &&
            !reference.contains("file") && !reference.contains("source_url") && prepared["content_review"] == "unverified",
            "实际准备回执丢失参考顺序职责或泄露传输配置");
        auto job = executor.enqueueCanvas(queueStore, pid, "video_G01");
        require(job["payload"].toObject()["plan"].toObject()["prompt"] == prompt &&
            job["payload"].toObject()["wan_api"].toObject()["aspect_ratio"] == "9:16" && !job["submitted"].toBool(), "实际排产丢失正文或画幅");
        job["status"] = "cancelled";
        queueStore.putJob(job);
        state = queueStore.canvas(pid);
        call("upsert_canvas_node", {{"canvas_revision", state["revision"]}, {"node_id", "video_G01"}, {"type", "video"}, {"data", Object{{"text", "已经改变的输入"}}}});
        rejected([&] { executor.prepareCanvas(queueStore, pid, "video_G01"); });
        call("save_wan3_prompt", {{"target_id", "video_G01"}, {"prompt", prompt}});
        state = queueStore.canvas(pid);
        call("upsert_canvas_node", {{"canvas_revision", state["revision"]}, {"node_id", "video_G01"}, {"type", "video"}, {"data", Object{{"seconds", 1.5}}}});
        rejected([&] { executor.prepareCanvas(queueStore, pid, "video_G01"); });
        rejected([&] { call("save_wan3_prompt", {{"target_id", "missing"}, {"prompt", prompt}}); });
    });
    test("批量视频排产逐项回执、重复复用与重试保留旧任务", [&] {
        QTemporaryDir directory;
        Store queueStore(directory.path());
        auto project = queueStore.create("视频批量排产回归");
        project = selectedFixture(queueStore, project);
        const auto pid = id(project);
        queueStore.setSetting("generation", {{"base_url", "http://127.0.0.1:1"}, {"workflow", Object{}}});
        Engine executor(directory.path(), appRoot, skillRoot);
        executor.timer_.stop();
        Object origin;
        for (int i = 1; i <= 2; ++i) {
            executor.callTool(queueStore, pid, "upsert_canvas_node",
                {{"canvas_revision", queueStore.canvas(pid)["revision"].toInt(0)}, {"node_id", QString("video_G0%1").arg(i)},
                 {"type", "video"}, {"data", Object{{"text", "本地视频输入"}, {"provider_model", "comfy-video"},
                     {"seconds", 1}, {"generation_mode", "text"}}}}, origin);
        }
        const auto prepared = executor.callTool(queueStore, pid, "prepare_canvas_generation", {{"node_id", "video_G01"}}, origin);
        require(prepared["prompt"] == "本地视频输入" && prepared["ordered_references"].toArray().isEmpty() &&
            prepared["input_ready"].toBool() && prepared["content_review"] == "unverified" &&
            prepared["scope"] == "prepared_input" && !prepared["input_hash"].toString().isEmpty() &&
            !prepared.contains("provider_plan") && !prepared.contains("credential") && !prepared.contains("base_url"),
            "输入准备未给出正文版本或错误签核内容及输出私有配置");
        const auto result = executor.enqueueCanvasBatch(queueStore, pid, {"video_G01", "video_G02", "video_G01", "missing"});
        require(result["queued"] == 2 && result["rejected"] == 1 && result["items"].toArray().size() == 3,
            "批量任务丢失逐项结果或重复排产");
        const auto repeated = executor.enqueueCanvasBatch(queueStore, pid, {"video_G01", "video_G02"});
        require(repeated["queued"] == 0 && repeated["reused"] == 2 && queueStore.jobs(pid).size() == 2,
            "重试批次新建了重复活动任务");
        const auto toolResult = executor.callTool(queueStore, pid, "enqueue_canvas_batch",
            {{"node_ids", Array{"video_G01", "video_G02"}}}, origin);
        require(toolResult["reused"] == 2 && toolResult["items"].toArray().first().toObject().contains("job_id"),
            "聊天批量排产工具缺少逐项原任务回执");
        const auto firstId = result["items"].toArray().first().toObject()["job_id"].toString();
        executor.cancel(firstId);
        const auto retried = executor.retryGeneration(firstId);
        require(queueStore.job(firstId)["status"] == "cancelled" && retried["retry_of"] == firstId &&
            retried["id"] != firstId && isVideoGeneration(retried), "重试覆盖原记录或丢失视频类型");
        auto uncertain = retried;
        uncertain["submitted"] = true;
        uncertain["status"] = "unknown";
        queueStore.putJob(uncertain);
        rejected([&] { executor.retryGeneration(id(uncertain)); });
    });
    test("视频排产继承项目竖屏规格及快照", [&] {
        QTemporaryDir queueDirectory, appDirectory;
        Store queueStore(queueDirectory.path());
        writeBytes(appDirectory.path() + "/local-config/wan.dpapi", "fixture-only-not-used-for-network");
        Engine queueEngine(queueDirectory.path(), appDirectory.path(), skillRoot);
        queueEngine.timer_.stop();
        int directionCalls = 0;
        bool reviewUnavailable = false;
        queueEngine.directionTransport_ = [&](const Object &request) {
            ++directionCalls;
            if (reviewUnavailable) throw Failure("fixture direction service unavailable");
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto input = QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject();
            const auto required = DirectionReview::requirements(input);
            Array checks;
            for (const auto &key : required.keys()) checks.append(Object{{"check_id", key}, {"status", "passed"},
                {"observed", "隔离排产协议夹具"}, {"evidence", "合成开门镜头，协议通过仅用于排产规格回归"}, {"repair", ""},
                {"grounding", Object{{"classification", "supported"}, {"references", Array{Object{{"path", "/shot_ids"}, {"quote", QString::fromUtf8(json(input["shot_ids"]))}}}}}}});
            return json(Object{{"choices", Array{Object{{"finish_reason", "stop"}, {"message", Object{{"content",
                QString::fromUtf8(json(Object{{"checks", checks}, {"evidence", "隔离协议夹具"}}))}}}}}}});
        };
        auto project = queueStore.create("竖屏排产验证");
        project = selectedFixture(queueStore, project);
        const auto media = queueStore.ingest(id(project), store.mediaPath(id(m)), m);
        auto shot = p["shots"].toArray().first().toObject();
        shot["asset_ids"] = Array{};
        shot["scene_id"] = "";
        shot["storyboard"] = media["id"];
        shot["imageReview"] = "本地合成测试图核验";
        auto spec = project["spec"].toObject();
        spec["width"] = 720;
        spec["height"] = 1280;
        spec["targetDuration"] = 75;
        project = patch(queueStore, project, {{"spec", spec}, {"shots", Array{shot}}});
        queueStore.setSetting("wan-api", {{"enabled", true}, {"aspect_ratio", "16:9"}, {"resolution", "720p"}});
        Object job;
        queueEngine.callTool(queueStore, id(project), "read_wan3_skill", {}, job);
        queueEngine.callTool(queueStore, id(project), "save_wan3_prompt",
                             {{"shot_id", shot["id"]}, {"prompt", "【核心任务】\n生成已确认镜头。\n【情节概要】\n人物开门。"}}, job);
        auto queued = queueEngine.enqueueGeneration(queueStore, id(project), id(shot), "video");
        test("GUI视频入队仅保存设计快照且不调用网络审查", [&] {
            require(directionCalls == 0 && queued["payload"].toObject()["plan"].toObject()["direction_review"].toObject().contains("queued_design_basis"),
                    "GUI入队触发阻塞网络审查或未保存设计快照");
        });
        const auto payload = queued["payload"].toObject();
        require(payload["wan_api"].toObject()["aspect_ratio"] == "9:16" &&
                    payload["plan"].toObject()["project_spec"] == spec && !queued["submitted"].toBool(),
                "视频排产沿用了全局横屏默认值或丢失规格快照");
        test("视频worker在实际提交前执行未审设计，技术不可用不再阻塞", [&] {
            reviewUnavailable = true;
            QString message;
            try { queueEngine.generate(queueStore, queued, std::make_shared<std::atomic_bool>(false), [](const QString &) {}); }
            catch (const Failure &error) { message = QString::fromUtf8(error.what()); }
            require(!message.contains("导演设计有待核项") && directionCalls == 1,
                    "worker未检查当前设计或仍用技术故障阻塞提交");
        });
        test("审查返回后较新pending在付费边界阻止旧通过", [&] {
            reviewUnavailable = false;
            require(queueEngine.inspectDirection(queueStore, id(project), Array{shot["id"]})["status"] == "passed", "显式新检查未完成");
            bool blocked = false;
            auto interleave = [&](const QString &message) {
                if (!message.startsWith("设计审查已完成")) return;
                const auto current = queueStore.get(id(project));
                auto reviews = current["reviews"].toArray();
                auto pending = DirectionReview::verdict(DirectionReview::input(current, Array{shot["id"]}), {});
                pending["kind"] = "direction"; pending["id"] = uid("review"); pending["phase"] = "running";
                reviews.append(pending);
                queueStore.save(id(project), current["revision"].toInt(), {{"reviews", reviews}}, "交错独立重审");
            };
            try { queueEngine.generate(queueStore, queued, std::make_shared<std::atomic_bool>(false), interleave); }
            catch (const Failure &error) { blocked = QString::fromUtf8(error.what()).contains("当前导演设计审查已更新"); }
            require(blocked && directionCalls == 3 && !queued["submitted"].toBool(), "较新重审未在实际提交前阻止旧通过");
        });
        queued["status"] = "cancelled";
        queueStore.putJob(queued);
    });
#endif
    test("并发入队保留一个活动生成任务", [&] {
        QTemporaryDir directory;
        Store queueStore(directory.path());
        const auto pid = id(queueStore.create("并发入队回归"));
        auto enqueue = [&]() {
            try {
                Store connection(directory.path());
                connection.enqueue(pid, "generation", {{"plan", Object{{"target_id", "same"}, {"purpose", "canvas"}}}});
                return 1;
            } catch (const Failure &) {
                return 0;
            }
        };
        auto first = QtConcurrent::run(enqueue), second = QtConcurrent::run(enqueue);
        require(first.result() + second.result() == 1 && queueStore.jobs(pid).size() == 1,
            "并发请求重复建立活动任务");
    });
    test("重启恢复区分尚未提交与已提交生成", [&] {
        QTemporaryDir directory;
        Store queueStore(directory.path());
        const auto pid = id(queueStore.create("队列恢复回归"));
        auto draft = queueStore.enqueue(pid, "generation", {{"plan", Object{{"target_id", "draft"}}}});
        auto submitted = queueStore.enqueue(pid, "generation", {{"plan", Object{{"target_id", "submitted"}}}});
        draft["status"] = "running";
        submitted["status"] = "running";
        submitted["submitted"] = true;
        submitted["external_id"] = "original-task";
        queueStore.putJob(draft);
        queueStore.putJob(submitted);
        queueStore.recoverJobs();
        require(queueStore.job(id(draft))["status"] == "queued" && queueStore.job(id(submitted))["status"] == "unknown" &&
            queueStore.job(id(submitted))["external_id"] == "original-task", "重启恢复丢失原任务状态");
    });
    test("编辑导演设计使图文核验失效", [&] {
        auto shots = p["shots"].toArray();
        auto shot = shots.first().toObject();
        shot["camera"] = "特写";
        shots[0] = shot;
        p = patch(store, p, {{"shots", shots}});
        require(p["shots"].toArray().first().toObject()["imageReview"] == "", "旧核验未失效");
        require(p["shots"].toArray().first().toObject()["wan_prompt"].toString().isEmpty(),
                "设计更新后旧生成请求未失效");
    });
    test("核验缺项可追溯", [&] {
        auto plan = store.compile(id(p), "S01");
        require(!plan["missing"].toArray().isEmpty() && plan["status"] == "draft", "缺项未登记");
    });
    Object clip{{"id", "C01"},
                {"title", "图像片段"},
                {"media_id", m["id"]},
                {"shot_id", "S01"},
                {"track", "video"},
                {"start", 0},
                {"in", 0},
                {"out", 2},
                {"volume", 0}};
    test("图像与字幕时间轴兼容", [&] {
        p = patch(store, p,
                  {{"timeline", Array{clip, Object{{"id", "SUB01"},
                                                   {"track", "subtitle"},
                                                   {"text", "测试字幕"},
                                                   {"start", .25},
                                                   {"in", 0},
                                                   {"out", 1},
                                                   {"volume", 1}}}}});
    });
    test("画面重叠拒绝", [&] {
        auto second = clip;
        second["id"] = "C02";
        second["start"] = 1;
        rejected([&] { patch(store, p, {{"timeline", Array{clip, second}}}); });
    });
    test("声音轨道类型验证", [&] {
        auto c = clip;
        c["track"] = "music";
        rejected([&] { patch(store, p, {{"timeline", Array{c}}}); });
    });
    test("片段音量与淡出验证", [&] {
        auto c = clip;
        c["volume"] = 2;
        rejected([&] { patch(store, p, {{"timeline", Array{c}}}); });
        c["volume"] = 1;
        c["fadeOut"] = 3;
        rejected([&] { patch(store, p, {{"timeline", Array{c}}}); });
    });
    test("真实审查需要依据", [&] {
        rejected([&] {
            patch(store, p,
                  {{"reviews", Array{Object{{"id", "R01"}, {"kind", "visual"}, {"status", "passed"}}}}});
        });
    });
    {
        auto project = Store::freshProject("独立采用状态回归", "合成素材");
        Object media{{"id", "review-medium"}, {"kind", "video"}, {"audio", true}, {"sha256", "fixture-hash"}};
        auto record = [&](const QString &kind, const QString &status) {
            auto reviews = project["reviews"].toArray();
            reviews.append(Object{{"id", uid("review")}, {"media_id", media["id"]}, {"kind", kind},
                {"status", status}, {"contextHash", Store::contextHash(project)},
                {"evidence", "合成回归依据"}, {"media_sha256", media["sha256"]}});
            project["reviews"] = reviews;
        };
        test("生成与技术成功仍显示实际审查缺项", [&] {
            record("technical", "passed");
            const auto state = Store::reviewState(project, media);
            require(!state["ready"].toBool() && state["pending"].toArray().contains("visual") &&
                state["pending"].toArray().contains("listening") && state["pending"].toArray().contains("adoption"),
                "技术检查越过了内容或听检采用");
        });
        test("当前版本完整分项记录可采用", [&] {
            for (const auto &kind : {"visual", "motion", "normal_speed", "listening", "adoption"}) record(kind, "passed");
            require(Store::reviewState(project, media)["ready"].toBool(), "完整实际记录未能采用");
        });
        test("后续返修结论覆盖同维度历史通过", [&] {
            record("visual", "failed");
            const auto state = Store::reviewState(project, media);
            require(!state["ready"].toBool() && state["status"] == "needs_revision" &&
                Store::latestReview(project, "visual", media["id"].toString())["status"] == "failed",
                "历史通过覆盖了后续失败");
        });
        test("后续待核验结论清除旧通过的有效采用", [&] {
            record("visual", "unverified");
            require(!Store::reviewState(project, media)["ready"].toBool() &&
                Store::reviewState(project, media)["status"] == "pending", "后续待核验仍被旧通过放行");
            record("visual", "passed");
        });
        test("上下文变更与素材哈希变更使旧观察待复核", [&] {
            auto changed = project;
            changed["source"] = "修订后的合成来源";
            require(Store::latestReview(changed, "visual", media["id"].toString())["status"] == "stale" &&
                !Store::reviewState(changed, media)["ready"].toBool(), "上下文旧记录仍通过");
            auto replacement = media;
            replacement["sha256"] = "different-fixture";
            require(!Store::reviewState(project, replacement)["ready"].toBool(), "素材版本旧记录仍通过");
        });
        test("无声视频根据真实媒体能力核对听检范围", [&] {
            auto silent = media;
            silent["audio"] = false;
            record("listening", "unverified");
            const auto state = Store::reviewState(project, silent);
            require(state["ready"].toBool() && !state["dimensions"].toObject().contains("listening"),
                "无声视频要求不存在的声音验收");
        });
        test("旧审查记录兼容且场次与素材来源分别匹配", [&] {
            auto legacy = project;
            Array reviews;
            for (const auto &value : project["reviews"].toArray()) {
                auto review = value.toObject();
                review.remove("media_sha256");
                reviews.append(review);
            }
            legacy["reviews"] = reviews;
            auto targeted = Store::latestReview(legacy, "visual", media["id"].toString());
            targeted["target"] = "legacy-shot";
            reviews.append(targeted);
            legacy["reviews"] = reviews;
            require(Store::reviewState(legacy, media)["dimensions"].toObject()["visual"].toObject()["status"] == "passed" &&
                Store::latestReview(legacy, "visual", media["id"].toString())["target"] == "legacy-shot" &&
                Store::latestReview(legacy, "visual", "other-medium")["status"] == "unverified" &&
                Store::latestReview(legacy, "scene", {}, "other-scene")["status"] == "unverified",
                "旧记录或审查目标匹配错误");
        });
    }
#if FBWX_DEVELOPER_BUILD
    {
        QTemporaryDir directory;
        Store dataStore(directory.path());
        Engine executor(directory.path(), appRoot, skillRoot);
        executor.timer_.stop();
        auto project = dataStore.create("逐张分镜自动审查回归", "甲在左侧，乙在右侧。");
        dataStore.setStoryboardImagesPaused(false, "已有逐张分镜审查回归显式启用");
        project = selectedFixture(dataStore, project);
        const auto pid = id(project);
        const auto file = directory.path() + "/fixture.png";
        QImage pixels(320, 180, QImage::Format_RGB32);
        pixels.fill(QColor("#aa3322"));
        require(pixels.save(file), "合成审查图片保存失败");
        const auto medium = dataStore.ingest(pid, file, {{"kind", "image"}, {"width", 320}, {"height", 180}});
        Object shot{{"id", "SQA"}, {"title", "左右位置"}, {"duration", 3}, {"asset_ids", Array{}},
            {"intent", "甲乙关系"}, {"camera", "平视中景"}, {"action", "甲尚未伸手"},
            {"geometry_prompt", "冻结于伸手前，甲左乙右"}, {"sound", "现场声"}, {"continuity", "原位"},
            {"storyboard", medium["id"]}, {"imageReview", "旧文字核对"}};
        project = patch(dataStore, project, {{"shots", Array{shot}}});
        QString fixtureStatus = "passed";
        bool malformed = false, unavailable = false, inconsistent = false;
        int requests = 0;
        executor.visionTransport_ = [&](const Object &request) {
            ++requests;
            if (unavailable) throw Failure("合成视觉服务不可用");
            const auto content = request["messages"].toArray().last().toObject()["content"].toArray();
            const auto dataUrl = content[1].toObject()["image_url"].toObject()["url"].toString();
            const auto image = QImage::fromData(QByteArray::fromBase64(dataUrl.section(',', 1).toLatin1()));
            require(!image.isNull() && image.pixelColor(100, 100).red() > 150, "审查未发送真实图片");
            const auto criteria = content.first().toObject()["text"].toString();
            if (criteria.contains("独立观察阶段")) {
                require(!criteria.contains("冻结于伸手前"), "独立观察泄入预期状态");
                const Object visible{{"people", Array{"合成红色形体"}}, {"poses", Array{"手臂垂下"}},
                    {"props", Array{}}, {"camera", Array{"平视"}}, {"occlusions", Array{"形体完整"}}, {"uncertainties", Array{}}};
                return json(Object{{"choices", Array{Object{{"message", Object{{"content", malformed ? "看过" : QString::fromUtf8(json(Object{{"visible_facts", visible}}))}}}}}}});
            }
            require(criteria.contains("冻结于伸手前") && criteria.contains("合成红色形体"), "图文对照缺少设计或独立观察事实");
            const auto shape = QJsonDocument::fromJson(criteria.section("输出对象结构\n", 1).toUtf8()).object()["checks"].toObject();
            require(shape.contains("freeze_1"), "逐句冻结要求未进入审查协议");
            Object checks;
            for (const auto &key : shape.keys())
                checks[key] = Object{{"status", QString(key) == "blocking" ? fixtureStatus : "passed"},
                    {"observed", "合成可见位置"}, {"expected", "合成设计位置"},
                    {"evidence", "合成观察中的位置证据"}, {"repair", fixtureStatus == "failed" ? "调整左右位置" : ""}};
            if (inconsistent) {
                auto item = checks["blocking"].toObject();
                item["repair"] = "应调整人物左右位置";
                checks["blocking"] = item;
            }
            const auto text = malformed ? "仅说已看过" : QString::fromUtf8(json(Object{{"checks", checks}}));
            return json(Object{{"choices", Array{Object{{"message", Object{{"content", text}}}}}}});
        };
        Object reviewJob;
        const auto cancel = std::make_shared<std::atomic_bool>(false);
        auto currentShot = [&] { return dataStore.get(pid)["shots"].toArray().first().toObject(); };
        auto queue = [&] {
            return executor.enqueueStoryboardReview(dataStore, pid, "SQA", id(medium),
                Store::storyboardBasis(dataStore.get(pid), currentShot()));
        };
        auto inspect = [&] {
            reviewJob = queue();
            executor.execute(id(reviewJob), cancel);
            return dataStore.job(id(reviewJob))["result"].toObject();
        };
        test("分镜审查排队即拦住旧文字通过且重复调用复用任务", [&] {
            reviewJob = queue();
            require(id(queue()) == id(reviewJob) && requests == 0 &&
                !dataStore.compile(pid, "SQA")["missing"].toArray().isEmpty(), "待审查可直接生成或重复排队");
            rejected([&] { dataStore.requireStoryboardReviews(dataStore.get(pid), {"SQA"}); });
            auto removed = dataStore.get(pid);
            auto removedShots = removed["shots"].toArray();
            auto removedShot = removedShots.first().toObject();
            removedShot["storyboard"] = "";
            removedShots[0] = removedShot;
            removed["shots"] = removedShots;
            rejected([&] { dataStore.requireStoryboardReviews(removed, {"SQA"}); });
        });
        test("独立审查读取实际像素并写入八项通过结果", [&] {
            executor.execute(id(reviewJob), cancel);
            const auto result = dataStore.job(id(reviewJob))["result"].toObject();
            require(result["status"] == "passed" && result["checks"].toObject().size() > 8 && requests == 2 &&
                result["visible_facts"].toObject()["poses"].toArray().size() == 1 &&
                dataStore.compile(pid, "SQA")["missing"].toArray().isEmpty(), "逐项通过未正确应用");
            dataStore.requireStoryboardReviews(dataStore.get(pid), {"SQA"});
        });
        test("重跑已完成生成复用审查结果", [&] {
            require(id(queue()) == id(reviewJob) && requests == 2, "生成恢复重复请求审查");
        });
        test("其他镜头修改保留本镜审查有效性", [&] {
            auto p = dataStore.get(pid);
            auto shots = p["shots"].toArray();
            shots.append(Object{{"id", "OTHER"}, {"duration", 2}, {"asset_ids", Array{}}});
            p = patch(dataStore, p, {{"shots", shots}});
            require(Store::storyboardReview(p, currentShot(), medium)["status"] == "passed", "其他分镜变更使本镜误失效");
            auto spec = p["spec"].toObject();
            spec["targetDuration"] = 60;
            p = patch(dataStore, p, {{"spec", spec}});
            require(Store::storyboardReview(p, currentShot(), medium)["status"] == "passed", "整片目标时长改变使已有构图误失效");
        });
        test("本镜机位修改使旧分镜审查失效", [&] {
            auto p = dataStore.get(pid);
            auto shots = p["shots"].toArray();
            auto changed = shots.first().toObject();
            changed["camera"] = "俯视近景";
            shots[0] = changed;
            p = patch(dataStore, p, {{"shots", shots}});
            require(Store::storyboardReview(p, changed, medium)["status"] == "stale", "旧审查越过新机位");
            rejected([&] { dataStore.requireStoryboardReviews(p, {"SQA"}); });
        });
        test("左右位置失败清除采用依据并记录具体返修", [&] {
            fixtureStatus = "failed";
            const auto result = inspect();
            require(result["status"] == "failed" && result["repair"].toString().contains("调整左右") &&
                currentShot()["imageReview"].toString().isEmpty(), "失败分镜仍被采用");
            rejected([&] { dataStore.requireStoryboardReviews(dataStore.get(pid), {"SQA"}); });
        });
        int explicitInspection = 0;
        auto retry = [&] {
            reviewJob = executor.enqueueStoryboardReview(dataStore, pid, "SQA", id(medium), {},
                QString("合成边界独立检查%1").arg(++explicitInspection));
            executor.execute(id(reviewJob), cancel);
            return dataStore.job(id(reviewJob))["result"].toObject();
        };
        test("任一分项无法判断时保留待核验", [&] {
            fixtureStatus = "unverified";
            require(retry()["status"] == "unverified", "不确定分项被聚合成通过");
        });
        test("通过结论与返修要求矛盾时保留待核验", [&] {
            fixtureStatus = "passed";
            inconsistent = true;
            const auto result = retry();
            require(result["status"] == "unverified" && result["checks"].toObject()["blocking"].toObject()["status"] == "unverified",
                "含修改要求的通过结论仍被采用");
            inconsistent = false;
        });
        test("视觉服务异常保留图片并保持待核验", [&] {
            unavailable = true;
            const auto result = retry();
            require(result["status"] == "unverified" && QFileInfo::exists(dataStore.mediaPath(id(medium), pid)) &&
                dataStore.media(pid).size() == 1, "服务失败损坏或重新生成图片");
            unavailable = false;
        });
        test("看过图片的自由文字无法代签逐项通过", [&] {
            malformed = true;
            require(retry()["status"] == "unverified", "非结构化回复被当成通过");
            malformed = false;
        });
        test("修复后可独立重审并采用当前分镜", [&] {
            fixtureStatus = "passed";
            require(retry()["status"] == "passed" && !currentShot()["imageReview"].toString().isEmpty(), "当前候选重审未恢复");
        });
        test("审查中止后恢复独立任务且保留待核验", [&] {
            reviewJob = executor.enqueueStoryboardReview(dataStore, pid, "SQA", id(medium));
            const auto requestsBefore = requests;
            executor.execute(id(reviewJob), std::make_shared<std::atomic_bool>(true));
            require(dataStore.job(id(reviewJob))["result"].toObject()["status"] == "unverified" && requests == requestsBefore,
                "已中止审查仍请求服务或通过");
            reviewJob["status"] = "running";
            dataStore.putJob(reviewJob);
            dataStore.recoverJobs();
            require(dataStore.job(id(reviewJob))["status"] == "queued", "审查退出后无法自动恢复");
            executor.execute(id(reviewJob), cancel);
        });
        test("自动审查入队并发复用当前候选", [&] {
            auto enqueue = [&] {
                Store connection(directory.path());
                return executor.enqueueStoryboardReview(connection, pid, "SQA", id(medium))["id"].toString();
            };
            auto first = QtConcurrent::run(enqueue), second = QtConcurrent::run(enqueue);
            require(first.result() == second.result(), "并发审查产生重复活动任务");
            executor.execute(first.result(), cancel);
        });
        test("素材字节篡改触发待核验并拦住通过", [&] {
            pixels.fill(Qt::blue);
            require(pixels.save(dataStore.mediaPath(id(medium), pid)), "篡改回归写入失败");
            rejected([&] { dataStore.requireStoryboardReviews(dataStore.get(pid), {"SQA"}); });
            require(!dataStore.compile(pid, "SQA")["missing"].toArray().isEmpty(), "已变更分镜仍可编译");
            require(retry()["status"] == "unverified", "图片内容改变后仍被旧元数据放行");
        });
    }
#endif
    test("原生图片有效画幅检查保留实际像素与观察范围", [&] {
        const auto file = temp.path() + "/framing-fixture.png";
        QImage image(720, 1280, QImage::Format_RGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        painter.fillRect(0, 220, 720, 855, QColor("#7aa488"));
        painter.end();
        require(image.save(file), "合成画幅保存失败");
        const auto result = sampleMedia(file, appRoot + "/tools/ffmpeg.exe", temp.path() + "/framing-observation");
        const auto sample = result["samples"].toArray().first().toObject();
        require(sample["active_bounds"].toObject()["top"] == 220 && sample["active_bounds"].toObject()["bottom"] == 1074 &&
            std::abs(sample["dark_border_height_fraction"].toDouble() - 425.0 / 1280) < .0001 &&
            result["actual_pixels"].toBool() && result["visual"] == "unverified" && result["motion"] == "unverified" &&
            result["normal_speed"] == "unverified" && result["listening"] == "NOT_LISTENED_NOT_ADOPTED" &&
            result["layout"] == "single_frame" && QImage(result["sheet_path"].toString()).size() == image.size(),
            "有效画幅错误、单帧细节被缩小或抽帧越权签核");
    });
    test("历史恢复创建新版本", [&] {
        auto before = p["revision"].toInt();
        auto changed = patch(store, p, {{"title", "修改后"}});
        p = store.restore(id(p), changed["revision"].toInt(), before);
        require(p["title"] != "修改后" && p["revision"].toInt() > changed["revision"].toInt(),
                "历史恢复未保留版本链");
    });
    test("设置持久化", [&] {
        store.setSetting("test", {{"model", "test-model"}});
        require(store.setting("test")["model"] == "test-model", "设置未保存");
    });
    test("DPAPI 加密凭据往返", [&] {
        auto path = temp.path() + "/test.dpapi";
        QByteArray secret("fixture-only-no-real-credential");
        encryptCredential(path, secret);
        require(decryptCredential(path) == secret && !readBytes(path).contains(secret), "凭据加密失败");
    });
    test("历史项目审核摘要兼容中文与浮点数字", [&] {
        QByteArray bytes =
            QString(
                R"({"schema":2,"id":"legacy-test","revision":1,"title":"历史审核兼容","source":"原稿\n","spec":{"fps":24.0,"width":1280,"height":720},"analysis":{},"facts":[],"bible":{"look":"中文 😀"},"scenes":[],"shots":[],"assets":[],"timeline":[],"reviews":[{"id":"R01","kind":"episode","status":"passed","contextHash":"7d37ceb4ca4c67479fd6bb11227bbb2f0ea859eab0c9506c8b4c168ec858cb77"},{"id":"R02","kind":"visual","status":"passed","contextHash":"stale-hash"}]})")
                .toUtf8();
        auto database = QSqlDatabase::addDatabase("QSQLITE", "legacy-fixture");
        database.setDatabaseName(store.root() + "/production.sqlite3");
        require(database.open(), "无法打开历史格式测试数据库");
        {
            QSqlQuery insert(database);
            insert.prepare("INSERT INTO projects VALUES(?,?,?,?)");
            insert.addBindValue("legacy-test");
            insert.addBindValue(1);
            insert.addBindValue(bytes);
            insert.addBindValue(nowSeconds());
            require(insert.exec(), "历史格式测试文档未写入");
        }
        database.close();
        database = {};
        QSqlDatabase::removeDatabase("legacy-fixture");
        auto restored = store.get("legacy-test");
        auto reviews = restored["reviews"].toArray();
        require(reviews.first().toObject()["contextHash"] == Store::contextHash(restored),
                "有效历史审核未正确承接");
        require(reviews.last().toObject()["contextHash"] == "stale-hash", "过期历史审核被错误接受");
    });
    test("工程 ZIP 与旧 manifest 契约兼容", [&] {
        const auto evidence = store.enqueue(id(p), "agent", {{"text", "第一集75秒"}});
        auto facts = p["facts"].toArray();
        facts.append(Object{{"id", "PACKAGE_DECISION"}, {"kind", "confirmed_decision"},
            {"text", "第一集75秒"}, {"quote", "第一集75秒"}, {"source_job_id", evidence["id"]}});
        auto bible = p["bible"].toObject();
        bible["source_integrity"] = Object{{"document_media_id", m["id"]}};
        bible["generation_groups"] = Array{Object{{"reference_media_ids", Array{m["id"]}}, {"geometry_media_id", m["id"]}}};
        p = patch(store, p, {{"bible", bible}, {"facts", facts}});
        auto file = temp.path() + "/project.zip";
        store.exportPackage(id(p), file);
        auto imported = store.importPackage(file);
        require(imported["source"] == p["source"] && imported["id"] != p["id"] &&
                    imported["assets"].toArray().size() == p["assets"].toArray().size(),
                "便携工程往返不完整");
        const auto importedBible = imported["bible"].toObject();
        const auto reference = importedBible["generation_groups"].toArray().first().toObject()["reference_media_ids"].toArray().first().toString();
        require(reference != m["id"].toString() && !store.medium(reference, id(imported)).isEmpty() &&
                    importedBible["source_integrity"].toObject()["document_media_id"] == reference &&
                    importedBible["generation_groups"].toArray().first().toObject()["geometry_media_id"] == reference,
                "便携工程的原文依据或制作分组仍引用旧项目媒体");
        const auto decision = imported["facts"].toArray().last().toObject();
        require(decision["imported_source_job_id"] == evidence["id"] && !decision.contains("source_job_id") &&
                    decision["kind"] == "confirmed_decision" && decision["quote"] == "第一集75秒",
                "导入的历史决定丢失原话或错误引用其他项目的聊天任务");
        store.validate(imported);
    });
    test("只读CLI导出便携工程并独立核验且不携带账号配置", [&] {
        QTemporaryDir directory;
        Store archive(directory.path() + "/source");
        auto sample = archive.create("只读工程导出入口", "原文保留");
        archive.setSetting("canvas-session", {{"account_id", "private-owner-sentinel"}, {"cookies", "private-cookie-sentinel"}});
        archive.setSetting("native-llm", {{"api_key", "private-key-sentinel"}});
        const auto package = directory.path() + "/portable.zip", exported = directory.path() + "/export.json";
        auto invoke = [&](const QStringList &arguments, int exitCode) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(), arguments);
            require(process.waitForStarted() && process.waitForFinished(30000) && process.exitCode() == exitCode,
                "只读CLI入口退出状态异常 · " + QString::fromUtf8(process.readAll()));
        };
        invoke({"--export-package", "--project", id(sample), "--data", archive.root(), "--output", package, "--report", exported}, 0);
        const auto result = QJsonDocument::fromJson(readBytes(exported)).object();
        require(result["project_unchanged"] == true && result["network_calls"] == 0 && archive.get(id(sample)) == sample &&
            result["sha256"] == QString::fromLatin1(QCryptographicHash::hash(readBytes(package), QCryptographicHash::Sha256).toHex()),
            "导出入口改写项目或回执与真实ZIP不符");
        const auto verification = directory.path() + "/verify.json";
        invoke({"--verify-package", package, "--data", directory.path() + "/verify-data", "--report", verification}, 0);
        require(QJsonDocument::fromJson(readBytes(verification)).object()["passed"] == true, "导出包未通过正常导入核验入口");
        Store imported(directory.path() + "/imported");
        const auto restored = imported.importPackage(package);
        require(restored["source"] == sample["source"] && imported.setting("canvas-session").isEmpty() &&
            imported.setting("native-llm").isEmpty(), "工程包包含私有账号配置或原稿缺失");
        const auto resumeReport = directory.path() + "/resume.json";
        invoke({"--resume-direction-review", "--project", id(sample), "--data", archive.root(), "--report", resumeReport}, 1);
        require(QJsonDocument::fromJson(readBytes(resumeReport)).object()["error"].toString().contains("没有待恢复") &&
            archive.jobs(id(sample)).isEmpty() && archive.get(id(sample)) == sample,
            "纯恢复入口在没有原任务时创建Main或新审查");
    });
    test("任务状态与恢复", [&] {
        auto j = store.enqueue(id(p), "inspect", {{"media_id", m["id"]}});
        j["status"] = "running";
        j["external_id"] = "fixture-original-id";
        store.putJob(j);
        store.recoverJobs();
        auto recovered = store.job(id(j));
        require(recovered["status"] == "unknown" && recovered["external_id"] == j["external_id"],
                "恢复丢失原任务号");
    });
    test("刷新标记识别本连接与后台连接写入", [&] {
        auto initial = store.changeToken();
        auto job = store.enqueue(id(p), "inspect", {});
        require(store.changeToken() != initial, "同连接写入没有触发刷新");
        auto changed = store.changeToken();
        Store other(store.root());
        job["status"] = "succeeded";
        other.putJob(job);
        require(store.changeToken() != changed, "后台连接写入没有触发刷新");
        auto stable = store.changeToken();
        require(stable == store.changeToken(), "无更改时错误触发刷新");
    });
    test("调度只读取等待执行的任务", [&] {
        auto pending = store.enqueue(id(p), "inspect", {}), done = store.enqueue(id(p), "inspect", {});
        done["status"] = "succeeded";
        store.putJob(done);
        bool present = false;
        for (const auto &value : store.queuedJobs()) {
            auto job = value.toObject();
            require(job["status"] == "queued", "调度混入非等待任务");
            present = present || job["id"] == pending["id"];
        }
        require(present, "待执行任务未被调度查询发现");
    });
#if FBWX_DEVELOPER_BUILD
    test("最新导演规则与分页", [&] {
        Rules rules(skillRoot);
        auto first = rules.read("P0A");
        require(first["available"].toBool() && !first["version"].toString().isEmpty() &&
                    first["content"].toString().size() <= 24000,
                "规则加载失败");
        if (!first["next_offset"].isNull()) {
            auto next = rules.read("P0A", first["next_offset"].toInt());
            require(next["offset"] == first["next_offset"], "规则分页未接续");
        }
        rejected([&] { rules.read("P0A", 0, "../../secret"); });
    });
    test("Wan3 官方 Skill 原文", [&] {
        auto skill = Rules(skillRoot).wanSkill();
        require(skill.contains("skill_version: 0.2.0") && skill.contains("【核心任务】") &&
                    skill.contains("【情节概要】"),
                "官方 Skill 内容缺失");
    });
    test("当前模型与阶段正文优先且显式文件保持独立读取", [&] {
        Rules rules(skillRoot);
        const auto result = rules.read("P5", 0, {}, "wan3.0");
        const auto covered = result["covered_documents"].toArray();
        require(!covered.isEmpty() && covered.first().toObject()["name"] == "references/wan3-execution.md" &&
            covered.first().toObject()["complete_in_page"].toBool(), "当前模型正文仍被通用入口挤出");
        const auto explicitFile = rules.read("P5", 0, "references/media-adoption.md", "wan3");
        require(explicitFile["documents"].toArray().size() == 1 && explicitFile["next_offset"].isNull(),
            "显式读取混入其他模型或无效分页");
        const auto other = rules.read("P5", 0, {}, "h3")["documents"].toArray();
        require(other.first().toObject()["name"] == "references/h3-execution.md", "所选模型未切换专项");
        const auto seedance = rules.read("P5", 0, {}, "Seedance-2.5-Pro")["documents"].toArray();
        const auto earlier = rules.read("P5", 0, {}, "Seedance-2.0-Fast")["documents"].toArray();
        require(seedance.first().toObject()["name"] == "references/seedance25-auto-production.md" &&
            earlier.first().toObject()["name"] == "references/video_prompts.md", "模型版本被错误归入其他入口");
    });
    test("长入口规则分页按文档范围完整复原且兼容旧包", [&] {
        QTemporaryDir fixture;
        writeBytes(fixture.path() + "/SKILL.md", QByteArray(52000, 's'));
        writeBytes(fixture.path() + "/VERSION", "fixture");
        writeBytes(fixture.path() + "/references/video_prompts.md", QByteArray(1800, 'p'));
        writeBytes(fixture.path() + "/references/codex-director-handoff.md", QByteArray(900, 'h'));
        writeBytes(fixture.path() + "/references/local-integration-policy.md", QByteArray(600, 'l'));
        Rules rules(fixture.path());
        auto page = rules.read("P5", 0, {}, "wan3");
        require(page["covered_documents"].toArray().first().toObject()["name"] == "references/video_prompts.md" &&
            page["covered_documents"].toArray().first().toObject()["complete_in_page"].toBool(), "旧包阶段排序不兼容");
        QString assembled;
        const auto documents = page["documents"].toArray();
        const auto total = page["total_characters"].toInt();
        do {
            assembled += page["content"].toString();
            if (page["next_offset"].isNull()) break;
            require(page["next_offset"].toInt() == assembled.size(), "分页范围重叠或留空");
            page = rules.read("P5", page["next_offset"].toInt(), {}, "wan3");
        } while (true);
        QString expected;
        for (const auto &value : documents) {
            const auto name = value.toObject()["name"].toString();
            expected += "\n--- " + name + " ---\n" + QString::fromUtf8(readBytes(fixture.path() + "/" + name));
        }
        require(assembled == expected && assembled.size() == total, "分页未完整保留原文");
        rejected([&] { rules.read("P5", total + 1); });
    });
    {
        QTemporaryDir directory;
        Store dataStore(directory.path());
        Engine executor(directory.path(), appRoot, skillRoot);
        executor.timer_.stop();
        auto project = dataStore.create("聊天故障回归");
        project = selectedFixture(dataStore, project);
        const auto pid = id(project);
        Object origin = dataStore.enqueue(pid, "agent", {{"text", "确认第一集 75 秒，所有角色都做完整四视图。"}});
        origin["status"] = "succeeded";
        dataStore.putJob(origin);
        readModelRules(executor, dataStore, pid, origin);
        auto call = [&](const QString &name, const Object &args) {
            return executor.callTool(dataStore, pid, name, args, origin);
        };
        auto direction = [&](const Object &change) {
            return call("save_direction", {{"revision", dataStore.get(pid)["revision"]},
                        {"patch", change}, {"note", "聊天工具回归"}});
        };
        test("局部阶段保存合并 analysis 与 bible", [&] {
            direction({{"analysis", Object{{"structure", "原有剧情分析"}, {"theme", "原有主题"}}},
                       {"bible", Object{{"visual", "原有画风"}, {"sound", "原有声音"}}}});
            direction({{"analysis", Object{{"characters", Array{Object{{"name", "甲"}}}}}},
                       {"bible", Object{{"space", "新空间设计"}}}});
            const auto saved = dataStore.get(pid);
            require(saved["analysis"].toObject()["structure"] == "原有剧情分析" &&
                        saved["analysis"].toObject()["theme"] == "原有主题" &&
                        saved["bible"].toObject()["visual"] == "原有画风" && saved["bible"].toObject()["sound"] == "原有声音",
                    "局部更新覆盖了其他阶段成果");
        });
        test("文档事实支持本项目附件原文并拒绝伪造引用", [&] {
            const auto file = directory.path() + "/原著.txt";
            writeBytes(file, QString("少女在森林救下一只萤火虫。\n").toUtf8());
            const auto document = dataStore.ingest(pid, file, {{"kind", "document"}, {"mime", "text/plain"}});
            Object fact{{"id", "F_DOC"}, {"kind", "source_fact"}, {"text", "施救发生在森林"},
                        {"source_media_id", document["id"]}, {"quote", "在森林救下一只萤火虫"}};
            direction({{"facts", Array{fact}}});
            fact["quote"] = "原文中不存在的台词";
            rejected([&] { direction({{"facts", Array{fact}}}); });
        });
        test("Agent 记录用户决定需真实消息与原话证据", [&] {
            auto facts = dataStore.get(pid)["facts"].toArray();
            Object decision{{"id", "F_USER"}, {"kind", "confirmed_decision"},
                            {"text", "全角色完整四视图"}, {"source_job_id", origin["id"]},
                            {"quote", "所有角色都做完整四视图"}};
            facts.append(decision);
            direction({{"facts", facts}});
            decision["id"] = "F_BAD";
            decision["quote"] = "用户未说过的确认";
            facts.append(decision);
            rejected([&] { direction({{"facts", facts}}); });
        });
        test("原生节点工具填补坐标并保持重试幂等", [&] {
            auto state = call("upsert_canvas_node", {{"revision", 0}, {"node_id", "prompt_1"},
                {"type", "prompt"}, {"data", Object{{"text", "完整四视图参考板"}}}});
            const QJsonValue revision = state["revision"];
            state = call("upsert_canvas_node", {{"revision", revision}, {"node_id", "prompt_1"},
                {"type", "prompt"}, {"data", Object{{"text", "完整四视图参考板"}}}});
            const auto node = CanvasCore::node(state["document"].toObject(), "prompt_1");
            require(state["revision"] == revision && node["x"].isDouble() && node["y"].isDouble() &&
                        state["document"].toObject()["nodes"].toArray().size() == 1, "节点重试重复创建或缺少坐标");
            rejected([&] { call("upsert_canvas_node", {{"revision", 0}, {"node_id", "stale"}, {"type", "prompt"}, {"data", Object{}}}); });
        });
        test("画布连线工具去重并保留参考职责", [&] {
            auto state = dataStore.canvas(pid);
            state = call("upsert_canvas_node", {{"revision", state["revision"]}, {"node_id", "image_1"},
                {"type", "image"}, {"data", Object{{"text", "四视图"}}}});
            state = call("connect_canvas_nodes", {{"revision", state["revision"]}, {"source", "prompt_1"}, {"target", "image_1"}});
            state = call("connect_canvas_nodes", {{"revision", state["revision"]}, {"source", "prompt_1"}, {"target", "image_1"}});
            require(state["document"].toObject()["edges"].toArray().size() == 1, "重复连接产生额外边");
        });
        Object options{{"aspect_ratio", "1:1"}, {"content_ratio", "16:9"}, {"letterbox", true}, {"width", 2048}, {"height", 2048}};
        auto asset = [&](const QString &assetId, const Object &generation) {
            return call("define_asset", {{"asset_id", assetId}, {"title", assetId}, {"kind", "character"},
                {"description", "虚构成人角色，左侧正面脸部特写，其余全身正侧背四视图。"}, {"generation", generation}});
        };
        test("稳定资产编号可创建更新并保留生成参数", [&] {
            asset("@char_test", options);
            asset("char_test", {{"letterbox", true}});
            const auto assets = dataStore.get(pid)["assets"].toArray();
            require(assets.size() == 1 && assets.first().toObject()["id"] == "char_test" &&
                        assets.first().toObject()["generation"].toObject()["content_ratio"] == "16:9",
                    "稳定编号创建失败或重试重复建立资产");
        });
        Object queued;
        test("资产批量排产采用独立内容画幅并隐藏私有配置", [&] {
            direction({{"bible", Object{{"generation_groups", Array{Object{{"prompt", "CROSS_EPISODE_MARKER"}}}}}}});
            const auto first = call("enqueue_asset_batch", {{"asset_ids", Array{"char_test"}}});
            const auto second = call("enqueue_asset_batch", {{"asset_ids", Array{"char_test"}}});
            require(first["failures"].toArray().isEmpty() && first["jobs"].toArray().size() == 1 &&
                        first["jobs"].toArray().first().toObject()["id"] == second["jobs"].toArray().first().toObject()["id"],
                    "资产批次未真实排产或重试产生额外任务");
            queued = dataStore.job(first["jobs"].toArray().first().toObject()["id"].toString());
            const auto plan = queued["payload"].toObject()["plan"].toObject();
            require(plan["provider_plan"].toObject()["aspect_ratio"] == "16:9" &&
                        plan["provider_plan"].toObject()["size"] == "2048x1152", "资产内容画幅仍被固定为方形");
            require(!plan["prompt"].toString().contains("CROSS_EPISODE_MARKER") &&
                        !plan["prompt"].toString().contains("reference_asset_ids"), "生图正文混入其他制作阶段或传输参数");
            const auto visible = json(first) + json(call("list_jobs", {}));
            require(!visible.contains("credential") && !visible.contains("base_url") && !visible.contains("canvas_provider"),
                    "工具回执带出私有配置");
        });
        QImage wide(320, 180, QImage::Format_RGB32);
        wide.fill(QColor("#2468ac"));
        QByteArray wideBytes;
        QBuffer buffer(&wideBytes);
        buffer.open(QIODevice::WriteOnly);
        wide.save(&buffer, "PNG");
        test("原生上下黑边保持内容原比例及完整画面", [&] {
            Object metadata;
            const auto image = QImage::fromData(ImageProduction::frame(wideBytes, options, metadata));
            require(image.size() == QSize(2048, 2048) && metadata["content_width"] == 2048 &&
                        metadata["content_height"] == 1152 && metadata["content_y"] == 448 &&
                        image.pixelColor(1024, 100) == Qt::black && image.pixelColor(1024, 1024) == QColor("#2468ac"),
                    "黑边适配拉伸或裁切了内容");
        });
        test("生成结果保留原图并将黑边候选归档且可重试找回", [&] {
            direction({{"bible", Object{{"sound", "更新声音记录不改变图片输入"}}}});
            queued["submitted"] = true;
            queued["provider_result"] = Object{{"results", Array{Object{{"base64", QString::fromLatin1(wideBytes.toBase64())}}}}};
            dataStore.putJob(queued);
            const auto first = executor.generate(dataStore, queued, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
            const auto count = dataStore.media(pid).size();
            const auto second = executor.generate(dataStore, queued, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
            const auto media = first["media"].toArray().first().toObject();
            require(media["width"] == 2048 && media["height"] == 2048 && media["source_width"] == 320 &&
                        media["source_height"] == 180 && !media["source_media_id"].toString().isEmpty() &&
                        first["media"] == second["media"] && dataStore.media(pid).size() == count &&
                        dataStore.get(pid)["assets"].toArray().first().toObject()["versions"].toArray().size() == 1,
                    "原图或适配候选丢失，或重试创建了重复媒体版本");
        });
        test("状态资产等待采用基础图后绑定真实身份参考", [&] {
            asset("char_state", {{"reference_asset_ids", Array{"char_test"}}});
            asset("char_test", {{"letterbox", true}});
            require(dataStore.get(pid)["assets"].toArray().first().toObject()["id"] == "char_test",
                    "编辑已有资产改变了制作清单顺序");
            rejected([&] { executor.enqueueGeneration(dataStore, pid, "char_state", "asset"); });
            auto saved = dataStore.get(pid);
            auto assets = saved["assets"].toArray();
            for (int i = 0; i < assets.size(); ++i) {
                auto value = assets[i].toObject();
                if (value["id"] == "char_test") { value["adopted"] = value["versions"].toArray().first().toObject()["id"]; assets[i] = value; }
            }
            dataStore.save(pid, saved["revision"].toInt(), {{"assets", assets}}, "合成测试采用");
            const auto state = executor.enqueueGeneration(dataStore, pid, "char_state", "asset");
            require(state["payload"].toObject()["plan"].toObject()["references"].toArray().size() == 1,
                    "状态资产未携带实际基础图");
        });
        test("几何分镜只发送冻结构图并隔离跨时动作及场景人物", [&] {
            dataStore.setStoryboardImagesPaused(false, "历史图文流程回归显式启用");
            auto project = dataStore.get(pid);
            Object scene{{"id", "GEOMETRY_SCENE"}, {"title", "冻结构图场景"}};
            scene["blocking"] = Object{{"actor", "OFFSCREEN_SCENE_ACTOR"}};
            Object shot{{"id", "GEOMETRY_SHOT"}, {"scene_id", id(scene)}, {"duration", 3},
                        {"title", "冻结构图"}, {"asset_ids", Array{}}, {"versions", Array{}}};
            shot["intent"] = "观看修补";
            shot["action"] = "SEQUENTIAL_ACTION_MARKER";
            shot["camera"] = "低位全景";
            shot["geometry_prompt"] = "FREEZE_MARKER 蓝色人物在右下，白色虫茧在左。";
            project = dataStore.save(pid, project["revision"].toInt(), {{"scenes", Array{scene}}, {"shots", Array{shot}}}, "冻结构图回归");
            auto job = executor.enqueueGeneration(dataStore, pid, id(shot), "storyboard");
            const auto prompt = job["payload"].toObject()["plan"].toObject()["prompt"].toString();
            require(prompt.contains("FREEZE_MARKER") && !prompt.contains("SEQUENTIAL_ACTION_MARKER") &&
                        !prompt.contains("OFFSCREEN_SCENE_ACTOR"), "冻结帧输入仍混入跨时动作或画外场景对象");
            job["submitted"] = true;
            job["provider_result"] = Object{{"results", Array{Object{{"base64", QString::fromLatin1(wideBytes.toBase64())}}}}};
            dataStore.putJob(job);
            executor.generate(dataStore, job, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
            const auto audits = job["storyboard_review_jobs"].toArray();
            require(audits.size() == 1 && dataStore.job(audits.first().toString())["kind"] == "storyboard-review" &&
                dataStore.get(pid)["shots"].toArray().first().toObject()["imageReview"].toString().isEmpty(),
                "实际生成归档未自动排队逐张审查");
            executor.generate(dataStore, job, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
            require(job["storyboard_review_jobs"].toArray() == audits, "恢复生成重复排队分镜审查");
            dataStore.setStoryboardImagesPaused(true, "历史图文流程回归结束");
        });
        test("重试归档保持制作清单原有顺序", [&] {
            const auto before = dataStore.get(pid)["assets"].toArray();
            executor.generate(dataStore, queued, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
            const auto after = dataStore.get(pid)["assets"].toArray();
            require(before == after, "归档把目标资产移动到了清单末尾");
        });
        test("按原稿标记选取单集并拒绝过期版本", [&] {
            const auto path = directory.path() + "/多集原著.txt";
            writeBytes(path, QString("世界设定\n第一集\n她救下萤火虫。\n第二集\n档案场景。\n").toUtf8());
            const auto source = dataStore.ingest(pid, path, {{"kind", "document"}});
            const QJsonValue revision = dataStore.get(pid)["revision"];
            const Object args{{"revision", revision}, {"media_id", source["id"]},
                              {"start_marker", "第一集"}, {"end_marker", "第二集"}};
            const auto selected = call("select_script_source", args);
            require(selected["source"] == "第一集\n她救下萤火虫。", "剧本混入其他集内容");
            rejected([&] { call("select_script_source", args); });
        });
        test("导演执行稿原样导入并保留已有资产版本", [&] {
            auto before = dataStore.get(pid);
            const auto oldAsset = before["assets"].toArray().first().toObject();
            const Object patch{{"analysis", Object{{"theme", "原稿施救选择"}}},
                               {"bible", Object{{"space", "西侧观察轴线"}}},
                               {"assets", Array{Object{{"id", "char_test"}, {"description", "更新后的设定"},
                                   {"versions", Array{}}, {"adopted", "伪造版本"}}}}};
            const auto path = directory.path() + "/导演执行稿.txt";
            writeBytes(path, json(Object{{"schema", "fbwx-director-plan/1"}, {"patch", patch}}));
            const auto plan = dataStore.ingest(pid, path, {{"kind", "document"}});
            const auto receipt = call("import_director_plan", {{"revision", before["revision"]}, {"media_id", plan["id"]}});
            const auto saved = dataStore.get(pid);
            const auto asset = saved["assets"].toArray().first().toObject();
            require(receipt["revision"] == saved["revision"] && receipt["counts"].toObject()["assets"] == saved["assets"].toArray().size() &&
                        saved["analysis"].toObject()["theme"] == "原稿施救选择" &&
                        saved["analysis"].toObject()["structure"] == before["analysis"].toObject()["structure"] &&
                        saved["bible"].toObject()["visual"] == before["bible"].toObject()["visual"] &&
                        asset["versions"] == oldAsset["versions"] && asset["adopted"] == oldAsset["adopted"],
                    "导入改写了执行稿或丢失旧版本");
            rejected([&] { call("import_director_plan", {{"revision", before["revision"]}, {"media_id", plan["id"]}}); });
        });
        test("项目媒体绑定画布保留本机映射且重试不增节点", [&] {
            const QJsonValue medium = dataStore.get(pid)["assets"].toArray().first().toObject()["versions"].toArray().first().toObject().value("media_id");
            auto canvas = dataStore.canvas(pid);
            canvas = call("attach_canvas_media", {{"canvas_revision", canvas["revision"]}, {"node_id", "base_master"}, {"media_id", medium}});
            const auto count = canvas["document"].toObject()["nodes"].toArray().size();
            const QJsonValue revision = canvas["revision"];
            canvas = call("attach_canvas_media", {{"canvas_revision", revision}, {"node_id", "base_master"}, {"media_id", medium}});
            const auto alias = CanvasCore::node(canvas["document"].toObject(), "base_master")["data"].toObject()["media"].toObject()["id"].toString();
            require(canvas["revision"] == revision && canvas["canvas_revision"] == revision && canvas["canvas_revision"].isDouble() && canvas["document"].toObject()["nodes"].toArray().size() == count &&
                        canvas["local_media"].toObject()[alias] == medium && alias.size() == 32,
                    "本机媒体绑定无效或重试改变画布");
        });
        test("导演选择真实候选保留历史并记录依据", [&] {
            auto project = dataStore.get(pid);
            auto assets = project["assets"].toArray();
            auto asset = assets.first().toObject();
            const QJsonValue version = asset["versions"].toArray().first().toObject().value("id");
            asset["adopted"] = "";
            assets[0] = asset;
            project = dataStore.save(pid, project["revision"].toInt(), {{"assets", assets}}, "候选选择测试");
            const auto medium = dataStore.medium(asset["versions"].toArray().first().toObject()["media_id"].toString(), pid);
            require(!QImage(dataStore.mediaPath(medium["id"].toString(), pid)).isNull(), "候选选择夹具须为实际可解码图片");
            auto reviews = project["reviews"].toArray();
            reviews.append(Object{{"id", uid("review")}, {"kind", "asset"}, {"target", asset["id"]}, {"media_id", medium["id"]},
                {"media_sha256", medium["sha256"]}, {"design_basis", AssetReview::basis(project, asset)}, {"status", "passed"},
                {"coverage", "actual_image"}, {"sources", Array{Object{{"media_id", medium["id"]}, {"sha256", medium["sha256"]}}}},
                {"evidence", "本地隔离候选选择回归的已核图片夹具"}});
            project = dataStore.save(pid, project["revision"].toInt(), {{"reviews", reviews}}, "候选选择前已有当前像素检查夹具");
            const Object args{{"revision", project["revision"]}, {"asset_id", "char_test"}, {"version_id", version},
                              {"note", "测试图为蓝色横版内容，上下黑边完整"}};
            const auto selected = call("select_asset_version", args);
            const auto saved = dataStore.get(pid)["assets"].toArray().first().toObject();
            require(saved["adopted"] == version && saved["versions"] == asset["versions"] &&
                        saved["selection"].toObject()["actor"] == "director", "选择候选丢失历史或记录成用户确认");
            rejected([&] { call("select_asset_version", args); });
            auto repeated = args;
            repeated["revision"] = selected["revision"];
            require(call("select_asset_version", repeated)["revision"] == selected["revision"], "重复选择增加版本");
            repeated["version_id"] = "不存在的候选";
            rejected([&] { call("select_asset_version", repeated); });
        });
        test("Codex 原生操作按当前版本保存并留下聊天回执", [&] {
            const Object directionArgs{{"revision", "$current"}, {"note", "原生桥接回归"},
                {"patch", Object{{"analysis", Object{{"theme", "原生操作保真"}}}}}};
            const Object nodeArgs{{"canvas_revision", "$current"}, {"node_id", "codex_direct"},
                {"type", "prompt"}, {"data", Object{{"text", "实际保存"}}}};
            const Array commands{Object{{"tool", "save_direction"}, {"args", directionArgs}},
                                 Object{{"tool", "upsert_canvas_node"}, {"args", nodeArgs}}};
            const Object request{{"schema", "fbwx-director-actions/1"}, {"project_id", pid},
                {"expected_revision", dataStore.get(pid)["revision"]}, {"text", "Codex 联调批次"},
                {"summary", "保存导演工具联调成果"}, {"actions", commands}};
            const auto receipt = executor.executeDirectorActions(request);
            require(receipt["status"] == "succeeded" && receipt["actions"].toArray().size() == 2 &&
                        dataStore.get(pid)["analysis"].toObject()["theme"] == "原生操作保真" &&
                        dataStore.job(receipt["job_id"].toString())["payload"].toObject()["actor"] == "codex",
                    "原生批次未保存或缺少来源回执");
            rejected([&] { executor.executeDirectorActions(request); });
            auto facts = dataStore.get(pid)["facts"].toArray();
            facts.append(Object{{"id", "F_CODEX"}, {"kind", "confirmed_decision"}, {"text", "测试"},
                {"source_job_id", receipt["job_id"]}, {"quote", "Codex 联调批次"}});
            rejected([&] { direction({{"facts", facts}}); });
        });
        test("Codex 原生批次中断保留已完成操作且不执行后续项", [&] {
            const Object beforeArgs{{"revision", "$current"}, {"note", "中断回归"},
                {"patch", Object{{"bible", Object{{"space", "已完成步骤"}}}}}};
            const Object afterArgs{{"revision", "$current"}, {"note", "后续项"},
                {"patch", Object{{"bible", Object{{"space", "不得执行"}}}}}};
            const Array commands{Object{{"tool", "save_direction"}, {"args", beforeArgs}},
                Object{{"tool", "read_document"}, {"args", Object{{"media_id", "$attachment:99"}}}},
                Object{{"tool", "save_direction"}, {"args", afterArgs}}};
            const Object request{{"schema", "fbwx-director-actions/1"}, {"project_id", pid},
                {"expected_revision", dataStore.get(pid)["revision"]}, {"text", "失败恢复测试"},
                {"summary", "后续生成已经全部提交"}, {"actions", commands}};
            const auto receipt = executor.executeDirectorActions(request);
            require(receipt["status"] == "failed" && receipt["actions"].toArray().size() == 2 &&
                        dataStore.get(pid)["bible"].toObject()["space"] == "已完成步骤" &&
                        dataStore.job(receipt["job_id"].toString())["status"] == "failed" &&
                        !dataStore.job(receipt["job_id"].toString())["result"].toObject()["summary"].toString().contains("后续生成已经全部提交"),
                    "中断后状态丢失、继续执行或保留未完成的成功声明");
        });
        test("聊天恢复保留失败轮次用户指令并按创建时间排序", [&] {
            auto earlier = dataStore.enqueue(pid, "agent", {{"text", "旧消息里的75秒要求"}});
            earlier["created"] = 1000;
            earlier["status"] = "failed";
            dataStore.putJob(earlier);
            auto later = dataStore.enqueue(pid, "agent", {{"text", "后续继续"}});
            later["created"] = 2000;
            later["status"] = "succeeded";
            dataStore.putJob(later);
            dataStore.putJob(earlier);
            const auto history = call("read_chat", {{"limit", 8}})["messages"].toArray();
            require(history.size() >= 2 && history[0].toObject()["job_id"] == earlier["id"] &&
                        history[1].toObject()["job_id"] == later["id"] &&
                        history[0].toObject()["user"] == "旧消息里的75秒要求", "按最后更新时间打乱历史或丢失失败轮次指令");
        });
        Object renderedSheet;
        test("参考拼版使用同一原生布局渲染并保持重试幂等", [&] {
            const auto medium = dataStore.get(pid)["assets"].toArray().first().toObject()["versions"].toArray().first().toObject().value("media_id");
            auto state = call("attach_canvas_media", {{"canvas_revision", dataStore.canvas(pid)["revision"]},
                {"node_id", "base_second"}, {"media_id", medium}, {"name", "第二张测试图"}});
            Object args{{"canvas_revision", state["revision"]}, {"node_id", "native_sheet"},
                {"node_ids", Array{"base_master", "base_second"}}, {"width", 800}, {"height", 600}, {"columns", 2}};
            const auto first = call("create_contact_sheet", args);
            args["canvas_revision"] = first["canvas_revision"];
            require(call("create_contact_sheet", args)["canvas_revision"] == first["canvas_revision"], "版式重复建立");
            renderedSheet = call("render_canvas_layout", {{"node_id", "native_sheet"}, {"name", "原生拼版回归"}});
            const auto image = QImage(dataStore.mediaPath(renderedSheet["media_id"].toString(), pid));
            require(image.size() == QSize(800, 600) && image.pixelColor(200, 260) == QColor("#2468ac"),
                    "版式缺少实际图片或渲染尺寸错误");
            require(call("render_canvas_layout", {{"node_id", "native_sheet"}})["media_id"] == renderedSheet["media_id"], "相同像素重复生成媒体");
        });
        test("Agent抽帧工具落回真实拼图与原片版本且重试复用", [&] {
            const auto before = dataStore.get(pid);
            const auto first = call("sample_media", {{"media_id", renderedSheet["media_id"]}});
            const auto count = dataStore.media(pid).size();
            const auto repeat = call("sample_media", {{"media_id", renderedSheet["media_id"]}});
            require(first["sheet_media_id"] == repeat["sheet_media_id"] && dataStore.media(pid).size() == count &&
                first["source_sha256"] == dataStore.medium(renderedSheet["media_id"].toString(), pid)["sha256"] &&
                first["actual_pixels"].toBool() && first["visual"] == "unverified" &&
                dataStore.get(pid) == before && !origin["media_observations"].toArray().isEmpty() &&
                dataStore.medium(first["sheet_media_id"].toString(), pid)["inspection_source"].toObject()["media_id"] == renderedSheet["media_id"],
                "抽帧引用不正确、重复落盘或代签实际采用");
            const auto readback = call("read_project", {});
            require(readback["media_review_states"].toArray().size() > 0, "Agent无法读到分项审查状态");
            rejected([&] { call("sample_media", {{"media_id", "other-project-media"}}); });
        });
        test("分镜图核对需真实观察且记录导演来源", [&] {
            auto project = dataStore.get(pid);
            project = dataStore.save(pid, project["revision"].toInt(), {{"shots", Array{
                Object{{"id", "QA01"}, {"title", "观察记录测试"}, {"duration", 2}, {"asset_ids", Array{}}}}}}, "图文核对测试");
            Object args{{"revision", project["revision"]}, {"shot_id", "QA01"}, {"media_id", renderedSheet["media_id"]}, {"note", "本地合成双图拼版像素核对"}};
            rejected([&] { call("select_storyboard", args); });
            origin["image_observations"] = Array{Object{{"media_id", renderedSheet["media_id"]}, {"actual_image_input", true}}};
            rejected([&] { call("select_storyboard", args); });
            origin["payload"] = Object{{"actor", "codex"}};
            const auto result = call("select_storyboard", args);
            const auto shot = dataStore.get(pid)["shots"].toArray().first().toObject();
            require(!shot["imageReview"].toString().isEmpty() && shot["storyboard_review"].toObject()["actor"] == "director", "实际观察未保存或错误登记来源");
            args["revision"] = result["revision"];
            require(call("select_storyboard", args)["revision"] == result["revision"], "核对记录重试增加版本");
        });
        test("原生字幕版式真正绘出中英文字并保持对象裁切", [&] {
            const Object caption{{"id", "caption"}, {"type", "text"}, {"x", 20}, {"y", 25},
                {"width", 600}, {"height", 250}, {"text", "THE BROKEN CATERPILLAR\n原生文字渲染"},
                {"font_size", 36}, {"font_family", "sans"}, {"font_weight", 500},
                {"color", "#ffffff"}, {"text_align", "center"}, {"wrap", true}};
            const Object layout{{"width", 640}, {"height", 360}, {"background", "#000000"}, {"objects", Array{caption}}};
            auto state = call("upsert_canvas_node", {{"canvas_revision", dataStore.canvas(pid)["revision"]},
                {"node_id", "text_render"}, {"type", "layout"}, {"data", Object{{"layout", layout}}}});
            const auto image = QImage::fromData(CanvasCore::renderLayout(dataStore, pid, state, "text_render"));
            int visible = 0, outside = 0;
            for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) != Qt::black) {
                    ++visible;
                    if (!QRect(20, 25, 600, 250).contains(x, y)) ++outside;
                }
            require(visible > 500 && outside == 0, "字幕导出只有背景或文字溢出对象区域");
        });
        for (auto value : dataStore.queuedJobs()) {
            auto pending = value.toObject();
            pending["status"] = "cancelled";
            dataStore.putJob(pending);
        }
    }
#endif
    test("整数帧时码", [&] {
        require(timecode(1. / 24., 24) == "00:00:00:01" && timecode(10, 24) == "00:00:10:00",
                "按帧时码计算错误");
    });
    test("工具参数截断和流式提前结束有明确恢复依据", [&] {
        const QMap<int, Object> partial{{0, Object{{"function", Object{{"name", "save_direction"}, {"arguments", "{\"patch\":{\"shots\":["}}}}}};
        const QMap<int, Object> valid{{0, Object{{"function", Object{{"name", "read_project"}, {"arguments", "{}"}}}}}};
        require(Engine::agentResponseError(partial, "length", true).contains("长度上限") &&
            Engine::agentResponseError(partial, "tool_calls", true).contains("参数JSON不完整") &&
            Engine::agentResponseError(valid, {}, false).contains("提前结束") &&
            Engine::agentResponseError(valid, "tool_calls", false).isEmpty() &&
            Engine::agentResponseError(valid, {}, true).isEmpty(), "截断响应误当成有效工具或服务协议错误");
    });
    test("Wan3下载地址读取不插入字段或使JSON引用失效", [&] {
        const Object direct{{"status", "SUCCESS"}, {"url", "https://example.test/original.mp4"}, {"task_id", "task"}};
        auto mutableResult = direct;
        require(Engine::wanDownloadUrl(mutableResult).toString() == "https://example.test/original.mp4" &&
            mutableResult == direct && !mutableResult.contains("metadata"), "直接地址读取失效或污染响应");
        require(Engine::wanDownloadUrl({{"url", ""}, {"metadata", Object{{"url", "https://example.test/fallback.mp4"}}}}).toString() ==
            "https://example.test/fallback.mp4" && Engine::wanDownloadUrl({}).isEmpty(), "备用地址或待交付状态解析错误");
    });
#if FBWX_DEVELOPER_BUILD
    test("Wan3安全复用同服务图像凭据并隔离其他域名", [&] {
        QTemporaryDir dataDirectory, appDirectory;
        Store data(dataDirectory.path());
        Engine executor(dataDirectory.path(), appDirectory.path(), skillRoot);
        executor.timer_.stop();
        const Object model{{"protocol", "gateway-image"}, {"base_url", "https://shared.fixture.test"},
            {"credential", "fixture_shared_key"}};
        writeBytes(appDirectory.path() + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{model}}})));
        data.setSetting("wan-api", {{"base_url", "https://shared.fixture.test"}});
        require(executor.wanCredential(data) == "fixture_shared_key", "同服务凭据未复用");
        data.setSetting("wan-api", {{"base_url", "https://other.fixture.test"}});
        rejected([&] { executor.wanCredential(data); });
        encryptCredential(appDirectory.path() + "/local-config/wan.dpapi", "fixture_separate_key");
        require(executor.wanCredential(data) == "fixture_separate_key", "独立配置凭据未优先采用");
    });
#endif
    test("原生网络传输与 SSE 分块", [&] {
        QTcpServer server;
        require(server.listen(QHostAddress::LocalHost, 0), "无法启动本机协议测试");
        QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                auto request = socket->readAll();
                if (request.isEmpty())
                    return;
                QByteArray bytes(
                    "data: {\"choices\":[{\"delta\":{\"content\":\"fixture\"}}]}\n\ndata: [DONE]\n\n");
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                              QByteArray::number(bytes.size()) + "\r\nConnection: close\r\n\r\n" + bytes);
                socket->disconnectFromHost();
            });
        });
        QByteArray received;
        auto out = httpRequest(
            QUrl(QString("http://127.0.0.1:%1/").arg(server.serverPort())), json(Object{{"fixture", true}}),
            {}, std::make_shared<std::atomic_bool>(false),
            [&](const QByteArray &chunk) { received += chunk; }, "application/json", 3000);
        require(out == received && out.contains("[DONE]"), "SSE 分块损坏");
    });
    test("下载请求头与余额拒绝分类", [&] {
        QTcpServer server;
        require(server.listen(QHostAddress::LocalHost, 0), "无法启动下载协议测试");
        QByteArray captured;
        QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                captured += socket->readAll();
                if (!captured.contains("\r\n\r\n")) return;
                const bool rejected = captured.startsWith("POST");
                const QByteArray bytes = rejected ? "{\"error\":{\"code\":\"quota_not_enough\",\"message\":\"private\"}}" : "video-fixture";
                socket->write(QByteArray(rejected ? "HTTP/1.1 403 Forbidden\r\n" : "HTTP/1.1 200 OK\r\n") +
                    "Content-Type: application/octet-stream\r\nContent-Length: " + QByteArray::number(bytes.size()) +
                    "\r\nConnection: close\r\n\r\n" + bytes);
                socket->disconnectFromHost();
            });
        });
        const QUrl url(QString("http://127.0.0.1:%1/").arg(server.serverPort()));
        require(httpRequest(url, QByteArray(), {}, {}, {}, "application/octet-stream", 3000) == "video-fixture" &&
            captured.toLower().contains("accept: */*\r\n") && !captured.toLower().contains("content-type:"), "下载请求错误携带JSON接收头或请求体类型 · " + QString::fromUtf8(captured));
        captured.clear();
        httpRequest(url, QByteArray(), {}, {}, {}, "application/json", 3000);
        require(captured.toLower().contains("accept: application/json\r\n") && !captured.toLower().contains("content-type:"), "JSON查询请求头错误");
        captured.clear();
        try {
            httpRequest(url, "{}", {}, {}, {}, "application/json", 3000);
            throw Failure("余额不足请求错误地成功");
        } catch (const ServiceFailure &failure) {
            require(failure.status == 403 && !failure.uncertain && QString::fromUtf8(failure.what()).contains("额度") &&
                !QString::fromUtf8(failure.what()).contains("private"), "余额拒绝没有明确分类或泄露原始错误");
        }
    });
    QString exportedMovie;
    test("实际 MP4 导出与完整解码", [&] {
        auto cancel = std::make_shared<std::atomic_bool>(false);
        auto exportProject = p;
        exportProject["transport"] = Object{{"credential", "PRIVATE_EXPORT_KEY_MARKER"},
            {"base_url", "https://private-export.example.test/api"}};
        auto result =
            exportFilm(store, exportProject, appRoot + "/tools/ffmpeg.exe", false, cancel, [](const QString &) {});
        exportedMovie = store.root() + "/exports/" + result["directory"].toString() + "/review.mp4";
        const auto manifest = readBytes(store.root() + "/exports/" + result["directory"].toString() + "/project.json");
        require(result["report"].toObject()["decoded"].toBool() &&
                    !manifest.contains("PRIVATE_EXPORT_KEY_MARKER") && !manifest.contains("private-export.example.test") &&
                    QFileInfo::exists(store.root() + "/exports/" + result["directory"].toString() +
                                      "/review.mp4"),
                "真实 MP4 未导出");
    });
    test("单段审看版遵守项目帧率和尺寸规格", [&] {
        const auto ffmpeg = appRoot + "/tools/ffmpeg.exe";
        auto project = store.create("单段审看规格隔离");
        const auto projectId = project["id"].toString();
        const auto source = store.ingest(projectId, exportedMovie, probeMedia(exportedMovie, ffmpeg));
        const int fps = source["fps"].toDouble() == 24 ? 25 : 24;
        auto spec = project["spec"].toObject();
        spec["width"] = 320; spec["height"] = 180; spec["fps"] = fps;
        project = store.save(projectId, project["revision"].toInt(), {{"spec", spec},
            {"timeline", Array{Object{{"id", "single"}, {"track", "video"}, {"media_id", source["id"]},
                {"start", 0}, {"in", 0}, {"out", source["duration"]}, {"volume", 1}}}}}, "单段审看规格");
        const auto result = exportFilm(store, project, ffmpeg, false, {}, [](const QString &) {});
        const auto report = result["report"].toObject();
        const auto media = report["media"].toObject();
        require(!report["passthrough"].toBool() && report["decoded"].toBool() &&
            media["width"] == 320 && media["height"] == 180 && media["fps"] == fps,
            "单段审看素材跳过项目规格规范化");
    });
    test("覆盖全片的唯一画布视频自动进入审看时间线，保持内部剪辑", [&] {
        auto project = selectedFixture(store, store.create("完整画布视频粗剪"));
        const auto pid = id(project);
        const auto ffmpeg = appRoot + "/tools/ffmpeg.exe";
        const auto source = store.ingest(pid, exportedMovie, probeMedia(exportedMovie, ffmpeg));
        const auto duration = source.value("duration").toDouble();
        auto spec = project.value("spec").toObject();
        spec["targetDuration"] = duration;
        project = patch(store, project, {{"spec", spec}, {"shots", Array{
            Object{{"id", "first"}, {"duration", duration / 2}}, Object{{"id", "second"}, {"duration", duration / 2}}}}});
        Object plan{{"canvas", true}, {"target_id", "video_group"}, {"purpose", "video"},
            {"duration", duration}, {"shot_ids", Array{"first"}}};
        auto task = store.enqueue(pid, "generation", {{"plan", plan}});
        task["status"] = "succeeded";
        task["result"] = Object{{"media", Array{source}}};
        store.putJob(task);
        Engine::assembleRoughCut(store, pid);
        require(store.get(pid).value("timeline").toArray().isEmpty(), "部分画布结果被误判为整段片源");
        plan["shot_ids"] = Array{"first", "second", "first"};
        task["payload"] = Object{{"plan", plan}};
        store.putJob(task);
        Engine::assembleRoughCut(store, pid);
        const auto saved = store.get(pid);
        const auto timeline = saved.value("timeline").toArray();
        const auto clip = timeline.first().toObject();
        require(timeline.size() == 1 && clip.value("media_id") == source.value("id") &&
            clip.value("in").toDouble(-1) == 0 && clip.value("out").toDouble() == duration &&
            clip.value("shot_ids").toArray() == Array{"first", "second"}, "完整画布片源未原样进入审看时间线");
        Engine::assembleRoughCut(store, pid);
        require(store.get(pid) == saved, "重复组接改动了既有时间线");
    });
    test("单镜项目使用绑定当前镜头的唯一画布视频完成粗剪", [&] {
        auto project = selectedFixture(store, store.create("单镜画布视频粗剪"));
        const auto pid = id(project);
        const auto ffmpeg = appRoot + "/tools/ffmpeg.exe";
        const auto source = store.ingest(pid, exportedMovie, probeMedia(exportedMovie, ffmpeg));
        const auto duration = source.value("duration").toDouble();
        auto spec = project.value("spec").toObject();
        spec["targetDuration"] = duration;
        patch(store, project, {{"spec", spec}, {"shots", Array{Object{{"id", "S01"}, {"duration", duration}}}}});
        Object plan{{"canvas", true}, {"target_id", "video_S01"}, {"purpose", "video"},
            {"duration", duration}, {"shot_ids", Array{"S02"}}};
        auto task = store.enqueue(pid, "generation", {{"plan", plan}});
        task["status"] = "succeeded";
        task["result"] = Object{{"media", Array{source}}};
        store.putJob(task);
        Engine::assembleRoughCut(store, pid);
        require(store.get(pid).value("timeline").toArray().isEmpty(), "画布视频未绑定当前镜头也进入了时间线");
        plan["shot_ids"] = Array{"S01"};
        task["payload"] = Object{{"plan", plan}};
        store.putJob(task);
        Engine::assembleRoughCut(store, pid);
        const auto saved = store.get(pid);
        const auto timeline = saved.value("timeline").toArray();
        require(timeline.size() == 1 && timeline.first().toObject().value("media_id") == source.value("id"),
            "单镜画布视频未进入时间线");
        Engine::assembleRoughCut(store, pid);
        require(store.get(pid) == saved, "单镜视频重复组接改动了时间线");
    });
    test("分别生成的画布视频按镜序粗剪，即使第二镜先回执", [&] {
        auto project = selectedFixture(store, store.create("独立画布镜头粗剪"));
        const auto pid = id(project);
        const auto ffmpeg = appRoot + "/tools/ffmpeg.exe";
        const auto secondFile = temp.filePath("rough-cut-second.mp4");
        QProcess process;
        process.start(ffmpeg, {"-v", "error", "-i", exportedMovie, "-c", "copy",
                              "-metadata", "title=second-shot", "-y", secondFile});
        require(process.waitForFinished(30000) && process.exitCode() == 0, "无法准备第二条媒体");
        const auto first = store.ingest(pid, exportedMovie, probeMedia(exportedMovie, ffmpeg));
        const auto second = store.ingest(pid, secondFile, probeMedia(secondFile, ffmpeg));
        const auto duration = qMin(first["duration"].toDouble(), second["duration"].toDouble());
        auto spec = project.value("spec").toObject();
        spec["targetDuration"] = 2 * duration;
        patch(store, project, {{"spec", spec}, {"shots", Array{
            Object{{"id", "S01"}, {"duration", duration}}, Object{{"id", "S02"}, {"duration", duration}}}}});
        const auto complete = [&](const QString &shot, const Object &source) {
            const Object plan{{"canvas", true}, {"target_id", "video_" + shot}, {"purpose", "video"},
                {"duration", duration}, {"shot_ids", Array{shot}}};
            auto task = store.enqueue(pid, "generation", {{"plan", plan}});
            task["status"] = "succeeded";
            task["result"] = Object{{"media", Array{source}}};
            store.putJob(task);
        };
        complete("S02", second);
        Engine::assembleRoughCut(store, pid);
        require(store.get(pid)["timeline"].toArray().isEmpty(), "先回执的第二镜提前出现在第一位");
        complete("S01", first);
        Engine::assembleRoughCut(store, pid);
        const auto timeline = store.get(pid)["timeline"].toArray();
        require(timeline.size() == 2 && timeline[0].toObject()["media_id"] == first["id"] &&
            timeline[1].toObject()["media_id"] == second["id"] && timeline[1].toObject()["start"] == duration,
            "独立画布视频未按镜头顺序组接");
    });
    test("真实视频按指定时点抽帧并保留显示时间和原片哈希", [&] {
        const auto result = sampleMedia(exportedMovie, appRoot + "/tools/ffmpeg.exe", temp.path() + "/video-observation",
            {{"times", Array{0.0, 0.5, 1.5}}});
        const auto samples = result["samples"].toArray();
        require(samples.size() == 3 && result["actual_pixels"].toBool() &&
            !QImage(result["sheet_path"].toString()).isNull(), "真实视频抽帧缺失");
        for (const auto &value : samples) {
            const auto sample = value.toObject();
            require(sample["time_seconds"].toDouble() >= sample["requested_time_seconds"].toDouble() - .001 &&
                sample["time_seconds"].toDouble() < sample["requested_time_seconds"].toDouble() + .1,
                "抽帧显示时间与请求区间不符");
        }
        require(result["source_sha256"] == QString::fromLatin1(QCryptographicHash::hash(readBytes(exportedMovie), QCryptographicHash::Sha256).toHex()) &&
            result["normal_speed"] == "unverified" && result["listening"] == "NOT_LISTENED_NOT_ADOPTED",
            "实际原片校验错误或误记原速和听检");
        const auto overview = sampleMedia(exportedMovie, appRoot + "/tools/ffmpeg.exe", temp.path() + "/video-overview");
        require(overview["samples"].toArray().size() == 8 && overview["unavailable_samples"].toArray().isEmpty(),
            "默认概览末端抽帧缺失");
        const auto detailed = sampleMedia(exportedMovie, appRoot + "/tools/ffmpeg.exe", temp.path() + "/video-detail", {{"times", Array{.5}}});
        const auto detailSize = QImage(detailed["sheet_path"].toString()).size();
        require(detailed["layout"] == "single_frame" && detailSize.width() == detailed["source"].toObject()["width"].toInt() &&
            detailSize.height() == detailed["source"].toObject()["height"].toInt(), "视频单帧检查未保留解码像素尺寸");
    });
    test("抽帧无效区间数量与取消保持失败且原片保真", [&] {
        const auto before = readBytes(exportedMovie);
        for (const auto &options : QList<Object>{{{"start", -1}}, {{"start", 1}, {"end", .5}},
            {{"samples", 25}}, {{"samples", 2.5}}, {{"end", 999999}}, {{"times", Array{-1}}}, {{"start", "invalid"}}})
            rejected([&] { sampleMedia(exportedMovie, appRoot + "/tools/ffmpeg.exe", temp.path() + "/invalid-observation", options); });
        rejected([&] { sampleMedia(exportedMovie, appRoot + "/tools/ffmpeg.exe", temp.path() + "/cancelled-observation", {},
                                  std::make_shared<std::atomic_bool>(true)); });
        require(readBytes(exportedMovie) == before, "检查更改了原片");
    });
    test("定剪审阅条件", [&] {
        rejected([&] {
            exportFilm(store, p, appRoot + "/tools/ffmpeg.exe", true,
                       std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        });
    });
    test("正式导出入口拒绝后续返修覆盖的历史采用", [&] {
        auto project = p;
        Array reviews;
        QString targetMedia;
        const auto context = Store::contextHash(project);
        for (const auto &value : project["timeline"].toArray()) {
            const auto clip = value.toObject();
            if (clip["track"] != "video") continue;
            targetMedia = clip["media_id"].toString();
            for (const auto &kind : {"technical", "visual", "motion", "normal_speed", "listening", "adoption"})
                reviews.append(Object{{"id", uid("review")}, {"media_id", clip["media_id"]}, {"kind", kind},
                    {"status", "passed"}, {"contextHash", context}, {"evidence", "合成导出回归"}});
        }
        for (const auto &value : project["scenes"].toArray())
            reviews.append(Object{{"id", uid("review")}, {"target", value.toObject()["id"]}, {"kind", "scene"},
                {"status", "passed"}, {"contextHash", context}, {"evidence", "合成场次回归"}});
        reviews.append(Object{{"id", uid("review")}, {"kind", "episode"}, {"status", "passed"},
            {"contextHash", context}, {"evidence", "合成整集回归"}});
        reviews.append(Object{{"id", uid("review")}, {"kind", "visual"}, {"media_id", targetMedia},
            {"status", "failed"}, {"contextHash", context}, {"evidence", "后续检查确认需返修"}});
        project["reviews"] = reviews;
        try {
            exportFilm(store, project, appRoot + "/tools/ffmpeg.exe", true, {}, [](const QString &) {});
            throw Failure("后续返修仍进入定剪导出");
        } catch (const Failure &error) {
            require(QString::fromUtf8(error.what()).contains("定剪存在待核验或需返修"), "定剪入口未依据最后审查结论拒绝");
        }
    });
    auto appendChecks = [&](const Array &additional) {
        for (const auto &value : additional) {
            checks.append(value);
            if (!value.toObject()["passed"].toBool()) ++failures;
        }
    };
    writeBytes(report, json(Object{{"running", "独立导演设计回归"}, {"checks", checks}}, true));
    appendChecks(directionReviewTests(appRoot, skillRoot));
    appendChecks(productionInputReviewTests(appRoot, skillRoot));
    appendChecks(videoSubmissionTests(appRoot, skillRoot));
    appendChecks(storyboardModeTests(appRoot, skillRoot));
    appendChecks(imageInspectionTests(appRoot, skillRoot));
    writeBytes(report, json(Object{{"running", "独立高推理设计提案回归"}, {"checks", checks}}, true));
    appendChecks(directionDesignTests(appRoot, skillRoot));
    writeBytes(report, json(Object{{"running", "实际剪辑计划执行回归"}, {"checks", checks}}, true));
    appendChecks(editPlanTests(appRoot + "/tools/ffmpeg.exe"));
    writeBytes(report, json(Object{{"running", "原回执与成片语义观察回归"}, {"checks", checks}}, true));
    appendChecks(directionRecoveryTests());
    appendChecks(filmReviewTests(appRoot, skillRoot));
    writeBytes(report, json(Object{{"running", "设计阶段模型选择回归"}, {"checks", checks}}, true));
    appendChecks(modelSelectionTests(appRoot, skillRoot));
    appendChecks(billingTests());
    appendChecks(projectBudgetTests(appRoot, skillRoot));
    appendChecks(imageProductionTests());
    writeBytes(report, json(Object{{"running", "受保护导演服务回归"}, {"checks", checks}}, true));
    appendChecks(protectedDirectorTests(appRoot, skillRoot));
    writeBytes(report, json(Object{{"running", "受保护媒体协议回归"}, {"checks", checks}}, true));
    appendChecks(protectedMediaTests(appRoot, skillRoot));
    appendChecks(LocalProviders::runTests());
    appendChecks(EngineDiscovery::runTests());
    appendChecks(OnboardingWizard::runTests());
    appendChecks(WorkflowEngine::runTests());
    appendChecks(PackRegistry::runTests());
    appendChecks(ProductionQuality::runTests());
    appendChecks(TeamBundle::runTests());
    appendChecks(UsageAnalytics::runTests());
    appendChecks(MemoryBank::runTests());
    appendChecks(McpBridge::runTests());
    test("无边框顶栏与窗口三按钮在多尺寸下零重叠且顶栏按钮不被拖动手势吞没", [&] {
        QTemporaryDir uiDir;
        require(uiDir.isValid(), "无法创建 UI 几何自测目录");
        Store uiStore(uiDir.path());
        H3Workbench::saveConfig(uiStore, {{"studio_url", "http://127.0.0.1:17860/"}, {"auto_start", false}});
        QWidget host;
        host.setAttribute(Qt::WA_ShowWithoutActivating);
        auto *hostLayout = new QVBoxLayout(&host);
        hostLayout->setContentsMargins(0, 0, 0, 0);
        auto *pages = new QStackedWidget(&host);
        hostLayout->addWidget(pages);
        auto *wf = new WorkflowStudio(uiStore, pages);
        auto *h3 = new H3Workbench(uiStore, pages);
        auto *arch = new Archive(uiStore, pages);
        pages->addWidget(wf);
        pages->addWidget(h3);
        pages->addWidget(arch);
        auto *controls = ClientFrame::createWindowControls(&host, pages);
        host.show();
        auto checkNoOverlap = [&](QWidget *page, const QString &label) {
            pages->setCurrentWidget(page);
            for (const QSize sz : {QSize(1440, 940), QSize(1280, 760), QSize(1024, 700)}) {
                host.resize(sz);
                QApplication::processEvents();
                const QRect ctrlRect(controls->mapTo(&host, QPoint()), controls->size());
                for (auto *btn : page->findChildren<QPushButton *>()) {
                    if (!btn->isVisible() || controls->isAncestorOf(btn)) continue;
                    const QRect btnRect(btn->mapTo(&host, QPoint()), btn->size());
                    require(!ctrlRect.intersects(btnRect),
                            QString("%1 在 %2x%3 下按钮「%4」与窗口控制按钮重叠")
                                .arg(label).arg(sz.width()).arg(sz.height()).arg(btn->text()));
                }
            }
        };
        checkNoOverlap(wf, "WorkflowStudio");
        checkNoOverlap(h3, "H3Workbench");
        checkNoOverlap(arch, "Archive");

        // Verify WM_NCHITTEST does not steal clicks on header buttons while blank header still drags
        pages->setCurrentWidget(wf);
        host.resize(1440, 940);
        QApplication::processEvents();
        auto *importBtn = wf->findChild<QPushButton *>("workflowImportBtn");
        require(importBtn != nullptr && importBtn->isVisible(), "未找到工作流导入按钮");
        const QPoint btnCenter = importBtn->mapTo(&host, importBtn->rect().center());
        RECT bounds{};
        GetWindowRect(reinterpret_cast<HWND>(host.winId()), &bounds);
        const double dpr = host.devicePixelRatioF();
        MSG msg{};
        msg.hwnd = reinterpret_cast<HWND>(host.winId());
        msg.message = WM_NCHITTEST;
        msg.lParam = MAKELPARAM(bounds.left + qRound(btnCenter.x() * dpr), bounds.top + qRound(btnCenter.y() * dpr));
        qintptr hit = 0;
        const bool swallowed = ClientFrame::nativeEvent(&host, &msg, &hit, 56,
            QRect(controls->mapTo(&host, QPoint()), controls->size()), true) && hit == HTCAPTION;
        require(!swallowed, "顶栏按钮点击区域被 WM_NCHITTEST HTCAPTION 吞没");

        msg.lParam = MAKELPARAM(bounds.left + qRound(760 * dpr), bounds.top + qRound(18 * dpr));
        hit = 0;
        const bool blankDrag = ClientFrame::nativeEvent(&host, &msg, &hit, 56,
            QRect(controls->mapTo(&host, QPoint()), controls->size()), true) && hit == HTCAPTION;
        require(blankDrag, "顶栏空白区无法触发窗口拖动");

        // Verify 2D Visual DAG Canvas renders and switches cleanly with list view
        auto *dagGraph = wf->findChild<QGraphicsView *>("workflowDagGraph");
        auto *listModeBtn = wf->findChild<QPushButton *>("workflowListModeBtn");
        auto *graphModeBtn = wf->findChild<QPushButton *>("workflowGraphModeBtn");
        require(dagGraph && dagGraph->isVisible() && dagGraph->scene() && !dagGraph->scene()->items().isEmpty(),
                "2D 可视化 DAG 画布未渲染节点");
        require(listModeBtn && graphModeBtn, "缺少 2D 画布 / 列表视图切换按钮");
        listModeBtn->click();
        QApplication::processEvents();
        require(!dagGraph->isVisible(), "切换至列表视图后画布未隐藏");
        graphModeBtn->click();
        QApplication::processEvents();
        require(dagGraph->isVisible(), "切回 2D 画布视图失败");

        // Verify v0.20 Visual DAG Node Authoring (add node + apply edit)
        const int beforeNodes = wf->findChild<QListWidget *>()->count();
        auto *addNodeBtn = wf->findChild<QPushButton *>("workflowAddNodeBtn");
        auto *editTitle = wf->findChild<QLineEdit *>("workflowEditTitle");
        auto *applyNodeBtn = wf->findChild<QPushButton *>("workflowApplyNodeBtn");
        require(addNodeBtn && editTitle && applyNodeBtn, "缺少 v0.20 可视化 DAG 节点编辑控件");
        addNodeBtn->click();
        QApplication::processEvents();
        editTitle->setText("自定义视觉增强节点");
        applyNodeBtn->click();
        QApplication::processEvents();
        require(dagGraph->scene()->items().size() > beforeNodes, "新增自定义 DAG 节点未渲染至画布");

        // Verify DialogFrame caption title uses readable high-contrast text (not legacy #252c25)
        QDialog sampleDialog(&host);
        sampleDialog.setWindowTitle("对比度回归弹窗");
        sampleDialog.setAttribute(Qt::WA_ShowWithoutActivating);
        auto *dl = new QVBoxLayout(&sampleDialog);
        dl->addWidget(new QLabel("测试内容", &sampleDialog));
        sampleDialog.show();
        QApplication::processEvents();
        auto *capTitle = sampleDialog.findChild<QLabel *>("dialogCaptionTitle");
        require(capTitle && !capTitle->styleSheet().contains("#252c25"), "弹窗标题仍为暗色不可读样式");
        sampleDialog.close();
        host.close();
    });
    appendChecks(LocalMedia::runTests());
    appendChecks(protectedGenerationTests(appRoot, skillRoot));
    appendChecks(LocalProductionGrant::tests());
    appendChecks(assetInspectionTests(appRoot, skillRoot));
    appendChecks(productionRunTests());
    appendChecks(ProductionOverview::tests());
    writeBytes(report, json(Object{{"running", "音轨技术回归"}, {"checks", checks}}, true));
    appendChecks(audioInspectionTests(appRoot + "/tools/ffmpeg.exe"));
    appendChecks(audioTranscriptionTests(appRoot + "/tools/ffmpeg.exe"));
    test("离线自测全部真实外网工厂为零且外网请求先于网络工厂阻断", [&] {
        const auto before = Access::testNetworkAudit();
        require(before["external_factory_starts"] == 0 && before["blocked_external_attempts"] == 0,
                "已有回归尝试真实外网，需修复测试注入边界");
        rejected([&] { httpRequest(QUrl("https://offline-fixture.invalid"), QByteArray(), QByteArray(), {}); });
        const auto after = Access::testNetworkAudit();
        require(after["external_factory_starts"] == 0 && after["blocked_external_attempts"] == 1,
                "外网请求未在实际网络工厂前阻断");
    });
    Object result{
        {"passed", failures == 0},
        {"failures", failures},
        {"checks", checks},
        {"check_count", checks.size()},
        {"scope", "isolated native C++ regression checks with synthetic media and local protocol server"},
        {"paid_generation", false},
        {"network_audit", Access::testNetworkAudit()},
        {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
    writeBytes(report, json(result, true));
    return failures ? 1 : 0;
}
void Window::runSmokeTest(const QString &directory) {
    QDir().mkpath(directory);
    Array checks;
    Object p =
        store_.create("工作区界面回归验证", "界面验证样例\n人物推开木门，另一人回头。\n她说：等等。\n");
    p = selectedFixture(store_, p);
    loadProject(id(p));
    root_->setCurrentWidget(archive_);
    const QList<QSize> sizes = {{1024, 700}, {1440, 940}, {1920, 1080}};
    auto settle = []() {
        for (int pass = 0; pass < 4; ++pass) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            QCoreApplication::processEvents();
        }
    };
    for (const auto &size : sizes) {
        resize(size);
        settle();
        auto suffix = QString("%1x%2").arg(size.width()).arg(size.height());
        grab().save(directory + "/archive-" + suffix + ".png");
        QStringList required = {"⌕ 档案索引", "参考分析", "剧本",
                                "分镜",         "素材",       "制作队列", "进入导演对话", "制作进度"};
        if (Access::developerTools()) required << "模型设置";
        QStringList missing;
        auto homeButtons = archive_->findChildren<QPushButton *>();
        for (const auto &name : required) {
            bool present = false;
            for (auto button : homeButtons)
                if (button->text() == name && button->isVisible())
                    present = true;
            if (!present)
                missing << name;
        }
        checks.append(Object{{"size", suffix},
                             {"page", "archive"},
                             {"passed", missing.isEmpty()},
                             {"missing_controls", QJsonArray::fromStringList(missing)}});
        archive_->findChild<QPushButton *>("archiveCategory0")->click();
        settle();
        archive_->findChild<QPushButton *>("archiveRead")->click();
        settle();
        bool sourceVisible = false;
        for (auto edit : archive_->findChildren<QPlainTextEdit *>())
            if (edit->isVisible() && edit->toPlainText() == p["source"].toString())
                sourceVisible = true;
        grab().save(directory + "/archive-script-" + suffix + ".png");
        checks.append(Object{{"size", suffix}, {"page", "archive-script"}, {"passed", sourceVisible}});
        for (auto button : archive_->findChildren<QPushButton *>())
            if (button->isVisible() && button->accessibleName() == "返回档案列表") {
                button->click();
                break;
            }
        archive_->findChild<QPushButton *>("archiveCategory1")->click();
        settle();
        if (size.width() == 1440) {
            for (const auto &name : QStringList{"⌕ 档案索引", "参考分析"}) {
                QTimer::singleShot(0, this, [&, name] {
                    auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    bool valid = dialog != nullptr;
                    Array details;
                    if (dialog && name == "参考分析") {
                        int previews = 0;
                        for (auto button : dialog->findChildren<QPushButton *>())
                            if (!button->icon().isNull())
                                ++previews;
                        auto tabs = dialog->findChild<QTabWidget *>();
                        const bool bundled=QFileInfo::exists(QCoreApplication::applicationDirPath()+"/reference/analysis.json");
                        auto loadVideo=dialog->findChild<QPushButton *>("loadReferenceVideo");
                        valid = tabs && loadVideo && loadVideo->isEnabled() && dialog->findChild<QVideoWidget *>() &&
                            (bundled ? previews==125 : previews==0 && tabs->count()==1 && tabs->tabText(0)=="视频查看");
                        for (int tab = 0; tabs && tab < tabs->count(); ++tab) {
                            tabs->setCurrentIndex(tab);
                            settle();
                            for (auto scroll : dialog->findChildren<QScrollArea *>()) {
                                if (!scroll->isVisible())
                                    continue;
                                int overflow = scroll->horizontalScrollBar()->maximum();
                                valid = valid && overflow == 0;
                                details.append(Object{
                                    {"tab", tab}, {"horizontal_overflow", overflow}, {"previews", previews}});
                            }
                        }
                        tabs->setCurrentIndex(0);
                        settle();
                        dialog->grab().save(directory + "/reference-analysis.png");
                    } else if (dialog) {
                        auto rows = dialog->findChild<QTreeWidget *>();
                        valid = rows && rows->topLevelItemCount() == 1;
                    }
                    checks.append(Object{{"page", name}, {"passed", valid}, {"details", details}});
                    if (dialog)
                        dialog->accept();
                });
                for (auto button : archive_->findChildren<QPushButton *>())
                    if (button->isVisible() && button->text() == name) {
                        button->click();
                        break;
                    }
                settle();
            }
        }
        for (auto button : archive_->findChildren<QPushButton *>())
            if (button->isVisible() && button->text() == "进入导演对话") {
                button->click();
                break;
            }
        settle();
        checks.append(Object{{"size", suffix},
                             {"page", "workspace-entry"},
                             {"passed", root_->currentWidget() == workspace_ && stage_ == 0}});
        for (int stage = 0; stage < 7; ++stage) {
            showStage(stage);
            settle();
            if (stage == 1) {
                bool visible = true;
                for (const auto &key : {"kind", "width", "height", "fps", "targetDuration"}) {
                    const auto editor = qobject_cast<QLineEdit *>(inputs_.value(key));
                    const QJsonValue value = project_["spec"].toObject().value(key);
                    const auto expected = value.isString() ? value.toString() : QString::number(value.toDouble());
                    visible = visible && editor && content_->isAncestorOf(editor) && editor->isVisible() &&
                              editor->text() == expected;
                }
                checks.append(Object{{"page", "project-settings-controls"}, {"size", suffix}, {"passed", visible}});
            }
            grab().save(directory + QString("/stage-%1-").arg(stage) + suffix + ".png");
            checks.append(Object{{"size", suffix},
                                 {"stage", stage},
                                 {"visible", isVisible()},
                                 {"page_title", pageTitle_->text()},
                                 {"passed", isVisible() && scroll_->horizontalScrollBar()->maximum() == 0},
                                 {"horizontal_overflow", scroll_->horizontalScrollBar()->maximum() > 0}});
        }
        root_->setCurrentWidget(archive_);
    }
    QImage fixture(640, 360, QImage::Format_RGB32);
    fixture.fill(QColor("#e9e4d7"));
    {
        QPainter painter(&fixture);
        painter.setPen(QColor("#34352f"));
        QFont font("Resource Han Rounded CN");
        font.setPixelSize(28);
        painter.setFont(font);
        painter.drawText(fixture.rect(), Qt::AlignCenter, "UI REGRESSION\n本地合成测试图片");
    }
    auto fixturePath = dataRoot_ + "/chat-preview-fixture.png";
    require(fixture.save(fixturePath), "无法保存聊天预览测试图片");
    auto media = store_.ingest(id(p), fixturePath, probeMedia(fixturePath, appRoot_ + "/tools/ffmpeg.exe"));
    auto generation = store_.enqueue(id(p), "generation", {{"purpose", "asset"}});
    generation["status"] = "succeeded";
    generation["result"] = Object{{"media", Array{media}}, {"fixture", true}};
    store_.putJob(generation);
    auto agent = store_.enqueue(id(p), "agent", {{"text", "界面回归样例，请展示已落盘的测试图片。"}});
    agent["status"] = "succeeded";
    agent["result"] = Object{{"summary", "**界面回归样例**\n\n本地合成测试图片已经保存，可以打开查看。"},
                             {"actions", Array{Object{{"tool", "enqueue_generation"},
                                                      {"status", "executed"},
                                                      {"job_id", generation["id"]}}}}};
    store_.putJob(agent);
    resize(1440, 940);
    root_->setCurrentWidget(workspace_);
    showStage(0);
    settle();
    const auto waitForPreview = [&](const QString &mediaId) {
        const QUrl url("thumb:" + mediaId);
        const auto visible = [&] { return messages_->document()->resource(QTextDocument::ImageResource, url).isValid() &&
            messages_->document()->toHtml().contains("thumb:" + mediaId); };
        QElapsedTimer timeout;
        timeout.start();
        while (!visible() && timeout.elapsed() < 3000) {
            QEventLoop loop;
            QTimer::singleShot(15, &loop, &QEventLoop::quit);
            loop.exec();
        }
        return visible();
    };
    const bool previewReady = waitForPreview(id(media));
    checks.append(
        Object{{"page", "chat-media-result"},
               {"passed", previewReady && messages_->toPlainText().contains(media["name"].toString()) &&
                              messages_->horizontalScrollBar()->maximum() == 0},
               {"message_width", messages_->width()},
               {"horizontal_overflow", messages_->horizontalScrollBar()->maximum() > 0}});
    messages_->verticalScrollBar()->setValue(0);
    grab().save(directory + "/chat-results-1440x940.png");
    runComposerTests(directory, checks);
    {
        const auto original = project_;
        const Object a{{"id", "MoveA"}, {"scene_id", "MoveScene"}, {"title", "原镜甲"}, {"duration", 1}, {"asset_ids", Array{}}};
        const Object b{{"id", "MoveB"}, {"scene_id", "MoveScene"}, {"title", "原镜乙"}, {"duration", 2}, {"asset_ids", Array{}}};
        const Object c{{"id", "MoveC"}, {"scene_id", "MoveScene"}, {"title", "原镜丙"}, {"duration", 3}, {"asset_ids", Array{}}};
        auto bible = original["bible"].toObject();
        bible.remove("edit_plan"); bible.remove("direction_plan_contract");
        project_ = store_.save(id(project_), project_["revision"].toInt(), {{"shots", Array{a, b, c}},
            {"scenes", Array{Object{{"id", "MoveScene"}, {"title", "手动镜序"}, {"duration", 6}}}}, {"bible", bible}}, "镜头移动入口夹具");
        showStage(3); settle();
        auto up = findChild<QPushButton *>("moveShotUp-MoveB");
        bool legacy = up != nullptr;
        if (up) { up->click(); settle(); }
        legacy &= store_.get(id(project_))["shots"].toArray() == Array{b, a, c};
        auto down = findChild<QPushButton *>("moveShotDown-MoveB");
        legacy &= down != nullptr;
        if (down) { down->click(); settle(); }
        legacy &= store_.get(id(project_))["shots"].toArray() == Array{a, b, c};
        checks.append(Object{{"page", "shot-arrows-preserve-unique-records"}, {"passed", legacy}});
        bible["edit_plan"] = Object{{"schema", "direction-edit-plan/1"}, {"clips", Array{
            Object{{"id", "move-a"}, {"kind", "shot"}, {"scene_id", "MoveScene"}, {"shot_id", "MoveA"}, {"duration", 1}},
            Object{{"id", "move-title"}, {"kind", "title"}, {"scene_id", "MoveScene"}, {"text", "共同时间"}, {"duration", .5}},
            Object{{"id", "move-b"}, {"kind", "shot"}, {"scene_id", "MoveScene"}, {"shot_id", "MoveB"}, {"duration", 2}},
            Object{{"id", "move-c"}, {"kind", "shot"}, {"scene_id", "MoveScene"}, {"shot_id", "MoveC"}, {"duration", 3}}}}};
        bible["direction_plan_contract"] = Object{{"schema", "direction-production-plan/1"}, {"complete", true}, {"target_duration", 6.5}};
        project_ = store_.save(id(project_), project_["revision"].toInt(), {{"bible", bible},
            {"scenes", Array{Object{{"id", "MoveScene"}, {"duration", 6.5}}}}}, "规范计划手动移动夹具");
        const auto canonicalShots = project_["shots"].toArray();
        const Array canonicalMoved{canonicalShots[1], canonicalShots[0], canonicalShots[2]};
        showStage(3); settle();
        up = findChild<QPushButton *>("moveShotUp-MoveB");
        bool canonical = up != nullptr;
        if (up) { up->click(); settle(); }
        const auto moved = store_.get(id(project_));
        const auto clips = moved["bible"].toObject()["edit_plan"].toObject()["clips"].toArray();
        canonical &= moved["shots"].toArray() == canonicalMoved &&
            DirectionDesign::orderedShots(moved) == canonicalMoved &&
            clips[0].toObject()["shot_id"] == "MoveB" && clips[1].toObject()["id"] == "move-title" &&
            DirectionDesign::shotRanges(moved)["MoveA"].toObject()["start"] == 2.5;
        down = findChild<QPushButton *>("moveShotDown-MoveB");
        canonical &= down != nullptr;
        if (down) { down->click(); settle(); }
        canonical &= store_.get(id(project_))["shots"].toArray() == canonicalShots;
        checks.append(Object{{"page", "shot-arrows-sync-edit-plan-clock"}, {"passed", canonical},
            {"moved_shots", moved["shots"]}, {"moved_plan_clips", clips}, {"moved_ranges", DirectionDesign::shotRanges(moved)},
            {"after_down_shots", store_.get(id(project_))["shots"]}});
        project_ = store_.save(id(project_), project_["revision"].toInt(), {{"shots", original["shots"]},
            {"scenes", original["scenes"]}, {"bible", original["bible"]}}, "恢复界面回归样例");
    }
    {
        const Array characters{Object{{"name", "结构化人物测试"}, {"age", 18}}};
        auto analysis = project_["analysis"].toObject();
        analysis["characters"] = characters;
        analysis["structure"] = "结构化内容保存回归";
        auto bible = project_["bible"].toObject();
        bible["dialogue"] = Array{Object{{"id", "D01"}, {"speaker", "莉娜"}, {"start", 1.2}, {"end", 2.5},
                                        {"zh", "算了。"}, {"en", "Fine."}}};
        bible["emotion_table"] = Array{Object{{"range", "0–15"}, {"beat", "留下来施救"}, {"intensity", 5}, {"sound", "呼吸与振翅"}}};
        bible["generation_groups"] = Array{Object{{"id", "G01"}, {"start", 0}, {"end", 15}, {"reason", "保持动作因果"},
            {"reference_policy", "身份母板与几何参考"}, {"prompt", QString("实际执行正文与英文对白 Fine.\n").repeated(20)}}};
        project_ = store_.save(id(project_), project_["revision"].toInt(), {{"analysis", analysis}, {"bible", bible}}, "结构化表单测试");
        showStage(1);
        settle();
        auto editor = qobject_cast<QPlainTextEdit *>(inputs_["analysis-characters"]);
        checks.append(Object{{"page", "structured-analysis-visible"},
            {"passed", editor && editor->toPlainText().contains("结构化人物测试") && value("analysis-characters") == characters}});
        auto familyChoice = findChild<QComboBox *>("videoModelFamily");
        checks.append(Object{{"page", "model-choice-in-design"},
            {"passed", familyChoice && familyChoice->isVisible() && findChild<QPushButton *>("chooseVideoModel") &&
                findChild<QPushButton *>("videoModelEntry") &&
                familyChoice->currentData().toString() == ModelSelection::state(project_)["family"].toString()}});
        const auto originalSelection = ModelSelection::state(project_);
#if !FBWX_DEVELOPER_BUILD
        const auto previousCatalog = store_.setting("desktop-media-catalog");
        const auto currentIdentity = store_.setting("canvas-session").value("identity_epoch");
        const auto originalEditorText = editor->toPlainText();
        editor->setPlainText(originalEditorText + " ");
        const auto dirtyText = editor->toPlainText();
        store_.setSetting("desktop-media-catalog", {{"identity_epoch", currentIdentity}, {"models", Array{
            Object{{"id", "wan3-smoke-catalog"}, {"name", "异步目录测试线路"}, {"configured", true},
                {"output", "video"}, {"family", "wan3"}}}}});
        emit cloud_->identityChanged();
        settle();
        auto lateRoute = findChild<QComboBox *>("videoModelRoute");
        checks.append(Object{{"page", "late-model-catalog-preserves-unsaved-design"}, {"passed",
            lateRoute && lateRoute->findData(QString("wan3-smoke-catalog")) >= 0 &&
            editor == inputs_["analysis-characters"] && editor->toPlainText() == dirtyText && dirty_},
            {"route_count", lateRoute ? lateRoute->count() : 0}, {"dirty", dirty_},
            {"family", familyChoice->currentData().toString()}});
        store_.setSetting("desktop-media-catalog", {});
        emit cloud_->identityChanged();
        settle();
        checks.append(Object{{"page", "cleared-account-catalog-removes-old-routes"}, {"passed",
            lateRoute->findData(QString("wan3-smoke-catalog")) < 0 && editor->toPlainText() == dirtyText && dirty_}});
        store_.setSetting("desktop-media-catalog", previousCatalog);
        editor->setPlainText(originalEditorText);
        dirty_ = false;
        emit cloud_->identityChanged();
        settle();
#endif
        familyChoice->setCurrentIndex(familyChoice->findData("sd2.5"));
        findChild<QPushButton *>("chooseVideoModel")->click();
        settle();
        checks.append(Object{{"page", "model-choice-persists-from-ui"},
            {"passed", ModelSelection::state(store_.get(id(project_)))["family"] == "sd2.5" &&
                project_["analysis"].toObject()["characters"].toArray() == characters}});
        familyChoice = findChild<QComboBox *>("videoModelFamily");
        familyChoice->setCurrentIndex(familyChoice->findData(originalSelection["family"].toString()));
        auto routeChoice = findChild<QComboBox *>("videoModelRoute");
        routeChoice->setCurrentIndex(qMax(0, routeChoice->findData(originalSelection["route"].toString())));
        findChild<QPushButton *>("chooseVideoModel")->click();
        settle();
        checks.append(Object{{"page", "model-choice-switch-has-new-version"},
            {"passed", ModelSelection::state(project_)["family"] == originalSelection["family"] &&
                ModelSelection::state(project_)["selection_id"] != originalSelection["selection_id"]}});
        bool unifiedSkillMenu = false;
        QTimer::singleShot(0, this, [&] {
            if (auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                // v0.15+: the first entry stays the unified director system; installed Pack skills follow a separator.
                unifiedSkillMenu = !menu->actions().isEmpty() && menu->actions().first()->text().startsWith("导演创作");
                menu->close();
            }
        });
        findChild<QPushButton *>("directorSkills")->click();
        checks.append(Object{{"page", "single-director-skill-entry"}, {"passed", unifiedSkillMenu}});
        grab().save(directory + "/model-choice-design.png");
        const auto originalBilledJob = store_.job(id(generation));
        auto billedJob = originalBilledJob;
        billedJob["billing"] = Object{{"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"ledger_ref", "isolated-billing-ui"},
            {"model_name", "计费回归模型"}, {"usage_cost_micros", 9090000}, {"actual_charge_micros", QJsonValue()},
            {"refund_amount_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}, {"state", "metered"}};
        store_.putJob(billedJob);
        bool billingVisible = false;
        QTimer::singleShot(0, this, [&] {
            if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                const auto table = dialog->findChild<QTableWidget *>("billingTable");
                const auto totals = dialog->findChild<QLabel *>("billingTotals");
                billingVisible = dialog->objectName() == "billingDialog" && table && table->rowCount() > 0 && totals &&
                    totals->text().contains("¥9.09") && !totals->text().contains("已确认扣费") && !totals->text().contains("积分");
                dialog->grab().save(directory + "/billing-details.png");
                dialog->accept();
            }
        });
        findChild<QPushButton *>("billingDetails")->click();
        checks.append(Object{{"page", "billing-receipt-visible"}, {"passed", billingVisible}});
        store_.putJob(originalBilledJob);
        findChild<QPushButton *>("saveDirection")->click();
        settle();
        const auto actual = store_.get(id(project_))["analysis"].toObject();
        checks.append(Object{{"page", "structured-analysis-save-roundtrip"},
            {"passed", actual["characters"] == characters && actual["structure"] == "结构化内容保存回归"}});
        const auto savedBible = store_.get(id(project_))["bible"].toObject();
        checks.append(Object{{"page", "execution-content-save-roundtrip"},
            {"passed", savedBible["dialogue"] == bible["dialogue"] && savedBible["generation_groups"] == bible["generation_groups"]}});
        for (const auto &size : sizes) {
            resize(size);
            auto document = findChild<QTextBrowser *>("directorExecution");
            for (auto candidate : content_->findChildren<QTabWidget *>())
                for (int i = 0; i < candidate->count(); ++i)
                    if (candidate->tabText(i) == "对白、节奏与制作分组") candidate->setCurrentIndex(i);
            settle();
            checks.append(Object{{"page", "execution-content-visible"}, {"size", QString::number(size.width())},
                {"passed", document && document->isVisible() && document->toPlainText().contains("Fine.") &&
                           document->toPlainText().contains("G01") && document->horizontalScrollBar()->maximum() == 0}});
            if (size.width() == 1440) grab().save(directory + "/director-execution.png");
        }
        auto directionTabs = content_->findChild<QTabWidget *>("directionTabs");
        if (directionTabs) directionTabs->setCurrentIndex(2);
        auto live = store_.get(id(project_));
        store_.save(id(project_), live["revision"].toInt(), {{"title", "后台归档后页签保持"}}, "后台刷新回归");
        refresh();
        settle();
        directionTabs = content_->findChild<QTabWidget *>("directionTabs");
        checks.append(Object{{"page", "execution-tab-survives-background-project-update"},
            {"passed", directionTabs && directionTabs->currentIndex() == 2}});
        showStage(0);
        settle();
    }
    // Exercise the previously broken controls with real text metrics at each size.
    for (const auto &size : sizes) {
        resize(size);
        showStage(0);
        settle();
        auto editor = modelPicker_->lineEdit();
        auto modelName = modelPicker_->currentText();
        int needed = QFontMetrics(editor->font()).horizontalAdvance(modelName);
        int available =
            editor->contentsRect().width() - editor->textMargins().left() - editor->textMargins().right() - 4;
        int textHeight = QFontMetrics(editor->font()).height();
        checks.append(Object{{"page", "model-name-unclipped"},
                             {"size", QString("%1x%2").arg(size.width()).arg(size.height())},
                             {"passed", available >= needed && editor->height() >= textHeight &&
                                            editor->cursorPosition() == 0},
                             {"required_width", needed},
                             {"available_width", available},
                             {"required_height", textHeight},
                             {"available_height", editor->height()},
                             {"cursor_position", editor->cursorPosition()}});
        modelPicker_->grab().save(directory + QString("/model-name-%1.png").arg(size.width()));
        for (int stage = 0; stage < 7; ++stage) {
            showStage(stage);
            nav_[stage]->setFocus();
            settle();
            if (stage == 5) {
                nav_[stage]->grab().save(directory + QString("/navigation-focused-%1.png").arg(size.width()));
                grab().save(directory + QString("/queue-focused-%1.png").arg(size.width()));
            }
            checks.append(Object{{"page", "focused-stage-navigation"},
                                 {"stage", stage},
                                 {"passed", nav_[stage]->isChecked() && nav_[stage]->isVisible() &&
                                                scroll_->horizontalScrollBar()->maximum() == 0}});
        }
    }
    resize(1440, 940);
    root_->setCurrentWidget(archive_);
    archive_->setProjects(store_.projects(), project_);
    archive_->findChild<QPushButton *>("archiveCategory3")->click();
    {
        QEventLoop wait;
        QTimer::singleShot(500, &wait, &QEventLoop::quit);
        wait.exec();
    }
    auto records = archive_->records(3);
    bool readableQueue = records.size() == 1 && !archive_->fileNumber_->text().contains("job-");
    for (const auto &record : records)
        readableQueue =
            readableQueue && record["title"] != "agent" && !record["label"].toString().contains("job-");
    checks.append(Object{{"page", "archive-production-labels"},
                         {"passed", readableQueue},
                         {"record_count", records.size()},
                         {"gpu", archive_->renderer_}});
    grab().save(directory + "/archive-readable-queue.png");
    root_->setCurrentWidget(workspace_);
    showStage(0);
    settle();
    // A later streamed response must preserve completed messages, selection and images.
    auto priorPlain = messages_->toPlainText();
    QTextCursor selection(messages_->document());
    selection.setPosition(0);
    selection.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 8);
    messages_->setTextCursor(selection);
    auto second = store_.enqueue(id(p), "agent", {{"text", "第二轮增量显示验证"}});
    second["status"] = "succeeded";
    second["result"] = Object{{"summary", "第二轮回复初始文本"}};
    store_.putJob(second);
    refresh();
    settle();
    for (int update = 0; update < 6; ++update) {
        second["result"] = Object{{"summary", QString("第二轮回复持续更新 %1").arg(update)}};
        store_.putJob(second);
        refresh();
        settle();
    }
    auto content = messages_->toPlainText();
    checks.append(Object{{"page", "incremental-chat-retains-history"},
                         {"passed", content.contains("第二轮回复持续更新 5") &&
                                        content.count("第二轮增量显示验证") == 1 &&
                                        content.count("本地合成测试图片已经保存") == 1 &&
                                        content.contains(media["name"].toString())}});
    bool grayscale = true;
    int edgePixels = 0, chromaticPixels = 0;
    Array fontDiagnostics;
    for (auto widget : QList<QWidget *>{messages_, modelPicker_->lineEdit(), nav_[5], composer_}) {
        fontDiagnostics.append(Object{{"widget", widget->metaObject()->className()},
                                      {"strategy", int(widget->font().styleStrategy())},
                                      {"hinting", int(widget->font().hintingPreference())},
                                      {"font", widget->font().family()}});
        QImage probe(QSize(800, 100) * devicePixelRatioF(), QImage::Format_RGB32);
        probe.setDevicePixelRatio(devicePixelRatioF());
        probe.fill(Qt::white);
        QPainter painter(&probe);
        painter.setPen(Qt::black);
        painter.setFont(widget->font());
        painter.drawText(QRect(8, 8, 780, 84), Qt::AlignVCenter,
                         "导演工作区 字体边缘 deepseek-flash 0123456789");
        painter.end();
        for (int y = 0; y < probe.height(); ++y)
            for (int x = 0; x < probe.width(); ++x) {
                auto pixel = probe.pixel(x, y);
                int r = qRed(pixel), g = qGreen(pixel), b = qBlue(pixel);
                if (r > 0 && r < 255)
                    ++edgePixels;
                if (qMax(r, qMax(g, b)) - qMin(r, qMin(g, b)) > 1)
                    ++chromaticPixels;
            }
    }
    grayscale = chromaticPixels == 0 && edgePixels > 100;
    checks.append(Object{{"page", "font-grayscale-antialias"},
                         {"passed", grayscale},
                         {"chromatic_edge_pixels", chromaticPixels},
                         {"antialiased_pixels", edgePixels},
                         {"dpi_scale", devicePixelRatioF()},
                         {"fonts", fontDiagnostics}});
    auto menu = messages_->createStandardContextMenu();
    menu->ensurePolished();
    menu->adjustSize();
    menu->grab().save(directory + "/chat-context-menu.png");
    delete menu;
    // Open and close the actual settings dialog without changing credentials.
#if FBWX_DEVELOPER_BUILD
    QTimer::singleShot(0, this, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        bool valid = dialog;
        if (dialog) {
            auto tabs = dialog->findChild<QTabWidget *>();
            valid = valid && tabs && tabs->count() >= 4;
            for (auto role : {"asset", "storyboard"}) {
                const auto expected = CanvasProviders::imageModel(store_, engine_.appRoot(), role)["id"].toString();
                auto picker = dialog->findChild<QComboBox *>(QString("settings-image-role-") + role);
                valid = valid && picker && picker->currentData().toString() == expected;
            }
            if (tabs)
                for (int i = 0; i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    settle();
                    dialog->grab().save(directory + QString("/settings-%1.png").arg(i));
                }
            dialog->reject();
        }
        checks.append(Object{{"page", "settings-tabs"}, {"passed", valid}});
    });
    settings();
#else
    bool hasVisibleDeveloperMenu = false;
    for (auto control : findChildren<QPushButton *>("developerTools"))
        hasVisibleDeveloperMenu = hasVisibleDeveloperMenu || control->isVisible();
    checks.append(Object{{"page", "release-service-settings-protected"},
        {"passed", !hasVisibleDeveloperMenu && !Access::developerTools()}});
#endif
    settle();
    Array testAssets, testShots;
    for (int i = 0; i < 4; ++i) {
        auto aid = QString("UIA%1").arg(i + 1), sid = QString("UIS%1").arg(i + 1);
        testAssets.append(Object{
            {"id", aid},
            {"title", QString("本地验证资产 %1").arg(i + 1)},
            {"kind", "character"},
            {"description", "用于验证已有资产、中文说明与版本操作的界面布局。"},
            {"versions", Array{Object{{"id", "V1"}, {"media_id", media["id"]}, {"label", "本地测试版本"}}}},
            {"adopted", "V1"}});
        testShots.append(Object{{"id", sid},
                                {"title", QString("本地验证镜头 %1").arg(i + 1)},
                                {"duration", 4},
                                {"intent", "查看实际保存的导演成果"},
                                {"action", "人物打开木门，另一人回头。"},
                                {"asset_ids", Array{aid}},
                                {"storyboard", media["id"]}});
    }
    project_ = store_.save(id(project_), project_["revision"].toInt(),
                           {{"assets", testAssets},
                            {"shots", testShots},
                            {"timeline", Array{Object{{"id", "UIT1"},
                                                      {"track", "video"},
                                                      {"media_id", media["id"]},
                                                      {"title", "预览测试图"},
                                                      {"start", 0},
                                                      {"in", 0},
                                                      {"out", 4}}}}},
                           "界面验证填充数据");
    for (const auto &size : sizes) {
        resize(size);
        for (int stage = 1; stage < 7; ++stage) {
            showStage(stage);
            settle();
            checks.append(Object{{"page", "populated-stage"},
                                 {"stage", stage},
                                 {"size", QString("%1x%2").arg(size.width()).arg(size.height())},
                                 {"passed", scroll_->horizontalScrollBar()->maximum() == 0},
                                 {"horizontal_overflow", scroll_->horizontalScrollBar()->maximum()}});
            grab().save(directory + QString("/populated-%1-%2.png").arg(stage).arg(size.width()));
        }
    }
    showStage(4);
    clock_ = 1;
    syncPreview();
    settle();
    syncPreview();
    auto previewKey = image_->pixmap().cacheKey();
    for (int i = 0; i < 30; ++i) {
        clock_ = 1. + i * .02;
        syncPreview();
    }
    checks.append(Object{{"page", "playback-reuses-decoded-image"},
                         {"passed", !image_->pixmap().isNull() && image_->pixmap().cacheKey() == previewKey},
                         {"pixmap_loaded", !image_->pixmap().isNull()},
                         {"before_key", QString::number(previewKey)},
                         {"after_key", QString::number(image_->pixmap().cacheKey())}});
    seek_->setValue(2500);
    const bool seekUpdated = std::abs(clock_ - 2.5) < .0001 && playClock_->text().startsWith("00:00:02:12");
    playing_ = true;
    clock_ = 3;
    syncPreview();
    checks.append(Object{{"page", "playback-keyboard-accessibility-seek"},
        {"passed", seekUpdated && playing_ && seek_->value() == 3000},
        {"seek_updates_preview_clock", seekUpdated}, {"playback_clock_updates_keep_playing", playing_}});
    stopPlayback();
    try {
        auto fixtureProject = project_;
        fixtureProject["timeline"] = Array{Object{{"id", "review-fixture"}, {"track", "video"},
            {"media_id", media["id"]}, {"start", 0}, {"in", 0}, {"out", 2}, {"volume", 1}}};
        const auto result = exportFilm(store_, fixtureProject, engine_.ffmpeg(), false, {}, [](const QString &) {});
        const auto path = store_.root() + "/exports/" + result["directory"].toString() + "/review.mp4";
        const auto video = store_.ingest(id(project_), path, probeMedia(path, engine_.ffmpeg()));
        bool controlsValid = false, seekChanged = false;
        QTimer::singleShot(500, this, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto summary = dialog->findChild<QLabel *>("mediaReviewSummary");
            auto kind = dialog->findChild<QComboBox *>("mediaReviewKind");
            auto state = dialog->findChild<QComboBox *>("mediaReviewState");
            auto evidence = dialog->findChild<QPlainTextEdit *>("mediaReviewEvidence");
            auto method = dialog->findChild<QComboBox *>("mediaReviewMethod");
            auto seek = dialog->findChild<QSlider *>("mediaReviewSeek");
            auto player = dialog->findChild<QMediaPlayer *>("mediaReviewPlayer");
            auto save = dialog->findChild<QPushButton *>("mediaReviewSave");
            auto tools = dialog->findChild<QPushButton *>("mediaReviewToggle");
            const auto original = dialog->findChild<QPushButton *>("mediaSaveOriginal");
            controlsValid = summary && kind && state && evidence && method && seek && player && save &&
                tools && original && original->isVisible() && !kind->isVisible();
            if (tools) tools->click();
            controlsValid = controlsValid && kind->isVisible();
            if (!controlsValid) { dialog->reject(); return; }
            seek->setValue(1000);
            seekChanged = player->position() == 1000;
            kind->setCurrentIndex(kind->findData("visual"));
            state->setCurrentIndex(state->findData("failed"));
            evidence->setPlainText("合成UI回归检查，记录具体返修观察");
            method->setCurrentIndex(method->findData("image_or_frame_samples"));
            dialog->grab().save(directory + "/media-review-entry.png");
            save->click();
        });
        reviewMedia(video["id"].toString());
        const auto review = Store::latestReview(store_.get(id(project_)), "visual", video["id"].toString());
        checks.append(Object{{"page", "media-review-method-hash-save"}, {"passed", controlsValid &&
            review["status"] == "failed" && review["method"] == "image_or_frame_samples" && review["media_sha256"] == video["sha256"]}});
        checks.append(Object{{"page", "media-review-accessibility-seek"}, {"passed", seekChanged}});
        bool visibleFailure = false;
        QTimer::singleShot(100, this, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            const auto summary = dialog->findChild<QLabel *>("mediaReviewSummary");
            visibleFailure = summary && summary->text().contains("需返修");
            dialog->grab().save(directory + "/media-review-readback.png");
            if (auto inspect = dialog->findChild<QPushButton *>("mediaReviewInspect")) inspect->click();
            dialog->reject();
        });
        reviewMedia(video["id"].toString());
        checks.append(Object{{"page", "media-review-latest-failure-visible"}, {"passed", visibleFailure}});
        Object inspection;
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 15000) {
            for (const auto &value : store_.jobs(id(project_))) {
                const auto job = value.toObject();
                if (job["kind"] == "inspect" && job["payload"].toObject()["media_id"] == video["id"])
                    inspection = job;
            }
            if (inspection["status"] == "succeeded" || inspection["status"] == "failed") break;
            QCoreApplication::processEvents();
            QThread::msleep(20);
        }
        const auto inspected = inspection["result"].toObject();
        checks.append(Object{{"page", "media-review-native-inspection-queue"}, {"passed", inspection["status"] == "succeeded" &&
            inspected["fullDecode"].toBool() && inspected["frame_observation"].toObject()["samples"].toArray().size() == 8 &&
            inspected["media"].toArray().size() == 1 &&
            Store::latestReview(store_.get(id(project_)), "visual", video["id"].toString())["status"] == "failed"},
            {"error", inspection["error"]}});
    } catch (const std::exception &error) {
        checks.append(Object{{"page", "media-review-integration"}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
    }
    resize(1440, 940);
    // Capture WorkflowStudio 2D DAG Canvas (AI Text-to-DAG + paused at human_gate + completed run) & H3Workbench
    openWorkflowStudio();
    settle();
    {
        auto *aiInput = workflowStudio_->findChild<QLineEdit *>("workflowAiPromptInput");
        auto *aiBtn = workflowStudio_->findChild<QPushButton *>("workflowAiCompileBtn");
        auto *tcBtn = workflowStudio_->findChild<QPushButton *>("workflowTimecodePatchBtn");
        auto *goodBtn = workflowStudio_->findChild<QPushButton *>("workflowPreferGoodBtn");
        auto *badBtn = workflowStudio_->findChild<QPushButton *>("workflowPreferBadBtn");
        bool aiCompiledOk = false;
        if (aiInput && aiBtn) {
            aiInput->setText("本机草稿先生成两版A/B对比图，人工审核门禁后合成15秒带配音成片");
            aiBtn->click();
            settle();
            grab().save(directory + "/workflow-studio-ai-dag.png");
            if (goodBtn) {
                goodBtn->click();
                settle();
            }
            if (auto *runBtn = workflowStudio_->findChild<QPushButton *>("primary")) {
                runBtn->click();
                settle();
                grab().save(directory + "/workflow-studio-dag-paused.png");
                for (auto *b : workflowStudio_->findChildren<QPushButton *>()) {
                    if (b->text().contains("批准")) {
                        b->click();
                        settle();
                        break;
                    }
                }
            }
            aiCompiledOk = true;
        }
        checks.append(Object{{"page", "workflow-studio-v025-frontier-controls"},
                             {"passed", aiCompiledOk && tcBtn != nullptr && goodBtn != nullptr && badBtn != nullptr}});
    }
    grab().save(directory + "/workflow-studio.png");
    H3Workbench::saveConfig(store_, {{"studio_url", "http://127.0.0.1:17860/"}, {"auto_start", false}});
    openH3Workbench();
    settle();
    grab().save(directory + "/h3-workbench.png");
    root_->setCurrentWidget(workspace_);
    showStage(0);
    settle();
    messages_->verticalScrollBar()->setValue(0);
    grab().save(directory + "/workspace-final.png");
    {
        auto batch = store_.enqueue(id(p), "agent", {{"text", "制作广告素材，给我看每一张图。"}});
        batch["status"] = "succeeded";
        batch["result"] = Object{{"summary", "这一批资产已提交。"},
            {"actions", Array{Object{{"tool", "enqueue_asset_batch"}, {"status", "executed"}}}}};
        store_.putJob(batch);
        Array tasks, outputs;
        for (int i = 0; i < 4; ++i) {
            QImage sample(3000, 2000, QImage::Format_RGB32);
            sample.fill(QColor::fromHsv(40 + i * 60, 200, 180));
            const auto filename = dataRoot_ + QString("/ad-asset-%1.png").arg(i);
            require(sample.save(filename), "无法保存批量广告资产夹具");
            outputs.append(store_.ingest(id(p), filename, {{"kind", "image"}, {"name", QString("广告素材 %1").arg(i + 1)}}));
            auto task = store_.enqueue(id(p), "generation", {{"purpose", "asset"}, {"plan", Object{{"target_context", Object{
                {"item", Object{{"title", QString("广告资产 %1").arg(i + 1)}}}}}}}});
            task["origin_agent_job"] = batch["id"];
            task["status"] = "running";
            store_.putJob(task);
            tasks.append(task);
        }
        refresh();
        const bool shownWhileRunning = messages_->toPlainText().contains("广告资产 4") && messages_->toPlainText().contains("执行中");
        for (int i = 0; i < tasks.size(); ++i) {
            auto task = tasks[i].toObject();
            task["status"] = "succeeded";
            task["result"] = Object{{"media", Array{outputs[i]}}};
            store_.putJob(task);
        }
        const auto detached = outputs.first().toObject();
        require(QFile::remove(store_.mediaPath(id(detached), id(p))), "无法模拟缺少本地原图");
        QElapsedTimer render;
        render.start();
        refresh();
        const double textMs = render.nsecsElapsed() / 1e6;
        const auto text = messages_->toPlainText();
        const auto lastImage = id(outputs.last().toObject());
        const bool linksBeforePreview = text.contains("广告素材 1") && text.contains("广告素材 4") &&
            !messages_->document()->toHtml().contains("thumb:" + lastImage);
        const bool lastReady = waitForPreview(lastImage);
        bool allAvailableVisible = lastReady;
        for (int i = 1; i < outputs.size(); ++i) allAvailableVisible &= waitForPreview(id(outputs[i].toObject()));
        render.restart();
        for (int i = 1; i < outputs.size(); ++i) {
            QImageReader reader(store_.mediaPath(id(outputs[i].toObject()), id(p)));
            reader.setScaledSize(reader.size().scaled(560, 340, Qt::KeepAspectRatio));
            require(!reader.read().isNull(), "同步解码对照样本无效");
        }
        checks.append(Object{{"page", "chat-batch-assets-retain-results"},
            {"passed", shownWhileRunning && linksBeforePreview && allAvailableVisible},
            {"text_refresh_ms", textMs}, {"same_images_synchronous_decode_only_ms", render.nsecsElapsed() / 1e6}});
    }
    bool passed = true;
    for (const auto &check : checks)
        passed = passed && check.toObject()["passed"].toBool();
    writeBytes(directory + "/native-ui-smoke.json",
               json(Object{{"passed", passed},
                           {"checks", checks},
                           {"scope", "isolated synthetic project, actual native QWidget rendering and normal "
                                     "homepage buttons at three window sizes"}},
                    true));
    QCoreApplication::exit(passed ? 0 : 1);
}



