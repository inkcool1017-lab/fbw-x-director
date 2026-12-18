#include "team-bundle.h"

#include "local-provider.h"
#include "pack-registry.h"
#include "workflow-engine.h"
#include <QTemporaryDir>

namespace TeamBundle {
namespace {

constexpr auto reviewPrefix = "team-reviews/";
const QStringList allowedReviewStates{"draft", "in_review", "changes_requested", "approved"};
const QStringList forbiddenSecretKeys{"api_key", "apikey", "secret", "password", "cookies", "cookie", "access_token",
                                      "refresh_token", "private_key", "authorization"};

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

QJsonValue scrubSecrets(const QJsonValue &val) {
    if (val.isObject()) {
        Object out;
        const auto obj = val.toObject();
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            if (forbiddenSecretKeys.contains(it.key().toLower())) continue;
            out[it.key()] = scrubSecrets(it.value());
        }
        return out;
    }
    if (val.isArray()) {
        Array out;
        for (const auto &el : val.toArray()) out.append(scrubSecrets(el));
        return out;
    }
    return val;
}

} // namespace

bool containsSensitiveKeys(const QJsonValue &value) {
    if (value.isObject()) {
        const auto obj = value.toObject();
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            const QString key = it.key().toLower();
            if (forbiddenSecretKeys.contains(key)) {
                if (!it.value().isString() || !it.value().toString().isEmpty()) return true;
            }
            if (containsSensitiveKeys(it.value())) return true;
        }
    } else if (value.isArray()) {
        for (const auto &el : value.toArray()) {
            if (containsSensitiveKeys(el)) return true;
        }
    }
    return false;
}

Object exportBundle(Store &store, const QString &teamName, const QString &appRoot) {
    const auto providersBundle = LocalProviders::exportShareableTemplates(store, teamName);
    Array customPacks;
    for (const auto &entry : PackRegistry::listPacks(store, appRoot)) {
        auto p = entry.toObject();
        p.remove("path");
        p.remove("source");
        customPacks.append(p);
    }
    const auto workflows = WorkflowEngine::listTemplates(store);

    Object raw{{"schema", "fbwx-team-bundle/1"},
               {"team_name", teamName.trimmed().isEmpty() ? QStringLiteral("FBW-X 工作室标准套件") : teamName.trimmed()},
               {"exported_at", nowSeconds()},
               {"secrets_included", false},
               {"providers_bundle", providersBundle},
               {"packs", customPacks},
               {"workflows", workflows}};
    const Object clean = scrubSecrets(raw).toObject();
    need(!containsSensitiveKeys(clean), "安全拦截：导出包中检测到敏感凭据字段");
    return clean;
}

Object importBundle(Store &store, const Object &bundle, bool overwriteExisting) {
    need(bundle["schema"].toString() == "fbwx-team-bundle/1", "无效的团队配置包格式");
    const Object clean = scrubSecrets(bundle).toObject();

    int providersImported = 0;
    if (clean["providers_bundle"].isObject()) {
        QString err;
        providersImported =
            LocalProviders::importTemplates(store, clean["providers_bundle"].toObject(), overwriteExisting, &err);
        need(providersImported >= 0, err.isEmpty() ? QStringLiteral("团队线路导入失败") : err);
    }

    int packsImported = 0;
    for (const auto &entry : clean["packs"].toArray()) {
        const auto pack = entry.toObject();
        if (pack["builtin"].toBool(false)) {
            if (pack.contains("enabled")) PackRegistry::setEnabled(store, pack["id"].toString(), pack["enabled"].toBool(true));
            continue;
        }
        try {
            PackRegistry::installManifest(store, pack);
            ++packsImported;
        } catch (...) {
        }
    }

    int workflowsImported = 0;
    for (const auto &entry : clean["workflows"].toArray()) {
        try {
            WorkflowEngine::saveTemplate(store, entry.toObject());
            ++workflowsImported;
        } catch (...) {
        }
    }

    return Object{{"team_name", clean["team_name"]},
                  {"providers_imported", providersImported},
                  {"packs_imported", packsImported},
                  {"workflows_imported", workflowsImported}};
}

