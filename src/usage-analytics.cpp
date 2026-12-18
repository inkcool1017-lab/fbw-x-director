#include "usage-analytics.h"

#include "billing.h"
#include "local-provider.h"
#include "workflow-engine.h"
#include <QDateTime>
#include <QTemporaryDir>
#include <algorithm>

namespace UsageAnalytics {
namespace {

QString csvCell(QString value) {
    value.replace('"', "\"\"");
    if (value.contains(',') || value.contains('"') || value.contains('\n') || value.contains('\r')) {
        return "\"" + value + "\"";
    }
    return value;
}

struct ProviderBucket {
    QString id;
    QString name;
    QString deployment{"online"};
    int calls = 0;
    int successes = 0;
    int failures = 0;
    double cny = 0.0;
    double usd = 0.0;
    double totalLatencyMs = 0.0;
    int latencySamples = 0;
};

} // namespace

Object summarize(Store &store, const QString &projectId) {
    QMap<QString, LocalProviders::Provider> providerMap;
    for (const auto &entry : LocalProviders::load(store)) {
        bool ok = false;
        const auto p = LocalProviders::Provider::fromJson(entry.toObject(), &ok);
        if (ok) providerMap.insert(p.id, p);
    }

    QMap<QString, ProviderBucket> byProvider;
    for (auto it = providerMap.begin(); it != providerMap.end(); ++it) {
        ProviderBucket b;
        b.id = it->id;
        b.name = it->name;
        b.deployment = it->deployment;
        const auto tel = LocalProviders::telemetry(store, it->id);
        const double ewma = tel["ewma_latency_ms"].toDouble(0.0);
        if (ewma > 0.0) {
            b.totalLatencyMs = ewma;
            b.latencySamples = 1;
        }
        byProvider.insert(it->id, b);
    }

    QList<Object> targetProjects;
    if (!projectId.trimmed().isEmpty()) {
        try {
            targetProjects.append(store.get(projectId));
        } catch (...) {
        }
    } else {
        for (const auto &entry : store.projects()) {
            const QString pid = entry.toObject()["id"].toString();
            try {
                targetProjects.append(store.get(pid));
            } catch (...) {
            }
        }
    }

    int totalCalls = 0;
    int succeededCalls = 0;
    int failedCalls = 0;
    int cacheHits = 0;
    int qcFirstPass = 0;
    int qcEvaluated = 0;
    double inputTokens = 0.0;
    double outputTokens = 0.0;
    int imageCount = 0;
    int videoCount = 0;
    int audioCount = 0;
    double totalCny = 0.0;
    double totalUsd = 0.0;
    int onlineCalls = 0;
    int localCalls = 0;
    int remoteCalls = 0;
    Array ledgerRows;
    Array projectRows;

    auto bumpTopology = [&](const QString &dep) {
        if (dep == "local") ++localCalls;
        else if (dep == "remote_server") ++remoteCalls;
        else ++onlineCalls;
    };

    for (const auto &proj : targetProjects) {
        const QString pid = proj["id"].toString();
        const QString title = proj["title"].toString(pid);
        const auto jobs = store.jobs(pid);
        const auto media = store.media(pid);
        const auto billing = Billing::summarize(proj, jobs);

        int projCalls = 0;
        double projCny = 0.0;
        double projUsd = 0.0;
        int projImages = 0, projVideos = 0, projAudios = 0;
        for (const auto &mVal : media) {
            const QString kind = mVal.toObject()["kind"].toString();
            if (kind == "image") ++projImages;
            else if (kind == "video") ++projVideos;
            else if (kind == "audio") ++projAudios;
        }
        imageCount += projImages;
        videoCount += projVideos;
        audioCount += projAudios;

        // 1. Billing rows (both cloud receipts & local BYOK jobs)
        for (const auto &rVal : billing["rows"].toArray()) {
            const auto row = rVal.toObject();
            ++totalCalls;
            ++projCalls;
            const QString state = row["state"].toString();
            const bool isFail = state.contains("fail") || state == "refunded";
            if (isFail) ++failedCalls;
            else ++succeededCalls;

            const QString unit = row["unit"].toString("CNY");
            double costMicros = 0.0;
            if (row["charged"].isDouble()) costMicros = row["charged"].toDouble();
            else if (row["metered"].isDouble()) costMicros = row["metered"].toDouble();
            else if (row["metered_estimate"].isDouble()) costMicros = row["metered_estimate"].toDouble();
            else if (row["estimated"].isDouble()) costMicros = row["estimated"].toDouble();
            const double cost = costMicros / 1000000.0;

            const bool isLocalOwned = row["credential_owner"].toString() == "user" || state == "local";
            const QString dep = isLocalOwned ? QStringLiteral("local") : QStringLiteral("online");
            bumpTopology(dep);

            if (unit == "USD") {
                totalUsd += cost;
                projUsd += cost;
            } else {
                totalCny += cost;
                projCny += cost;
            }
            if (row["input_tokens"].isDouble()) inputTokens += row["input_tokens"].toDouble();
            if (row["output_tokens"].isDouble()) outputTokens += row["output_tokens"].toDouble();

            const QString modelName = row["model"].toString("未标记模型");
            auto &bucket = byProvider[modelName];
            if (bucket.id.isEmpty()) {
                bucket.id = modelName;
                bucket.name = modelName;
                bucket.deployment = dep;
            }
            bucket.calls += 1;
            if (isFail) bucket.failures += 1;
            else bucket.successes += 1;
            if (unit == "USD") bucket.usd += cost;
            else bucket.cny += cost;

            ledgerRows.append(Object{{"created", row["created"]},
                                     {"project_id", pid},
                                     {"project_title", title},
                                     {"source", "task"},
                                     {"task", row["task"]},
                                     {"model", modelName},
                                     {"deployment", dep},
                                     {"status", state},
                                     {"unit", unit},
                                     {"cost", cost},
                                     {"input_tokens", row["input_tokens"]},
                                     {"output_tokens", row["output_tokens"]}});
        }

        // 2. Workflow DAG runs (nodes, cache hits, hybrid topology, latency, estimated provider cost)
        const auto runs = WorkflowEngine::listRuns(store, pid);
        for (const auto &runVal : runs) {
            const auto run = runVal.toObject();
            const auto states = run["node_states"].toObject();
            const QString wfName = run["workflow_name"].toString(run["workflow_id"].toString());
            for (auto it = states.begin(); it != states.end(); ++it) {
                const auto st = it.value().toObject();
                const QString status = st["status"].toString();
                if (status == "pending" || status == "waiting_approval") continue;

                const QString pidNode = st["provider_id"].toString("builtin-local");
                const QString dep = st["deployment"].toString(
                    providerMap.contains(pidNode) ? providerMap[pidNode].deployment : QStringLiteral("local"));

                if (status == "cached") {
                    ++cacheHits;
                    continue;
                }

                ++totalCalls;
                ++projCalls;
                bumpTopology(dep);
                const bool ok = (status == "passed" || status == "approved");
                if (ok) ++succeededCalls;
                else ++failedCalls;

                ++qcEvaluated;
                if (ok && st["attempts"].toInt(1) <= 1) ++qcFirstPass;

                double nodeCost = 0.0;
                QString unit = "CNY";
                QString displayModel = pidNode;
                if (providerMap.contains(pidNode)) {
                    const auto &p = providerMap[pidNode];
                    displayModel = p.name;
                    unit = p.currency.isEmpty() ? QStringLiteral("CNY") : p.currency;
                    nodeCost = double(p.priceMicros) / 1000000.0;
                }
                if (unit == "USD") {
                    totalUsd += nodeCost;
                    projUsd += nodeCost;
                } else {
                    totalCny += nodeCost;
                    projCny += nodeCost;
                }

                auto &bucket = byProvider[pidNode];
                if (bucket.id.isEmpty()) {
                    bucket.id = pidNode;
                    bucket.name = displayModel;
                    bucket.deployment = dep;
                }
                bucket.calls += 1;
                if (ok) bucket.successes += 1;
                else bucket.failures += 1;
                if (st["latency_ms"].toDouble(0.0) > 0.0) {
                    bucket.totalLatencyMs += st["latency_ms"].toDouble();
                    bucket.latencySamples += 1;
                }
                if (unit == "USD") bucket.usd += nodeCost;
                else bucket.cny += nodeCost;

                ledgerRows.append(Object{{"created", st["updated_at"].toDouble(run["updated_at"].toDouble())},
                                         {"project_id", pid},
                                         {"project_title", title},
                                         {"source", "workflow"},
                                         {"task", wfName + " · " + it.key()},
                                         {"model", displayModel},
                                         {"deployment", dep},
                                         {"status", status},
                                         {"unit", unit},
                                         {"cost", nodeCost},
                                         {"latency_ms", st["latency_ms"]}});
            }
        }

        projectRows.append(Object{{"project_id", pid},
                                  {"title", title},
                                  {"shots", proj["shots"].toArray().size()},
                                  {"images", projImages},
                                  {"videos", projVideos},
                                  {"audios", projAudios},
                                  {"calls", projCalls},
                                  {"cost_cny", projCny},
                                  {"cost_usd", projUsd}});
    }

    QList<ProviderBucket> sortedProviders = byProvider.values();
    std::sort(sortedProviders.begin(), sortedProviders.end(), [](const ProviderBucket &a, const ProviderBucket &b) {
        if (a.calls != b.calls) return a.calls > b.calls;
        return a.name < b.name;
    });

    Array providerBreakdown;
    for (const auto &b : sortedProviders) {
        if (b.calls == 0 && !providerMap.contains(b.id)) continue;
        providerBreakdown.append(Object{
            {"id", b.id},
            {"name", b.name},
            {"deployment", b.deployment},
            {"calls", b.calls},
            {"successes", b.successes},
            {"failures", b.failures},
            {"success_rate", b.calls > 0 ? double(b.successes) / double(b.calls) : 1.0},
            {"avg_latency_ms", b.latencySamples > 0 ? b.totalLatencyMs / double(b.latencySamples) : 0.0},
            {"cost_cny", b.cny},
            {"cost_usd", b.usd}});
    }

    // Estimate cost saved by local/remote GPU + cache hits (conservative baseline ¥0.05/call)
    const int freeOrCachedCalls = localCalls + remoteCalls + cacheHits;
    const double estimatedSavedCny = double(freeOrCachedCalls) * 0.05;

    return Object{
        {"schema", "fbwx-usage-analytics/1"},
        {"scope_project_id", projectId},
        {"summary", Object{{"total_calls", totalCalls},
                           {"succeeded_calls", succeededCalls},
                           {"failed_calls", failedCalls},
                           {"cache_hits", cacheHits},
                           {"qc_first_pass_rate", qcEvaluated > 0 ? double(qcFirstPass) / double(qcEvaluated) : 1.0},
                           {"input_tokens", inputTokens},
                           {"output_tokens", outputTokens},
                           {"image_count", imageCount},
                           {"video_count", videoCount},
                           {"audio_count", audioCount},
                           {"cost_cny", totalCny},
                           {"cost_usd", totalUsd},
                           {"estimated_saved_cny", estimatedSavedCny}}},
        {"topology", Object{{"online", onlineCalls}, {"local", localCalls}, {"remote_server", remoteCalls}}},
        {"providers", providerBreakdown},
        {"projects", projectRows},
        {"ledger", ledgerRows}};
}

QString toCsv(const Object &report) {
    QStringList lines;
    lines.append("时间,项目,来源,任务,模型/线路,算力拓扑,状态,币种,费用,耗时(ms)");
    for (const auto &entry : report["ledger"].toArray()) {
        const auto row = entry.toObject();
        const auto ts = QDateTime::fromSecsSinceEpoch(qint64(row["created"].toDouble()))
                            .toLocalTime()
                            .toString("yyyy-MM-dd HH:mm:ss");
        lines.append(QStringList{csvCell(ts),
                                 csvCell(row["project_title"].toString()),
                                 csvCell(row["source"].toString()),
                                 csvCell(row["task"].toString()),
                                 csvCell(row["model"].toString()),
                                 csvCell(row["deployment"].toString()),
                                 csvCell(row["status"].toString()),
                                 csvCell(row["unit"].toString()),
                                 QString::number(row["cost"].toDouble(), 'f', 4),
                                 QString::number(row["latency_ms"].toDouble(), 'f', 1)}
                         .join(','));
    }
    return QString(QChar(0xFEFF)) + lines.join("\r\n") + "\r\n";
}

Object budgetGuardrail(const Store &store) {
    const auto saved = store.setting("budget-guardrail");
    return Object{{"schema", "fbwx-budget-guardrail/1"},
                  {"enabled", saved.value("enabled").toBool(false)},
                  {"daily_cny_cap", qMax(0.0, saved.value("daily_cny_cap").toDouble(50.0))},
                  {"project_cny_cap", qMax(0.0, saved.value("project_cny_cap").toDouble(20.0))},
                  {"action", saved.value("action").toString("downgrade_to_local")}}; // downgrade_to_local | pause_for_approval
}

void saveBudgetGuardrail(Store &store, const Object &policy) {
    const QString action = policy["action"].toString() == "pause_for_approval"
                               ? QStringLiteral("pause_for_approval")
                               : QStringLiteral("downgrade_to_local");
    store.setSetting("budget-guardrail",
                     Object{{"schema", "fbwx-budget-guardrail/1"},
                            {"enabled", policy["enabled"].toBool(false)},
                            {"daily_cny_cap", qMax(0.0, policy["daily_cny_cap"].toDouble(50.0))},
                            {"project_cny_cap", qMax(0.0, policy["project_cny_cap"].toDouble(20.0))},
                            {"action", action}});
}

Object checkBudgetGuardrail(Store &store, const QString &projectId, double estimatedCostCny) {
    const auto cfg = budgetGuardrail(store);
    if (!cfg["enabled"].toBool(false) || estimatedCostCny <= 0.0) {
        return Object{{"allowed", true}, {"action", "allow"}, {"reason", QString()}};
    }
    const double projCap = cfg["project_cny_cap"].toDouble(0.0);
    const double dailyCap = cfg["daily_cny_cap"].toDouble(0.0);
    const QString action = cfg["action"].toString("downgrade_to_local");

    if (projCap > 0.0 && !projectId.trimmed().isEmpty()) {
        const auto projReport = summarize(store, projectId);
        const double spent = projReport["summary"].toObject()["cost_cny"].toDouble(0.0);
        if (spent + estimatedCostCny > projCap + 1e-6) {
            return Object{{"allowed", false},
                          {"action", action},
                          {"spent_cny", spent},
                          {"cap_cny", projCap},
                          {"reason", QString("触发单项目预算红线（已用 ¥%1 + 预计 ¥%2 > 上限 ¥%3）")
                                         .arg(spent, 0, 'f', 2)
                                         .arg(estimatedCostCny, 0, 'f', 2)
                                         .arg(projCap, 0, 'f', 2)}};
        }
    }
    if (dailyCap > 0.0) {
        const auto allReport = summarize(store, {});
        const double todayStart = double(QDateTime(QDate::currentDate(), QTime(0, 0)).toSecsSinceEpoch());
        double todaySpent = 0.0;
        for (const auto &entry : allReport["ledger"].toArray()) {
            const auto row = entry.toObject();
            if (row["created"].toDouble(0.0) >= todayStart && row["unit"].toString("CNY") != "USD") {
                todaySpent += row["cost"].toDouble(0.0);
            }
        }
        if (todaySpent + estimatedCostCny > dailyCap + 1e-6) {
            return Object{{"allowed", false},
                          {"action", action},
                          {"spent_cny", todaySpent},
                          {"cap_cny", dailyCap},
                          {"reason", QString("触发工作室单日预算红线（今日已用 ¥%1 + 预计 ¥%2 > 上限 ¥%3）")
                                         .arg(todaySpent, 0, 'f', 2)
                                         .arg(estimatedCostCny, 0, 'f', 2)
                                         .arg(dailyCap, 0, 'f', 2)}};
        }
    }
    return Object{{"allowed", true}, {"action", "allow"}, {"reason", QString()}};
}

Array runTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &failure) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(failure.what())}});
        }
    };
    auto needLocal = [](bool cond, const QString &msg) {
        if (!cond) throw Failure(msg);
    };

    test("用量与费用分析汇总三模算力、工作流缓存节省、跨项目成本并可导出规范 CSV", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        LocalProviders::ensureDefaults(store);
        const auto proj = store.create("商业广告片 A");
        const QString pid = proj["id"].toString();

        // Simulate one workflow run + second cached run
        Object wf{{"schema", "fbwx-workflow/1"},
                  {"id", "wf-cost-test"},
                  {"name", "成本统计测试流"},
                  {"nodes", Array{
                      Object{{"id", "n1"}, {"title", "在线生图"}, {"type", "image_batch"}, {"provider_id", "zzdh-h3"},
                             {"params", Object{{"prompt", "测试"}}}}}}};
        WorkflowEngine::NodeExecutor exec = [](const Object &, const Object &, const LocalProviders::Provider &,
                                               const QString &, int) -> WorkflowEngine::NodeExecution {
            return {true, Object{{"text", "ok"}}, {}, 42.0, "zzdh-h3", "online"};
        };
        WorkflowEngine::startRun(store, pid, wf, {}, "online", exec);
        WorkflowEngine::startRun(store, pid, wf, {}, "online", exec);

        // Also verify Billing::summarize micros -> currency conversion (9090000 micros == ¥9.09)
        auto billedJob = store.enqueue(pid, "generation", {{"purpose", "video"}});
        billedJob["status"] = "succeeded";
        billedJob["billing"] = Object{{"schema", "desktop-api-cost/1"},
                                      {"currency", "CNY"},
                                      {"ledger_ref", "usage-micros-test"},
                                      {"usage_cost_micros", 9090000},
                                      {"state", "metered"}};
        store.putJob(billedJob);

        const auto report = summarize(store, pid);
        const auto sum = report["summary"].toObject();
        needLocal(sum["total_calls"].toInt() == 2, "执行调用次数统计错误");
        needLocal(sum["cache_hits"].toInt() == 1, "缓存命中次数统计错误");
        needLocal(sum["cost_cny"].toDouble() > 9.10 && sum["cost_cny"].toDouble() < 9.20,
                  "在线计费微元换算与单次价格估算错误");
        needLocal(report["topology"].toObject()["online"].toInt() == 2, "拓扑分布统计错误");
        const auto csv = toCsv(report);
        needLocal(csv.contains("商业广告片 A") && csv.contains("成本统计测试流"), "CSV 导出内容不完整");

        // Verify Budget Guardrail triggers cleanly when project cap is exceeded
        saveBudgetGuardrail(store, Object{{"enabled", true},
                                          {"project_cny_cap", 5.0},
                                          {"daily_cny_cap", 100.0},
                                          {"action", "downgrade_to_local"}});
        const auto guard = checkBudgetGuardrail(store, pid, 0.05);
        needLocal(!guard["allowed"].toBool() && guard["action"].toString() == "downgrade_to_local",
                  "超预算红线未触发自动降级保护");
    });

    return checks;
}

} // namespace UsageAnalytics
