#include "video-submission.h"
#include "engine.h"
#include "model-selection.h"
#include "native-protected-media.h"

namespace {
void need(bool ok, const QString &message) { if (!ok) throw Failure(message); }
void denied(const std::function<void()> &call) { bool caught = false; try { call(); } catch (const Failure &) { caught = true; } need(caught, "视频授权边界未拦截"); }
Object fixture(Store &store) {
    store.setSetting("canvas-session", {{"account_id", "mock-account"}, {"identity_epoch", "mock-epoch"}});
    store.setSetting("desktop-media-catalog", {{"identity_epoch", "mock-epoch"}, {"models", Array{Object{
        {"id", "director-video"}, {"name", "Mock Wan3"}, {"family", "wan3"}, {"output", "video"}, {"configured", true},
        {"presets", Array{Object{{"id", "480p-16_9"}, {"size", "480p"}, {"aspect_ratio", "16:9"}}}},
        {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')},
            {"reference_image_amount_micros", 0}, {"price_source", Object{{"label", "local mock only"}}},
            {"prices", Array{Object{{"preset", "480p-16_9"}, {"seconds", 2}, {"estimated_amount_micros", 654321}}}}}}}}}});
    auto p = store.create("临时视频确认测试", "临时源码");
    p = ModelSelection::choose(store, p["id"].toString(), p["revision"].toInt(), "wan3", "director-video", {{"actor", "user_interface"}});
    auto spec = p["spec"].toObject(); spec["width"] = 854; spec["height"] = 480;
    return store.save(p["id"].toString(), p["revision"].toInt(), {{"spec", spec}, {"shots", Array{
        Object{{"id", "S1"}, {"title", "一"}, {"duration", 2}}, Object{{"id", "S2"}, {"title", "二"}, {"duration", 2}}}}}, "本机mock");
}
Object jobFor(const Object &p, const QString &target, const QString &request = "stable-request") {
    return {{"id", "mock-job"}, {"project", p["id"]}, {"payload", Object{{"plan", Object{{"purpose", "video"}}},
        {"protected_media", Object{{"output", "video"}, {"project_id", p["id"]}, {"request_id", request}, {"target_id", target},
            {"model_id", "director-video"}, {"preset", "480p-16_9"}, {"seconds", 2}, {"pricing_version", QString(64, 'a')}}}}}};
}
}
Array videoSubmissionTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &body) {
        try { body(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &e) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(e.what())}}); }
    };
    test("video-proposal-natural-consent-not-generic-start", [&] {
        need(VideoSubmission::confirmationMessage("可以，提交吧") && VideoSubmission::confirmationMessage("就按这个生成"), "自然确认被拒");
        need(!VideoSubmission::confirmationMessage("开始") && !VideoSubmission::confirmationMessage("可以提交吗？") &&
            !VideoSubmission::confirmationMessage("不要，就按这个生成"), "含糊或否定被当作确认");
    });
    test("独立试片直接入队，询价只读，同一会话复用任务", [&] {
        QTemporaryDir directory; Store store(directory.path());
        const auto project = fixture(store);
        const auto pid = project.value("id").toString();
        Engine engine(store.root(), appRoot, skillRoot);
        engine.limitToJob("isolated-video-preparation");
        const QString node = "standalone_clip";
        auto origin = store.enqueue(pid, "agent", {{"text", "直接做一条两秒的杯盖归位试片。"}});
        engine.callTool(store, pid, "upsert_canvas_node", {{"canvas_revision", 0}, {"node_id", node}, {"type", "video"},
            {"data", Object{{"text", "开场人物停下工作准备抬头"}, {"provider_model", "director-video"},
                {"preset", "480p-16_9"}, {"seconds", 2}, {"generation_mode", "text"}, {"standalone_clip", true}}}}, origin);
        const auto estimate = engine.callTool(store, pid, "propose_video_submission",
            {{"target_ids", Array{node}}, {"description", "本地验收视频"}}, origin);
        need(estimate["status"] == "cost_estimate" && estimate["scope"].toObject()["max_amount_micros"] == 654321 &&
            VideoSubmission::proposals(store, pid).isEmpty() && store.jobs(pid).size() == 1, "仅询价却改变了制作状态");
#if !FBWX_DEVELOPER_BUILD
        auto catalog = store.setting("desktop-media-catalog");
        auto models = catalog["models"].toArray(); auto model = models.first().toObject();
        model.remove("price"); models[0] = model; catalog["models"] = models;
        store.setSetting("desktop-media-catalog", catalog);
        const auto args = Object{{"target_id", node}, {"purpose", "video"}};
        const auto queued = engine.callTool(store, pid, "enqueue_generation", args, origin);
        auto job = store.job(queued["id"].toString());
        const auto payload = job["payload"].toObject(), plan = payload["plan"].toObject();
        need(job["kind"] == "generation" && job["origin_agent_job"] == origin["id"] &&
            plan["source"] == "standalone_canvas" && plan["video_submission_mode"] == "direct" &&
            plan["shot_ids"].toArray().isEmpty() && !plan.contains("video_submission_proposal") &&
            !payload["protected_media"].toObject().contains("max_amount_micros"), "独立视频被强制要求制作资料或费用批准");
        VideoSubmission::authorizeRequest(store, job);
        auto next = store.enqueue(pid, "agent", {{"text", "接着做这条试片。"}});
        const auto reuse = engine.callTool(store, pid, "enqueue_canvas_generation", {{"node_id", node}}, next);
        need(reuse["id"] == job["id"], "同一目标继续时重复排产");
        job["status"] = "succeeded";
        store.putJob(job);
        need(engine.callTool(store, pid, "enqueue_generation", args, origin)["id"] == job["id"] &&
            store.jobs(pid).size() == 3, "原会话已得到的生成结果被重复提交");
#endif
    });
    test("video-proposal-presentation-native-consent-batch-idempotency", [&] {
        QTemporaryDir directory; Store store(directory.path()); const auto p = fixture(store); const auto pid = p["id"].toString();
        denied([&] { VideoSubmission::requireTarget(store, pid, "S1"); });
        auto proposal = VideoSubmission::propose(store, pid, Array{"S1", "S2"}, "两个动作镜头");
        need(proposal["scope"].toObject()["max_amount_micros"] == 1308642, "未采用精确mock目录价格");
        need(VideoSubmission::pendingForRun(store, pid, {}).size() == 1 &&
            VideoSubmission::propose(store, pid, Array{"S1", "S2"}, "正文修复不新增范围")["id"] == proposal["id"], "只读pending或提案重放污染CAS依据");
        need(store.jobs(pid).isEmpty(), "提案错误创建供应商任务");
        denied([&] { VideoSubmission::consume(store, pid, "可以，提交吧", "native-m1"); });
        VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
        const auto receipt = VideoSubmission::consume(store, pid, "可以，提交吧", "native-m1");
        need(receipt["source_message"].toObject()["origin"] == "native_window_composer", "原生真人来源缺失");
        VideoSubmission::requireTarget(store, pid, "S1"); auto job = jobFor(p, "S1");
        VideoSubmission::authorizeRequest(store, job); VideoSubmission::authorizeRequest(store, job);
        auto changedAction = job; changedAction["id"] = "different-action"; VideoSubmission::authorizeRequest(store, changedAction);
        denied([&] { VideoSubmission::authorizeRequest(store, jobFor(p, "S1", "different-request")); });
        denied([&] { VideoSubmission::requireTarget(store, pid, "S1"); });
        VideoSubmission::requireTarget(store, pid, "S2");
        auto catalog = store.setting("desktop-media-catalog"); auto models = catalog.value("models").toArray();
        auto route = models.first().toObject(); auto price = route.value("price").toObject();
        price["pricing_version"] = QString(64, 'b'); route["price"] = price; models[0] = route; catalog["models"] = models;
        store.setSetting("desktop-media-catalog", catalog);
        VideoSubmission::authorizeRequest(store, jobFor(p, "S2"));
        VideoSubmission::authorizeRequest(store, Object{{"payload", Object{{"protected_media", Object{{"output", "image"}}}}}});
        auto s = store.setting("canvas-session"); s["identity_epoch"] = "new-epoch"; store.setSetting("canvas-session", s);
        denied([&] { VideoSubmission::requireTarget(store, pid, "S2"); });
    });
    test("video-proposal-new-batch-needs-terminal-original-and-fresh-human-consent", [&] {
        QTemporaryDir directory; Store store(directory.path()); const auto p = fixture(store); const auto pid = p.value("id").toString();
        const auto first = VideoSubmission::propose(store, pid, Array{"S1"}, "第一批");
        VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
        VideoSubmission::consume(store, pid, "就按这个生成", "human-first");
        denied([&] { VideoSubmission::propose(store, pid, Array{"S1"}, "尚未提交不得重复要批准", {}, true); });
        auto original = jobFor(p, "S1"); original["kind"] = "generation"; original["status"] = "running";
        auto payload = original.value("payload").toObject(); auto plan = payload.value("plan").toObject();
        plan["video_submission_proposal"] = first.value("id"); payload["plan"] = plan; original["payload"] = payload;
        original["protected_media_receipt"] = Object{{"request_id", "stable-request"}, {"status", "running"}};
        store.putJob(original); VideoSubmission::authorizeRequest(store, original);
        for (const auto &state : QStringList{"running", "unknown", "cancelled"}) {
            original["status"] = state; store.putJob(original);
            denied([&] { VideoSubmission::propose(store, pid, Array{"S1"}, "不能把未知原任务变第二次生成", {}, true); });
        }
        original["status"] = "succeeded";
        original["protected_media_receipt"] = Object{{"request_id", "stable-request"}, {"status", "completed"}};
        store.putJob(original);
        const auto next = VideoSubmission::propose(store, pid, Array{"S1"}, "看过上一版后再做一版", {}, true);
        need(next.value("id") != first.value("id") && next.value("previous_proposal_id") == first.value("id") &&
            next.value("status") == "proposed" && !next.contains("receipt") && next.value("claims").toObject().isEmpty(), "旧批准被沿用到新增批次");
        need(VideoSubmission::propose(store, pid, Array{"S1"}, "提案重放", {}, true).value("id") == next.value("id") &&
            VideoSubmission::pendingForRun(store, pid, {}).size() == 1, "重试新提案产生重复待确认卡");
        denied([&] { VideoSubmission::requireTarget(store, pid, "S1"); });
        VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
        VideoSubmission::consume(store, pid, "可以，提交吧", "human-next");
        VideoSubmission::requireTarget(store, pid, "S1");
        auto fresh = jobFor(p, "S1", "new-batch-request"); fresh["id"] = "new-batch-job";
        payload = fresh.value("payload").toObject(); plan = payload.value("plan").toObject();
        plan["video_submission_proposal"] = next.value("id"); payload["plan"] = plan; fresh["payload"] = payload;
        VideoSubmission::authorizeRequest(store, fresh);
        VideoSubmission::authorizeRequest(store, original); // old request recovery keeps its original batch identity.
        need(VideoSubmission::proposals(store, pid).size() == 2, "新批次删除了旧授权或自动增加批准");
    });
    test("video-proposal-confirmed-narrow-batch-resumes-script-only-or-analysis-without-fullflow-grant", [&] {
        for (const bool analysisTask : {false, true}) {
            QTemporaryDir directory; Store store(directory.path()); const auto p = fixture(store); const auto pid = p.value("id").toString();
            auto origin = store.enqueue(pid, "agent", {{"text", "这是剧本，请先分析人物和镜头。"}, {"actor", "user"}});
            origin["protected_account_id"] = "mock-account"; origin["protected_identity_epoch"] = "mock-epoch"; origin["status"] = "succeeded";
            if (analysisTask) origin["production_task"] = Object{{"kind", "analysis"}, {"request_quote", "只分析当前剧本，尚未要求全流程制作"}};
            store.putJob(origin); const auto original = store.job(origin.value("id").toString()); const auto id = original.value("id").toString();
            VideoSubmission::propose(store, pid, Array{"S1"}, "单镜头一次视频，按真实目录估算上限执行；不包含全流程交付", id);
            VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
            const auto receipt = VideoSubmission::consume(store, pid, "可以提交", uid("native_batch_user"));
            need(VideoSubmission::continuationValid(store, id, receipt), "真实窄批次确认被旧分析/空task拦截");
            need(store.job(id) == original, "窄批次确认伪造或扩大了原production_task/quote");
            auto altered = receipt; altered["proposal_id"] = "fake-proposal";
            need(!VideoSubmission::continuationValid(store, id, altered), "伪造提案回执可续行");
            altered = receipt; auto source = altered.value("source_message").toObject(); source["text"] = "model invented approval"; altered["source_message"] = source;
            need(!VideoSubmission::continuationValid(store, id, altered), "伪造真人来源可续行");
            altered = receipt; altered["project_id"] = "other-project";
            need(!VideoSubmission::continuationValid(store, id, altered) && !VideoSubmission::continuationValid(store, "other-origin", receipt), "跨项目或错origin可续行");
            auto changed = original; auto paused = changed.value("production_task").toObject(); paused["paused"] = true; changed["production_task"] = paused; store.putJob(changed);
            need(!VideoSubmission::continuationValid(store, id, receipt), "已暂停任务仍可借批次确认续行");
            changed = original; changed["budget_pause"] = Object{{"reason", "explicit budget pause"}}; store.putJob(changed);
            need(!VideoSubmission::continuationValid(store, id, receipt), "预算暂停仍可续行");
            store.putJob(original);
            const auto session = store.setting("canvas-session"); auto swapped = session; swapped["identity_epoch"] = "different-epoch"; store.setSetting("canvas-session", swapped);
            need(!VideoSubmission::continuationValid(store, id, receipt), "换epoch仍可续行");
            swapped = session; swapped["account_id"] = "different-owner"; store.setSetting("canvas-session", swapped);
            need(!VideoSubmission::continuationValid(store, id, receipt), "换账号仍可续行");
            store.setSetting("canvas-session", session);
            const auto current = store.get(pid); auto shots = current.value("shots").toArray(); auto shot = shots[0].toObject(); shot["duration"] = 3; shots[0] = shot;
            store.save(pid, current.value("revision").toInt(), {{"shots", shots}}, "临时测试：确认后范围漂移");
            need(!VideoSubmission::continuationValid(store, id, receipt), "已确认时长漂移仍可续行");
        }
    });
    test("历史视频批次可确认制作范围，未知价格如实记录", [&] {
        QTemporaryDir directory; Store store(directory.path()); const auto p = fixture(store); const auto pid = p["id"].toString();
        auto cache = store.setting("desktop-media-catalog"); auto models = cache["models"].toArray(); auto model = models.first().toObject();
        model["price"] = Object{}; models[0] = model; cache["models"] = models; store.setSetting("desktop-media-catalog", cache);
        const auto proposal = VideoSubmission::propose(store, pid, Array{"S1"}, "未知价格测试");
        need(proposal["scope"].toObject()["price_status"] == "unknown" && !proposal["scope"].toObject().contains("max_amount_micros"), "未知价格被伪造");
        VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
        const auto receipt = VideoSubmission::consume(store, pid, "就按这个生成", "native-m2");
        need(receipt.value("status") == "confirmed" && receipt.value("scope").toObject().value("price_status") == "unknown",
            "目录费用缺失阻断制作确认或被误报为已核价");
        VideoSubmission::authorizeRequest(store, jobFor(p, "S1"));
    });
    test("人工确认在忙碌时留存，重启后自动续同一原任务且重复更新不重新领取", [&] {
        QTemporaryDir directory; Store store(directory.path());
        const auto project = fixture(store);
        const auto pid = project.value("id").toString();
        auto origin = store.enqueue(pid, "agent", {{"text", "按项目方案做一个镜头"}});
        origin["protected_account_id"] = "mock-account"; origin["protected_identity_epoch"] = "mock-epoch";
        origin["status"] = "succeeded"; store.putJob(origin);
        const auto originId = origin.value("id").toString();
        const auto proposal = VideoSubmission::propose(store, pid, Array{"S1"}, "测试一条视频", originId);
        const auto id = proposal.value("id").toString();
        auto other = store.enqueue(pid, "agent", {{"text", "前一个在途回合"}});
        VideoSubmission::markPresented(store, pid, VideoSubmission::proposals(store, pid));
        const auto receipt = VideoSubmission::consume(store, pid, "可以提交", "durable-video-choice");
        {
            Engine engine(directory.path(), appRoot, skillRoot);
            need(engine.reconcileProductionConfirmations(pid).value(id) == "waiting_for_director" && store.job(originId) == origin,
                 "当前项目忙时重复提交或丢弃了确认");
        }
        other["status"] = "succeeded"; store.putJob(other);
        {
            Engine restarted(directory.path(), appRoot, skillRoot);
            auto changed = origin;
            changed["production_task"] = Object{{"paused", true}};
            store.putJob(changed);
            need(restarted.reconcileProductionConfirmations(pid).value(id) == "paused" && store.job(originId) == changed,
                 "用户暂停被自动恢复覆盖");
            store.putJob(origin);
            need(restarted.reconcileProductionConfirmations(pid).value(id) == "working", "重启后未沿真实确认恢复");
            const auto queued = store.job(originId);
            need(queued.value("status") == "queued" && queued.value("native_user_decision") == receipt &&
                 queued.value("applied_production_confirmations").toArray() == Array{"durable-video-choice"} &&
                 store.jobs(pid).size() == 2, "续行改了请求、重复创建任务或没有持久绑定原确认");
            restarted.reconcileProductionConfirmations(pid);
            need(store.job(originId) == queued, "后台重复核对重新领取了已接回的确认");
            auto interrupted = queued;
            interrupted["status"] = "unknown";
            interrupted["protected_seq"] = 1;
            interrupted["protected_pending_request"] = Object{{"run_id", originId}, {"request_id", originId + "-1"},
                {"seq", 1}, {"role", "main"}, {"input", Object{{"current_project", Object{{"id", pid}}}}}};
            auto waiting = interrupted;
            waiting["workspace_approval"] = Object{{"state", "waiting"}, {"id", "pending-file-decision"}};
            store.putJob(waiting);
            need(restarted.reconcileProductionConfirmations(pid).value(id) == "waiting_for_permission" &&
                 store.job(originId) == waiting, "文件审批等待时自动恢复改写了原任务");
            store.putJob(interrupted);
            need(restarted.reconcileProductionConfirmations(pid).value(id) == "checking_receipt", "续行中断后未核对原回执");
            const auto checking = store.job(originId);
            need(checking.value("status") == "queued" && checking.value("receipt_lookup_from") == "unknown" &&
                 checking.value("protected_pending_request") == interrupted.value("protected_pending_request") &&
                 store.jobs(pid).size() == 2, "后台回执核对改写原请求或创建新任务");
        }
    });
    return checks;
}