Object setReviewStatus(Store &store, const QString &projectId, const QString &targetId, const QString &status,
                       const QString &reviewer, const QString &comment) {
    need(!projectId.trimmed().isEmpty() && !targetId.trimmed().isEmpty(), "审片记录缺少项目或目标标识");
    need(allowedReviewStates.contains(status), "非法审片状态：" + status);
    const QString who = reviewer.trimmed().isEmpty() ? QStringLiteral("导演") : reviewer.trimmed();

    auto all = store.setting(reviewPrefix + projectId);
    auto record = all[targetId].toObject();
    auto history = record["history"].toArray();
    const double ts = nowSeconds();
    history.append(Object{{"status", status}, {"reviewer", who}, {"comment", comment.trimmed()}, {"at", ts}});
    record["target_id"] = targetId;
    record["status"] = status;
    record["last_reviewer"] = who;
    record["last_comment"] = comment.trimmed();
    record["updated_at"] = ts;
    record["history"] = history;
    all[targetId] = record;
    store.setSetting(reviewPrefix + projectId, all);
    return record;
}

Object reviewRecords(const Store &store, const QString &projectId) {
    return store.setting(reviewPrefix + projectId);
}

Object reviewSummary(const Store &store, const QString &projectId) {
    const auto all = reviewRecords(store, projectId);
    int draft = 0, inReview = 0, changesRequested = 0, approved = 0;
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QString st = it.value().toObject()["status"].toString("draft");
        if (st == "approved") ++approved;
        else if (st == "in_review") ++inReview;
        else if (st == "changes_requested") ++changesRequested;
        else ++draft;
    }
    const int total = draft + inReview + changesRequested + approved;
    return Object{{"total", total},
                  {"draft", draft},
                  {"in_review", inReview},
                  {"changes_requested", changesRequested},
                  {"approved", approved},
                  {"approval_rate", total > 0 ? double(approved) / double(total) : 0.0}};
}

