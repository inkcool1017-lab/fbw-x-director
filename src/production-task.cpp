#include "production-task.h"

namespace {
QString compact(const QString &text) {
    QString value = text;
    value.replace(QRegularExpression("\\s+"), "");
    return value;
}
bool hasAny(const QString &text, const QStringList &words) {
    for (const auto &word : words) if (text.contains(word)) return true;
    return false;
}
QString withoutStoryboardImageExclusion(QString value) {
    static const QRegularExpression exclusion(
        "(?:暂时不|先不|不要|不用|不需要|无需|不得|别|不)(?:再)?(?:生成|制作|画|绘制)分镜图片?(?=$|[。！？!?，,；;])");
    return value.remove(exclusion);
}
Object assetRecord(const Array &assets, const QString &id) {
    for (const auto &value : assets)
        if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
Object taskOf(const Object &job) { return job.value("production_task").toObject(); }
bool continuesExistingTask(const QString &text) {
    const auto value = compact(text);
    if (QRegularExpression("^(?:请)?(?:继续|接着|恢复|可以|确认|好|好的|行|同意|没问题|开始)[。！!]*$").match(value).hasMatch()) return true;
    if (QRegularExpression("新任务|新增|新一批|另外|另做|改为|只做|仅做|换成").match(value).hasMatch()) return false;
    return QRegularExpression("^(?:请)?(?:继续|接着|恢复|沿原|按原|按之前)(?:之前|原来|上次|刚才|剩余|未完成|的|任务|制作|工作|资产|生成)").match(value).hasMatch();
}
QList<Object> agentJobs(Store &store, const QString &project) {
    QList<Object> jobs;
    for (const auto &value : store.jobs(project))
        if (value.toObject()["kind"] == "agent") jobs.append(value.toObject());
    std::stable_sort(jobs.begin(), jobs.end(), [](const Object &left, const Object &right) {
        return left["created"].toDouble() < right["created"].toDouble();
    });
    return jobs;
}
// 最近一次带制作任务的回合（含已暂停），用于沿原范围续接。
Object latestTaskJob(Store &store, const QString &project) {
    const auto jobs = agentJobs(store, project);
    Object result;
    double created = -1;
    for (const auto &job : jobs) {
        if (taskOf(job).isEmpty()) continue;
        const auto value = job["created"].toDouble();
        if (value >= created) { created = value; result = job; }
    }
    return result;
}
bool isOpen(const Object &task) {
    return !task.isEmpty() && task["kind"] != "control" && !task["paused"].toBool();
}
Array stringArray(const QJsonValue &value) {
    Array result;
    for (const auto &entry : value.toArray())
        if (entry.isString() && !entry.toString().isEmpty()) result.append(entry.toString());
    return result;
}
bool containsString(const Array &values, const QString &value) {
    for (const auto &entry : values) if (entry == value) return true;
    return false;
}
// 任务范围内的真实生成任务：本项目、由本次授权的任一回合实际入队。
QList<Object> generationJobs(Store &store, const Object &task) {
    QList<Object> result;
    const auto runs = stringArray(task["authorization_runs"]);
    for (const auto &value : store.jobs(task["project_id"].toString())) {
        const auto job = value.toObject();
        if (job["kind"] != "generation") continue;
        const auto origin = job["origin_agent_job"].toString();
        if (!containsString(runs, origin)) continue;
        result.append(job);
    }
    return result;
}
Object stateOf(Store &store, const Object &task) {
    if (task.isEmpty()) return {};
    const auto project = store.get(task["project_id"].toString());
    const auto snapshot = stringArray(task["asset_ids"]);
    Array definedIds;
    for (const auto &value : project["assets"].toArray()) {
        const auto id = value.toObject()["id"].toString();
        if (!id.isEmpty() && !containsString(snapshot, id)) definedIds.append(id);
    }
    Array enqueuedIds, acceptedIds, supplierIds, failedIds, pendingIds, remainingIds, recoveryIds;
    int candidateCount = 0;
    QSet<QString> covered;
    Array executedAssetTargets;
    for (const auto &job : generationJobs(store, task)) {
        const auto target = job["payload"].toObject()["plan"].toObject()["target_id"].toString();
        const auto status = job["status"].toString();
        const auto purpose = job.value("payload").toObject().value("plan").toObject().value("purpose").toString();
        if (!target.isEmpty() && (purpose.isEmpty() || purpose == "asset") &&
            !assetRecord(project.value("assets").toArray(), target).isEmpty() && !containsString(executedAssetTargets, target))
            executedAssetTargets.append(target);
        enqueuedIds.append(job["id"]);
        // Unknown remains bound to its original request; never suggest a replacement submission.
        if (!target.isEmpty() && status != "failed" && status != "cancelled") covered.insert(target);
        if (status == "unknown") recoveryIds.append(job["id"]);
        const auto receipt = job.value("protected_media_receipt").toObject();
        const auto remote = receipt.value("job").toObject();
        const bool managed = job.contains("protected_media_request") || job.contains("protected_media_request_id") || !receipt.isEmpty();
        // A local running/submitted flag can precede even the gateway POST, never mind supplier acceptance.
        const bool legacyReceipt = !managed && !job.value("external_id").toString().isEmpty();
        const bool hasMedia = !job.value("result").toObject().value("media").toArray().isEmpty();
        if (!remote.value("id").toString().isEmpty() || legacyReceipt || hasMedia) acceptedIds.append(job["id"]);
        if (!remote.value("remote_id").toString().isEmpty() || legacyReceipt ||
            (remote.value("state") == "completed" && hasMedia)) supplierIds.append(job["id"]);
        if (status == "failed" || status == "cancelled") failedIds.append(job["id"]);
        if (QStringList{"queued", "running"}.contains(status)) pendingIds.append(job["id"]);
        candidateCount += job["result"].toObject()["media"].toArray().size();
    }
    auto scoped = definedIds.isEmpty() ? stringArray(task.value("target_asset_ids")) : definedIds;
    for (const auto &id : executedAssetTargets) if (!containsString(scoped, id.toString())) scoped.append(id);
    for (const auto &id : scoped) if (!covered.contains(id.toString())) remainingIds.append(id.toString());
    const int defined = scoped.size(), enqueued = enqueuedIds.size(), remaining = remainingIds.size();
    QString status;
    if (defined == 0 && enqueued == 0) status = "not_submitted";
    else if (enqueued == 0) status = "defined";
    else if (remaining > 0) status = "partial";
    else status = "submitted";
    if (!recoveryIds.isEmpty()) status = "recovering";
    QString line;
    if (task["paused"].toBool()) status = "paused";
    if (status == "paused") line = QString("已暂停：已建档 %1 项 · 已入队 %2 项 · 未完成 %3 项").arg(defined).arg(enqueued).arg(remaining);
    else if (status == "recovering") line = QString("已入队 %1 项 · %2 项原任务结果待核对，保留原编号，不重新提交").arg(enqueued).arg(recoveryIds.size());
    else if (status == "not_submitted") line = QString("未提交：已建档 %1 项，生成任务 0 项").arg(defined);
    else if (status == "defined") line = QString("已建档 %1 项，未提交生成").arg(defined);
    else if (status == "partial") line = QString("已建档 %1 项 · 已入队 %2/%1 项 · 余下 %3 项待入队").arg(defined).arg(enqueued).arg(remaining);
    else line = QString("已建档 %1 项 · 已入队 %2 项 · 已取得提交回执 %3 项 · 已出候选 %4 个")
        .arg(defined).arg(enqueued).arg(acceptedIds.size()).arg(candidateCount);
    return {{"schema", "production-task-state/1"}, {"kind", task["kind"]}, {"project_id", task["project_id"]},
        {"source_job_id", task["source_job_id"]}, {"request_quote", task["request_quote"]},
        {"defined_count", defined}, {"enqueued_count", enqueued}, {"accepted_count", acceptedIds.size()},
        {"acceptance_scope", "recorded_submission_not_media_or_adoption"}, {"supplier_accepted_count", supplierIds.size()},
        {"candidate_count", candidateCount}, {"failed_count", failedIds.size()}, {"pending_count", pendingIds.size()},
        {"remaining_count", remaining}, {"remaining_asset_ids", remainingIds},
        {"defined_asset_ids", scoped}, {"newly_defined_asset_ids", definedIds}, {"enqueued_job_ids", enqueuedIds}, {"accepted_job_ids", acceptedIds},
        {"failed_job_ids", failedIds}, {"pending_job_ids", pendingIds}, {"recovery_job_ids", recoveryIds},
        // This evidence describes dispatch only, never review, adoption or export.
        {"dispatch_complete", defined > 0 && remaining == 0 && recoveryIds.isEmpty()},
        {"complete", task["kind"] == "asset" && defined > 0 && remaining == 0 && recoveryIds.isEmpty()},
        {"completion_scope", "dispatch_only"}, {"status", status}, {"line", line}};
}
}

QString ProductionTask::workflowGuidance() {
    static const auto guidance = QString::fromUtf8(readBytes(":/director-runtime/director-batch-workflow.md")).trimmed();
    return guidance;
}

QString ProductionTask::kindForText(const QString &text) {
    const auto value = withoutStoryboardImageExclusion(compact(text));
    // The final deliverable owns mixed requests; do not reduce "design through export" to assets.
    if (hasAny(value, {"剪辑", "成片", "交付", "导出", "出片"})) return "delivery";
    if (hasAny(value, {"资产", "角色", "道具", "场景", "立绘", "母板", "出图"})) return "asset";
    if (hasAny(value, {"分镜", "设计", "导演方案", "场次"})) return "design";
    return "generic";
}

bool ProductionTask::authorizes(const QString &text) {
    const auto value = withoutStoryboardImageExclusion(compact(text));
    if (value.isEmpty() || value.size() > 4000) return false;
    if (asksStatus(text) || pauses(text)) return false;
    // 讨论、提问、只看不改不构成授权
    if (hasAny(value, {"吗？", "吗?", "是否", "能不能", "可不可以", "为什么", "怎么", "如何"})) return false;
    if (hasAny(value, {"仅设计", "只设计", "先设计", "只做设计", "不要生成", "别生成", "先不生成", "不用生成",
                       "暂时不生成", "不要提交", "别提交", "不用提交", "仅审查", "只审查", "只讨论"})) return false;
    if (value.contains("只读")) {
        static const QRegularExpression productionStep(
            "(?:^|[。！？!?，,；;])(?:请|先|再|然后|接着|随后|确认|同意|可以|开始|继续|直接)*(?:生成|制作|提交|入队|出图|导出)");
        if (!productionStep.match(value).hasMatch()) return false;
    }
    static const QRegularExpression directDelivery("^(?:请(?:帮我)?|帮我|我要)(?:出片|制作成片|做成片|导出(?:成片|审看版|视频))[。！!]*$");
    if (directDelivery.match(value).hasMatch()) return true;
    const bool verb = hasAny(value, {"生成", "制作", "提交", "入队", "开始", "继续", "执行", "出图", "做"});
    const bool grant = hasAny(value, {"可以", "确认", "同意", "授权", "就按", "没问题", "开始", "继续", "执行",
                                      "提交", "生成", "好", "行", "对"});
    return verb && grant;
}

bool ProductionTask::authorizes(Store &store, const QString &project, const QString &text) {
    if (authorizes(text)) return true;
    const auto value = compact(text);
    if (value.isEmpty() || value.size() > 6 || value.contains("?") || value.contains("吗") || value.contains("？")) return false;
    const bool confirm = hasAny(value, {"可以", "确认", "好", "行", "对", "没问题", "同意", "嗯"});
    return confirm && !taskOf(latestTaskJob(store, project)).isEmpty();
}

bool ProductionTask::asksStatus(const QString &text) {
    const auto value = compact(text);
    // A status question alone does not grant production scope. The director still receives it.
    if (value.isEmpty() || value.size() > 400) return false;
    if (QRegularExpression("^(?:请|帮我)?(?:查一下|查询|看看|看一下|查看|告诉我)[^。！？!?，,；;]{0,36}(?:进度|状态)[。？?]?$")
            .match(value).hasMatch()) return true;
    if (QRegularExpression("(?:请|继续|直接|自动|帮我|然后|并且|并)(?:[^。！？\\n]{0,8})(?:保存|补齐|修订|审查|制作|生成|导出|执行)").match(value).hasMatch()) return false;
    if (QRegularExpression("(?:进度|到哪了|忙什么|怎么回事|卡住了|在生成|生成了|生成好了|提交了|提交了吗|做了吗|做完了|出图了|好了吗|完成了吗|运行中)[？?。]?$")
            .match(value).hasMatch()) return true;
    return QRegularExpression("(?:吗[？?]?|[？?])$").match(value).hasMatch() &&
        hasAny(value, {"生成", "提交", "资产", "进度", "入队", "做完", "运行", "出图"});
}

bool ProductionTask::pauses(const QString &text) {
    bool immediate = false, work = false;
    for (auto clause : withoutStoryboardImageExclusion(compact(text)).split(QRegularExpression("[。！？!?\\n，,；;]"), Qt::SkipEmptyParts)) {
        // A future stopping condition is part of the task, not a control command now.
        if (QRegularExpression("(?:完成|做完|导出|交付|结束|保存|审查|生成)[^。！？]{0,16}(?:之后|以后|后|再)[^。！？]{0,12}(?:停止|暂停|停一下)").match(clause).hasMatch()) continue;
        clause.remove(QRegularExpression("(?:不要|不用|无需|不能|不得|不许|别)(?:每一步|每步|每次|中途|再|立即|现在)?(?:停止|暂停|停下|停一下)"));
        if (hasAny(clause, {"暂停", "停止", "停一下", "先停", "先不生成", "不要生成", "别生成", "取消这", "等我说"})) {
            immediate = true;
        } else if (hasAny(clause, {"保存", "补齐", "修订", "审查", "制作", "生成", "导出", "设计", "执行", "继续"})) {
            work = true;
        }
    }
    // "先做设计，不要生成" must reach the director with its limitation intact.
    return immediate && !work;
}

bool ProductionTask::authorizesDesignCompletion(const QString &text) {
    const auto value = compact(text);
    if (value.isEmpty() || value.size() > 4000 || asksStatus(text) || pauses(text)) return false;
    if (hasAny(value, {"是否", "能不能", "可不可以", "为什么", "怎么", "如何", "吗?", "吗？", "只讨论", "仅讨论", "只审查", "仅审查"})) return false;
    if (QRegularExpression("(?:只|仅|先)[^。！？\\n]{0,12}(?:提案|草稿|部分|首批|第一批)").match(value).hasMatch()) return false;
    return hasAny(value, {"完整", "补齐", "可执行"}) && hasAny(value, {"设计", "导演", "镜表", "分镜"}) &&
        hasAny(value, {"补齐", "完成", "制作", "保存", "执行", "继续", "做"});
}

Object ProductionTask::create(Store &store, const Object &job) {
    const auto pid = job["project"].toString();
    const auto text = job["payload"].toObject()["text"].toString();
    const auto project = store.get(pid);
    Array assetIds;
    for (const auto &value : project["assets"].toArray())
        if (!value.toObject()["id"].toString().isEmpty()) assetIds.append(value.toObject()["id"]);
    // 沿最近一次任务（含已暂停）续接，避免暂停后再确认丢掉原范围。
    const auto previousJob = latestTaskJob(store, pid);
    const auto previous = taskOf(previousJob);
    auto kind = kindForText(text);
    const auto owner = store.setting("canvas-session").value("account_id");
    const bool sameOwner = !previous.isEmpty() && previous["owner"] == owner;
    bool continuing = sameOwner && continuesExistingTask(text);
    if (!continuing && sameOwner && kind == "asset" && previous["kind"] == "asset" &&
        compact(text) == compact(previous["request_quote"].toString())) {
        const auto state = stateOf(store, previous);
        continuing = state["pending_count"].toInt() > 0 || !state["recovery_job_ids"].toArray().isEmpty();
    }
    // Only explicit continuation inherits a previous grant; a separate same-kind request has its own scope.
    if (kind == "generic" && continuing) kind = previous["kind"].toString("generic");
    Object task{{"schema", "production-task/1"}, {"kind", kind}, {"request_quote", text},
        {"source_job_id", job["id"]}, {"project_id", pid},
        {"owner", owner},
        {"project_revision", project["revision"]}, {"asset_ids", assetIds},
        {"authorized_at", nowSeconds()}, {"continuations", 0}, {"paused", false},
        {"authorization_runs", Array{job["id"]}}};
    if (continuing && previous["kind"] == kind) {
        // 重复确认沿原任务：保留原授权范围、原编号与已登记资产快照
        task["origin_task_job"] = previous["origin_task_job"].toString(previous["source_job_id"].toString());
        task["asset_ids"] = previous["asset_ids"];
        task["scope_asset_ids"] = previous["scope_asset_ids"];
        task["authorized_at"] = previous["authorized_at"];
        auto runs = stringArray(previous["authorization_runs"]);
        if (!containsString(runs, job["id"].toString())) runs.append(job["id"].toString());
        task["authorization_runs"] = runs;
        task["carried_from"] = previous["source_job_id"];
    } else {
        task["origin_task_job"] = job["id"];
        task["authorization_runs"] = Array{job["id"]};
    }
    return task;
}

Object ProductionTask::latestOpen(Store &store, const QString &project) {
    const auto jobs = agentJobs(store, project);
    for (auto it = jobs.crbegin(); it != jobs.crend(); ++it) {
        const auto task = taskOf(*it);
        if (!isOpen(task)) continue;
        const auto state = stateOf(store, task);
        if (state["complete"].toBool()) continue;
        return task;
    }
    return {};
}


Object ProductionTask::evidence(Store &store, const Object &job) {
    const auto task = taskOf(job);
    return task.isEmpty() ? Object{} : stateOf(store, task);
}

Object ProductionTask::state(Store &store, const Object &job) { return evidence(store, job); }

Object ProductionTask::guard(Store &store, const Object &job) {
    const auto task = taskOf(job);
    if (!isOpen(task)) return {};
    const auto state = stateOf(store, task);
    if (state.isEmpty() || state["complete"].toBool()) return {};
    const auto kind = task["kind"].toString();
    const QString instruction = kind == "asset"
        ? QString("按本轮授权补齐资产并实际入队，以真实任务号汇报排产；排产不等于候选产出、审查通过或采用。仅生成授权不得自动采用。recovery_job_ids只查询原任务，禁止替换重投。failed/cancelled不算完成，重试仍须核原授权及费用范围。")
        : kind == "design"
        ? QString("按本轮授权补齐导演设计，依据native_contract_issues和next_actions修复、保存并read_project读回；已授权审查时修订后核当前依据。不要把设计任务改成资产生成，不新增媒体生成或采用授权。")
        : QString("按用户原话保留设计、修订审查、制作和导出的实际目标及限制。依本轮已授权步骤与工具next_actions继续，保存不等于排产，accepted不等于媒体产出或采用；导出须有真实文件回执。不得为完成目标扩大费用或采用授权。技术字段补齐、revision刷新和读回不需再问是否开始。");
    return {{"tool", "production_task"}, {"task_kind", task["kind"]},
        {"source_job_id", task["source_job_id"].toString(task["origin_task_job"].toString())},
        {"request_quote", task["request_quote"]},
        {"status", state["status"]}, {"counts", Object{{"defined", state["defined_count"]},
            {"enqueued", state["enqueued_count"]}, {"remaining", state["remaining_count"]}}},
        {"remaining_asset_ids", state["remaining_asset_ids"]}, {"recovery_job_ids", state["recovery_job_ids"]},
        {"next_actions", !state["recovery_job_ids"].toArray().isEmpty()
            ? Array{Object{{"tool", "list_jobs"}, {"job_ids", state["recovery_job_ids"]}, {"original_request_only", true}}}
            : Array{Object{{"step", kind == "asset" ? "complete_authorized_dispatch" : "complete_authorized_stage"}}}},
        {"instruction", QString("用户本轮授权原话：%1。%2 真实缺少资料、权限或人审时保留具体阻塞原因，不以技术修复要求用户重新说继续。")
            .arg(task["request_quote"].toString(), instruction)}};
}

Object ProductionTask::brief(Store &store, const Object &job) {
    const auto state = evidence(store, job);
    if (state.isEmpty()) return {};
    return {{"authorized", true}, {"kind", state["kind"]}, {"request_quote", state["request_quote"]},
        {"status", state["status"]}, {"counts", Object{{"defined", state["defined_count"]},
            {"enqueued", state["enqueued_count"]}, {"accepted", state["accepted_count"]},
            {"candidates", state["candidate_count"]}, {"failed", state["failed_count"]},
            {"remaining", state["remaining_count"]}}},
        {"remaining_asset_ids", state["remaining_asset_ids"]},
        {"instruction", "以上是本轮真实授权范围和原生执行进度。按实际进度继续，只以真实工具回执声明完成。"}};
}

QString ProductionTask::statusLine(Store &store, const Object &job) {
    const auto state = evidence(store, job);
    return state.isEmpty() ? QString{} : state["line"].toString();
}