Object computeEfficiencyReport(Store &store, const QString &projectId) {
    const auto runs = WorkflowEngine::listRuns(store, projectId);
    int totalNodes = 0;
    int passedNodes = 0;
    int cacheHits = 0;
    int firstPassNodes = 0;
    int executedNodes = 0;
    int onlineNodes = 0, localNodes = 0, remoteNodes = 0;
    double totalLatencyMs = 0.0;

    for (const auto &entry : runs) {
        const auto run = entry.toObject();
        const auto states = run["node_states"].toObject();
        for (auto it = states.begin(); it != states.end(); ++it) {
            const auto st = it.value().toObject();
            const QString status = st["status"].toString();
            ++totalNodes;
            if (status == "cached") {
                ++cacheHits;
                ++passedNodes;
            } else if (status == "passed" || status == "approved") {
                ++passedNodes;
                ++executedNodes;
                if (st["attempts"].toInt(1) <= 1) ++firstPassNodes;
                totalLatencyMs += st["latency_ms"].toDouble(0.0);
            } else if (status == "failed" || status == "needs_review") {
                ++executedNodes;
                totalLatencyMs += st["latency_ms"].toDouble(0.0);
            }
            const QString dep = st["deployment"].toString();
            if (dep == "online") ++onlineNodes;
            else if (dep == "remote_server") ++remoteNodes;
            else if (dep == "local") ++localNodes;
        }
    }

    int healthyProviders = 0;
    const auto providers = LocalProviders::load(store);
    for (const auto &pVal : providers) {
        const QString id = pVal.toObject()["id"].toString();
        if (LocalProviders::telemetry(store, id)["state"].toString() == "healthy") ++healthyProviders;
    }

    return Object{{"schema", "fbwx-efficiency-report/1"},
                  {"total_runs", runs.size()},
                  {"total_nodes", totalNodes},
                  {"passed_nodes", passedNodes},
                  {"cache_hits", cacheHits},
                  {"cache_hit_rate", totalNodes > 0 ? double(cacheHits) / double(totalNodes) : 0.0},
                  {"qc_first_pass_rate", executedNodes > 0 ? double(firstPassNodes) / double(executedNodes) : 1.0},
                  {"avg_executed_latency_ms", executedNodes > 0 ? totalLatencyMs / double(executedNodes) : 0.0},
                  {"topology_split", Object{{"online", onlineNodes}, {"local", localNodes}, {"remote_server", remoteNodes}}},
                  {"providers_total", providers.size()},
                  {"providers_healthy", healthyProviders},
                  {"review_summary", projectId.isEmpty() ? Object{} : reviewSummary(store, projectId)}};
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

    test("团队配置包一键导出零私钥泄露并可在新成员端完整还原", [&] {
        QTemporaryDir leadDir, memberDir;
        Store lead(leadDir.path());
        Store member(memberDir.path());

        LocalProviders::ensureDefaults(lead);
        needLocal(LocalProviders::setKey(lead, "zzdh-h3", "sk-super-secret-lead-key"), "写入主创密钥失败");
        PackRegistry::installManifest(
            lead, Object{{"schema", "fbwx-pack/1"},
                         {"id", "studio-ad"},
                         {"name", "广告片团队标准包"},
                         {"version", "1.0.0"},
                         {"capabilities", Array{"media_generate", "workflow_run"}},
                         {"skills", Array{Object{{"id", "ad-hook"}, {"title", "前3秒钩子分镜"}}}},
                         {"workflows", Array{}}});

        const auto bundle = exportBundle(lead, "星火影像工作室");
        const QString raw = QString::fromUtf8(json(bundle));
        needLocal(!raw.contains("sk-super-secret-lead-key"), "团队包泄露了主创私钥");
        needLocal(!containsSensitiveKeys(bundle), "敏感字段检测未清零");

        const auto imported = importBundle(member, bundle, false);
        needLocal(imported["providers_imported"].toInt() >= 1, "成员端未导入线路模板");
        needLocal(imported["packs_imported"].toInt() >= 1, "成员端未导入自定义行业 Pack");
        needLocal(LocalProviders::key(member, "zzdh-h3").isEmpty(), "成员端不应持有他人密钥");
    });

    test("审片状态机流转留痕与工作室效能质量看板汇总准确", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        setReviewStatus(store, "proj-team", "shot_01", "in_review", "分镜师A", "首帧已提交");
        setReviewStatus(store, "proj-team", "shot_01", "changes_requested", "导演", "眼神光偏暗需微调");
        const auto finalRec = setReviewStatus(store, "proj-team", "shot_01", "approved", "导演", "调整后通过");
        needLocal(finalRec["history"].toArray().size() == 3 && finalRec["status"].toString() == "approved",
                  "审片历史留痕不完整");
        setReviewStatus(store, "proj-team", "shot_02", "in_review", "剪辑师", "待审");

        const auto wf = WorkflowEngine::builtinTemplates().first().toObject();
        WorkflowEngine::NodeExecutor exec = [](const Object &, const Object &, const LocalProviders::Provider &,
                                               const QString &, int) -> WorkflowEngine::NodeExecution {
            return {true, Object{{"text", "ok"}, {"width", 1920}, {"height", 1080}, {"duration", 5.0}}, {}, 25.0,
                    "remote-gpu", "remote_server"};
        };
        const auto run1 = WorkflowEngine::startRun(store, "proj-team", wf, Object{{"brief", "团队测试"}}, "remote_server", exec);
        WorkflowEngine::startRun(store, "proj-team", wf, Object{{"brief", "团队测试"}}, "remote_server", exec);
        needLocal(!run1["id"].toString().isEmpty(), "工作流测试启动失败");

        const auto report = computeEfficiencyReport(store, "proj-team");
        needLocal(report["total_runs"].toInt() == 2, "效能报表运行次数统计错误");
        needLocal(report["cache_hits"].toInt() >= 2, "效能报表缓存命中数错误");
        needLocal(report["review_summary"].toObject()["approved"].toInt() == 1 &&
                      report["review_summary"].toObject()["total"].toInt() == 2,
                  "审片通过统计错误");
    });

    return checks;
}

} // namespace TeamBundle
