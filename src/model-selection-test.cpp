#include "model-selection.h"
#include "engine.h"
#include "direction-review.h"
#include "access.h"
#include <QtGui/QImage>

Array modelSelectionTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        writeBytes(appRoot + "/acceptance/model-selection-tests.json", json(Object{{"running", name}, {"checks", checks}}, true));
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    auto rejected = [](const std::function<void()> &run) {
        bool blocked = false;
        try { run(); } catch (const Failure &) { blocked = true; }
        if (!blocked) throw Failure("未确认或不匹配的模型输入未被拦截");
    };
    auto proposalFixture = [&](const std::function<void(Store &, Engine &, const QString &, Object)> &run) {
        QTemporaryDir folder;
        Store data(folder.path() + "/production");
        data.setSetting("native-llm", {{"provider", "managed"}});
        data.setSetting("canvas-session", {{"account_id", "proposal-owner"}, {"identity_epoch", "proposal-epoch"}});
        const Array catalog{
            Object{{"id", "proposal-wan-a"}, {"family", "wan3"}, {"output", "video"}, {"configured", true}},
            Object{{"id", "proposal-wan-b"}, {"family", "wan3"}, {"output", "video"}, {"configured", true}},
            Object{{"id", "proposal-sd-a"}, {"family", "sd2.5"}, {"output", "video"}, {"configured", true}},
            Object{{"id", "disabled-wan"}, {"family", "wan3"}, {"output", "video"}, {"configured", false}},
            Object{{"id", "image-wan"}, {"family", "wan3"}, {"output", "image"}, {"configured", true}},
            Object{{"id", "director-video"}, {"family", "sd2.5"}, {"output", "video"}, {"configured", true}}};
        data.setSetting("desktop-media-catalog", {{"identity_epoch", "proposal-epoch"}, {"models", catalog}});
        const auto project = data.create("总导演技术模型建议", "甲听见敲门，放下杯子后望向门口。");
        const auto id = project["id"].toString();
        Engine director(data.root(), folder.path() + "/isolated-app", skillRoot);
        director.timer_.stop();
        const auto networkBefore = Access::testNetworkAudit();
        const auto job = director.startAgent(id, project["source"].toString(), "fixture-director", {});
        if (job.contains("production_task")) throw Failure("纯剧本夹具意外拥有制作委托");
        run(data, director, id, job);
        if (Access::testNetworkAudit() != networkBefore) throw Failure("技术模型建议触发了网络");
        for (const auto &value : data.jobs(id))
            if (value.toObject()["kind"] != "agent") throw Failure("技术模型建议创建了制作或独立审查任务");
    };
    test("纯剧本原生真人来源可由总导演免费提议模型并继续正常设计", [&] {
        proposalFixture([&](Store &data, Engine &, const QString &id, Object job) {
            const Object evidence{{"actor", "director_proposal"}, {"source_job_id", job["id"]}};
            auto project = ModelSelection::choose(data, id, data.get(id)["revision"].toInt(), "wan3", "proposal-wan-a", evidence);
            const auto selected = ModelSelection::state(project);
            if (selected["actor"] != "director_proposal" || selected["status"] != "selected" || selected.contains("quote") ||
                selected["selection_scope"] != "planning_only_not_video_submission_authorization" ||
                !selected["requires_video_fee_confirmation"].toBool() || !project["reviews"].toArray().isEmpty())
                throw Failure("技术建议被冒充人选模型、费用授权或QA通过");
            auto bible = project["bible"].toObject(); bible["visual"] = "室内自然光，先听见再反应";
            project = data.save(id, project["revision"].toInt(), {{"bible", bible},
                {"scenes", Array{Object{{"id", "SC1"}}}},
                {"shots", Array{Object{{"id", "S1"}, {"scene_id", "SC1"}, {"duration", 4}, {"intent", "看见注意力变化"}}}}},
                "依据总导演技术建议继续设计", true);
            const auto before = project;
            if (ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-a", evidence) != before)
                throw Failure("重复技术建议不是幂等");
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", "proposal-sd-a", evidence);
            if (ModelSelection::state(project)["family"] != "sd2.5" || ModelSelection::state(project)["actor"] != "director_proposal")
                throw Failure("无用户约束的技术建议无法调整");
        });
    });
    test("总导演建议严格拒绝假源身份失效暂停及未配置错模型线路且原子保留项目", [&] {
        for (const auto &mode : QStringList{"missing_id", "missing_source", "fake_job", "tampered_source", "epoch", "account", "codex",
                 "wrong_project", "wrong_origin", "cancelled", "unknown", "paused", "budget_pause", "task_paused", "job_paused", "protected_epoch", "protected_account",
                 "empty_route", "disabled_route", "wrong_family", "image_route", "missing_route", "catalog_epoch", "conflicting_fixed_route"}) {
            proposalFixture([&](Store &data, Engine &, const QString &id, Object job) {
                auto target = id;
                auto route = QString("proposal-wan-a");
                auto sourceId = job["id"].toString();
                if (mode == "missing_id") sourceId.clear();
                else if (mode == "missing_source") data.setSetting("native-human-source/" + sourceId, {});
                else if (mode == "fake_job") sourceId = data.enqueue(id, "agent", {{"text", "甲听见敲门。"}})["id"].toString();
                else if (mode == "epoch" || mode == "account")
                    data.setSetting("canvas-session", {{"account_id", mode == "account" ? "other-owner" : "proposal-owner"},
                        {"identity_epoch", mode == "epoch" ? "other-epoch" : "proposal-epoch"}});
                else if (mode == "wrong_project") target = data.create("其他项目")["id"].toString();
                else if (mode == "empty_route") route.clear();
                else if (mode == "disabled_route") route = "disabled-wan";
                else if (mode == "wrong_family") route = "proposal-sd-a";
                else if (mode == "image_route") route = "image-wan";
                else if (mode == "missing_route") route = "missing-wan";
                else if (mode == "conflicting_fixed_route") route = "director-video";
                else if (mode == "catalog_epoch") {
                    auto cache = data.setting("desktop-media-catalog"); cache["identity_epoch"] = "old-epoch";
                    data.setSetting("desktop-media-catalog", cache);
                } else {
                    if (mode == "codex") { auto payload = job["payload"].toObject(); payload["actor"] = "codex"; job["payload"] = payload; }
                    else if (mode == "tampered_source") { auto source = job["native_human_source"].toObject(); source["text"] = "替换消息"; job["native_human_source"] = source; }
                    else if (mode == "wrong_origin") {
                        auto source = job["native_human_source"].toObject(); source["origin"] = "tool";
                        job["native_human_source"] = source; data.setSetting("native-human-source/" + sourceId, source);
                    } else if (mode == "budget_pause") job["budget_pause"] = Object{{"reason", "active_budget_limit"}};
                    else if (mode == "task_paused") job["production_task"] = Object{{"paused", true}};
                    else if (mode == "job_paused") job["paused"] = true;
                    else if (mode == "protected_epoch") job["protected_identity_epoch"] = "old-epoch";
                    else if (mode == "protected_account") job["protected_account_id"] = "other-owner";
                    else job["status"] = mode;
                    data.putJob(job);
                }
                const auto before = data.get(target);
                rejected([&] { ModelSelection::choose(data, target, before["revision"].toInt(), "wan3", route,
                    {{"actor", "director_proposal"}, {"source_job_id", sourceId}}); });
                if (data.get(target) != before) throw Failure("被拒技术建议修改了项目 · " + mode);
            });
        }
    });
    test("真实runner读取插入的null与空budget_pause不阻塞非付费规划而活动及畸形暂停拒绝", [&] {
        for (const auto &mode : QStringList{"missing", "runner_null", "empty_object", "active", "string", "empty_string", "number", "true", "false", "array", "empty_array"}) {
            proposalFixture([&](Store &data, Engine &, const QString &id, Object job) {
                const bool noPause = mode == "missing" || mode == "runner_null" || mode == "empty_object";
                if (mode == "runner_null") {
                    // Reproduce the actual old runner's non-const operator[] probe.
                    const QJsonValue probe = job["budget_pause"];
                    if (!probe.isNull() || !job.contains("budget_pause")) throw Failure("未复现runner插入null");
                } else if (mode == "empty_object") job["budget_pause"] = Object{};
                else if (mode == "active") job["budget_pause"] = Object{{"reason", "budget_limit"}};
                else if (mode == "string") job["budget_pause"] = "paused";
                else if (mode == "empty_string") job["budget_pause"] = "";
                else if (mode == "number") job["budget_pause"] = 0;
                else if (mode == "true") job["budget_pause"] = true;
                else if (mode == "false") job["budget_pause"] = false;
                else if (mode == "array") job["budget_pause"] = Array{"paused"};
                else if (mode == "empty_array") job["budget_pause"] = Array{};
                data.putJob(job);
                const auto before = data.get(id);
                const Object evidence{{"actor", "director_proposal"}, {"source_job_id", job["id"]}};
                if (noPause) {
                    const auto saved = ModelSelection::choose(data, id, before["revision"].toInt(), "wan3", "proposal-wan-a", evidence);
                    if (ModelSelection::state(saved)["actor"] != "director_proposal" ||
                        !ModelSelection::state(saved)["requires_video_fee_confirmation"].toBool())
                        throw Failure("无暂停状态未保留非付费规划与视频确认边界 · " + mode);
                } else {
                    rejected([&] { ModelSelection::choose(data, id, before["revision"].toInt(), "wan3", "proposal-wan-a", evidence); });
                    if (data.get(id) != before) throw Failure("活动或畸形暂停没有原子拒绝 · " + mode);
                }
            });
        }
    });
    test("用户模型与非空线路约束在总导演补线路及后续技术建议间持续保留", [&] {
        proposalFixture([&](Store &data, Engine &, const QString &id, Object job) {
            const Object evidence{{"actor", "director_proposal"}, {"source_job_id", job["id"]}};
            auto project = ModelSelection::choose(data, id, data.get(id)["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-a", evidence);
            auto selected = ModelSelection::state(project);
            if (selected["actor"] != "director_proposal" || selected["user_constraint"].toObject()["family"] != "wan3" ||
                !selected["user_constraint"].toObject()["route"].toString().isEmpty()) throw Failure("补线路丢掉用户family约束");
            rejected([&] { ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", "proposal-sd-a", evidence); });
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-b", evidence);
            rejected([&] { ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", "proposal-sd-a", evidence); });
            const auto chat = data.enqueue(id, "agent", {{"text", "用Wan3"}, {"actor", "user"}});
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-a",
                {{"source_job_id", chat["id"]}, {"quote", "用Wan3"}});
            const auto before = project;
            if (ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-a", evidence) != before ||
                ModelSelection::state(before)["actor"] != "user_chat") throw Failure("同线路建议覆盖原用户actor");
            rejected([&] { ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-b", evidence); });
            rejected([&] { ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", "proposal-sd-a", evidence); });
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", {}, {{"actor", "user_interface"}});
            project = ModelSelection::choose(data, id, project["revision"].toInt(), "sd2.5", "proposal-sd-a", evidence);
            selected = ModelSelection::state(project);
            if (selected["user_constraint"].toObject()["family"] != "sd2.5") throw Failure("真实用户新选择未更新约束");
            rejected([&] { ModelSelection::choose(data, id, project["revision"].toInt(), "wan3", "proposal-wan-a", evidence); });
        });
    });
    QTemporaryDir temporary;
    Store store(temporary.path() + "/production");
    Engine engine(store.root(), appRoot, skillRoot);
    engine.timer_.stop();
    auto project = store.create("模型前置隔离项目", "甲听见敲门后望向门口。");
    const auto pid = project["id"].toString();
    const Array models{Object{{"id", "director-video"}, {"name", "Wan3"}, {"output", "video"}},
        Object{{"id", "sd25-15s"}, {"name", "Seedance 2.5 VD"}, {"output", "video"}},
        Object{{"id", "route-other"}, {"name", "Seedance 2.5 第二线路"}, {"output", "video"}}};
    auto chooseUi = [&](const QString &family, const QString &route = QString()) {
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), family, route, {{"actor", "user_interface"}});
    };
    auto chat = [&](const QString &text, const QString &family, const QString &quote, const QString &actor = "user") {
        const auto job = store.enqueue(pid, "agent", {{"text", text}, {"actor", actor}});
        return ModelSelection::choose(store, pid, store.get(pid)["revision"].toInt(), family, {},
            {{"source_job_id", job["id"]}, {"quote", quote}});
    };
    test("新项目模型未定且P0原稿分析可保存", [&] {
        if (ModelSelection::state(project)["status"] != "unselected") throw Failure("新项目被默认选模");
        project = store.save(pid, project["revision"].toInt(), {{"analysis", Object{{"structure", "敲门后才反应"}}}}, "解析原稿", true);
        project = store.save(pid, project["revision"].toInt(), {{"source", "甲听见敲门后望向门口。"},
            {"bible", Object{{"visual", ""}, {"space", ""}, {"sound", ""}}}}, "界面保存原稿与空基准");
        project = store.save(pid, project["revision"].toInt(), {{"bible", Object{}}}, "旧项目空创作基准");
        project = store.save(pid, project["revision"].toInt(), {{"source", "原稿解析可继续"},
            {"bible", Object{{"visual", ""}, {"space", ""}, {"sound", ""}}}}, "空基准补齐后仍可保存原稿");
    });
#if FBWX_DEVELOPER_BUILD
    test("统一导演工具不再暴露独立Wan3技能且接收阶段可见选模规则", [&] {
        for (const auto &entry : engine.toolDefinitions()["tools"].toArray())
            if (entry.toObject()["function"].toObject()["name"] == "read_wan3_skill") throw Failure("旧独立技能仍对模型暴露");
        Object job;
        const auto result = engine.callTool(store, pid, "read_director_rules", {{"stage", "P0"}}, job);
        bool found = false;
        for (const auto &document : result["covered_documents"].toArray())
            found |= document.toObject()["name"] == "references/model-selection.md";
        if (!found) throw Failure("接收阶段缺选模规则");
    });
#endif
    test("模型未定时导演设计与暂存入口均阻止提前设计", [&] {
        const Object patch{{"scenes", Array{Object{{"id", "SC1"}, {"title", "室内"}}}}};
        rejected([&] { store.save(pid, project["revision"].toInt(), patch, "设计", true); });
        rejected([&] { store.stageDirection(pid, "draft", project["revision"].toInt(), 0, patch, {}, 0, "设计"); });
    });
    test("模型未定时独立图像资产用途保持可用", [&] {
        project = store.save(pid, project["revision"].toInt(), {{"assets", Array{Object{{"id", "character"},
            {"title", "人物"}, {"kind", "character"}, {"description", "人物定妆图"}, {"versions", Array{}}, {"adopted", ""}}}}}, "独立图像资产", true);
    });
    test("旧项目无模型记录时暂存制作进度保留已有设计且允许提交", [&] {
        QTemporaryDir folder;
        Store legacy(folder.path());
        auto old = legacy.create("旧项目进度验证");
        const auto oldId = old["id"].toString();
        old = ModelSelection::choose(legacy, oldId, old["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        auto bible = old["bible"].toObject();
        bible["visual"] = "归档项目已有画风";
        old = legacy.save(oldId, old["revision"].toInt(), {{"bible", bible}}, "构造既有设计");
        bible.remove("video_model_selection");
        old = legacy.save(oldId, old["revision"].toInt(), {{"bible", bible}}, "构造旧项目模型字段缺失");
        auto staged = legacy.stageDirection(oldId, "metadata", old["revision"].toInt(), 0,
            {{"bible", Object{{"production_status", "已完成素材整理"}}}}, {}, 0, "更新进度");
        old = legacy.commitDirection(oldId, "metadata", staged["draft_revision"].toInt());
        if (old["bible"].toObject()["visual"] != "归档项目已有画风" || ModelSelection::state(old)["status"] != "unselected")
            throw Failure("非设计进度修改覆盖旧设计或擅自默认模型");
    });
    test("真实试片描述由导演理解并保存模型，无需用户改写指令", [&] {
        const auto text = QString("片子还是6秒三镜，做成16:9横屏。先只准备第一镜的2秒Wan3样片，文字生成，无字幕、无对白、无额外生图，给我一条720p报价，最多0.64元。我确认再提交。");
        chooseUi("sd2.5");
        const auto before = Access::testNetworkAudit();
        const auto job = engine.startAgent(pid, text, "fixture-director", {});
        auto active = job;
        const auto updated = engine.callTool(store, pid, "select_video_model",
            {{"revision", project["revision"]}, {"family", "wan3"}, {"quote", "第一镜的2秒Wan3样片"}}, active);
        project = store.get(pid);
        const auto selected = updated["video_model_selection"].toObject();
        if (selected["family"] != "wan3" || selected["source_job_id"] != job["id"] ||
            selected["quote"] != "第一镜的2秒Wan3样片" || updated["revision"] != project["revision"] ||
            Access::testNetworkAudit() != before) throw Failure("导演选择未落盘或意外调用网络");
        for (const auto &value : store.jobs(pid))
            if (value.toObject()["kind"] != "agent") throw Failure("模型选择创建了制作订单");
    });
    test("明确选择支持排除另一模型及真实用户来源", [&] {
        project = chat("这次用Wan3，不用SD2.5", "wan3", "这次用Wan3，不用SD2.5");
        if (ModelSelection::state(project)["family"] != "wan3") throw Failure("选择没有保存");
        rejected([&] { chat("这次用SD2.5", "sd2.5", "这次用SD2.5", "codex"); });
    });
    test("真实多段完整验收请求中的模型确定为Wan3与确定使用自然表述可明确选模", [&] {
        // Inline the complete actual human request: no dependency on a live project or tmp file.
        const auto request = QString::fromUtf8(R"REQUEST(请你作为这个隔离项目的总导演，依据已保存的《纸船归航》原稿，自主完成专业分析、必要设计与技术补齐，制作并检查这一个2秒连续镜头，再剪辑导出可审看的试片与审片包。不是整部扩写长片，不要扩成多镜头批量制作；不要只回复“开始”，请实际调用工具推进，不必逐阶段向我审批或让我补技术字段。
本轮模型确定为Wan3，480p、16:9、24fps、2秒，仅1条供应商视频任务。剧情以原稿为准：雨后白色纸船在浅水洼中轻轻漂过一片红叶，固定近景，无人、无对白、无字幕、无配乐，保留轻微水声。
已有PROP_paper_boat真实已付费素材与候选V1，请复用，不要再次付费生图；素材板用于纸船造型和材质参考，不要把整张白底拼版直接当视频首帧。输入模式与参考绑定请依据真实线路能力判断；需要时可只将已确认物性整理入正文，不伪造参考能力或审核结论。
这个新隔离项目已在服务器设置导演及独立审核总计量上限US$6、视频CNY0.30，不能自行提高或绕过；这是验收限额，不要求普通创作项目都设预算。实际视频提交前先保存并给出本批真实内容、模型、数量和可信报价的原生费用提案，最多CNY0.30；待我在原生对话确认后执行该批，不额外逐镜确认。不自动开新批、补拍或重生；未知价、超价、超限、缺真实能力就明确停下说明。恢复只查询/下载原请求，不换号重新计费。
生成成功后以真实媒体检查画面、运动、纸船材质、红叶关系和水声，区分文字推演、抽帧、连续画面与实际音频覆盖；不把静图审查当成成片音画合格。修复可用同一已生成素材完成的剪辑问题并导出。未通过就如实说明，不假称整片交付。请现在实际推进到可执行的原生费用提案或明确技术阻碍。)REQUEST");
        const auto networkBefore = Access::testNetworkAudit();
        // Each positive must create a new selection; same family/route intentionally
        // preserves the prior actor/quote rather than rewriting confirmation history.
        chooseUi("sd2.5");
        project = chat(request, "wan3", "本轮模型确定为Wan3");
        const auto selected = ModelSelection::state(project);
        if (selected["actor"] != "user_chat" || selected["family"] != "wan3" || selected["quote"] != "本轮模型确定为Wan3")
            throw Failure("真实完整请求的明确模型决定仍被拒绝或冒充导演建议");
        chooseUi("sd2.5");
        project = chat(request, "wan3", request);
        if (ModelSelection::state(project)["actor"] != "user_chat" || ModelSelection::state(project)["quote"] != request)
            throw Failure("全文引用没有保存真实明确选模来源");
        chooseUi("sd2.5");
        project = chat("本轮模型确定使用Wan3", "wan3", "本轮模型确定使用Wan3");
        if (ModelSelection::state(project)["family"] != "wan3" || ModelSelection::state(project)["actor"] != "user_chat" ||
            ModelSelection::state(project)["quote"] != "本轮模型确定使用Wan3" || Access::testNetworkAudit() != networkBefore)
            throw Failure("明确自然中文选模失败或触发网络");
    });
    test("导演可选填引用，来源项目和账号归属仍须匹配", [&] {
        chooseUi("sd2.5");
        const auto before = store.get(pid);
        rejected([&] { chat("按之前选好的做第一镜", "wan3", "我明确选择Wan3"); });
        const auto otherProject = store.create("另一项目")["id"].toString();
        const auto otherMessage = store.enqueue(otherProject, "agent", {{"text", "这条用Wan3"}});
        rejected([&] { ModelSelection::choose(store, pid, before["revision"].toInt(), "wan3", {},
            {{"source_job_id", otherMessage["id"]}}); });
        auto otherAccount = store.enqueue(pid, "agent", {{"text", "这条用Wan3"}});
        otherAccount["protected_account_id"] = "elsewhere";
        store.putJob(otherAccount);
        rejected([&] { ModelSelection::choose(store, pid, before["revision"].toInt(), "wan3", {},
            {{"source_job_id", otherAccount["id"]}}); });
        if (store.get(pid) != before) throw Failure("无效消息来源修改了项目");
        project = chat("按之前选好的做第一镜", "wan3", {});
        if (ModelSelection::state(project)["family"] != "wan3" ||
            ModelSelection::state(project)["source_job_id"].toString().isEmpty()) throw Failure("可选引用阻塞了导演续做");
    });
    test("用户明确委托选择可由导演落盘", [&] {
        project = chat("你来选择适合这个项目的模型", "sd2.5", "你来选择适合这个项目的模型");
    });
    test("相同模型及线路重复选择保持幂等", [&] {
        const auto before = project;
        chooseUi("sd2.5");
        if (project != before) throw Failure("重复确认产生新版本");
    });
    test("制作模型与实际线路统一映射且多线路需明确", [&] {
        if (ModelSelection::familyForRoute("sd25-15s", models) != "sd2.5") throw Failure("SD线路别名无法识别");
#if FBWX_DEVELOPER_BUILD
        const auto alias = Rules(skillRoot).read("P1", 0, {}, "sd25-15s");
        bool routed = false;
        for (const auto &document : alias["documents"].toArray()) routed |= document.toObject()["name"] == "references/seedance25-auto-production.md";
        if (!routed) throw Failure("规则读取没有复用实际线路模型别名");
#endif
        rejected([&] { ModelSelection::resolveRoute(project, models); });
        rejected([&] { ModelSelection::requireRoute(project, "director-video", models); });
        chooseUi("sd2.5", "sd25-15s");
        if (ModelSelection::resolveRoute(project, models) != "sd25-15s") throw Failure("明确线路未采用");
        rejected([&] { ModelSelection::requireRoute(project, "route-other", models); });
    });
    test("SD2.5 横竖两条线路按项目画幅解析，已明确线路仍保留", [&] {
        chooseUi("sd2.5");
        const auto routes = Array{
            Object{{"id", "sd25-15s"}, {"output", "video"},
                {"presets", Array{Object{{"id", "portrait"}, {"size", "720p"}, {"aspect_ratio", "9:16"}}}}},
            Object{{"id", "sd25-15s-16x9"}, {"output", "video"},
                {"presets", Array{Object{{"id", "landscape"}, {"size", "720p"}, {"aspect_ratio", "16:9"}}}}}};
        auto format = [](Object value, int width, int height) {
            auto spec = value["spec"].toObject();
            spec["width"] = width;
            spec["height"] = height;
            value["spec"] = spec;
            return value;
        };
        if (ModelSelection::resolveRoute(format(project, 1280, 720), routes) != "sd25-15s-16x9" ||
            ModelSelection::resolveRoute(format(project, 720, 1280), routes) != "sd25-15s")
            throw Failure("仅选家族的项目没有解析到对应画幅线路");
        rejected([&] { ModelSelection::resolveRoute(format(project, 1920, 1080), routes); });
        chooseUi("sd2.5", "sd25-15s");
        if (ModelSelection::resolveRoute(format(project, 1280, 720), routes) != "sd25-15s")
            throw Failure("项目显式选定的线路被自动替换");
    });
    test("缺少线路不阻塞设计且在实际生成时提示配置", [&] {
        chooseUi("wan3");
        auto bible = project["bible"].toObject(); bible["visual"] = "室内柔和光线";
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}}, "建立创作基准", true);
        rejected([&] { ModelSelection::resolveRoute(project, {}); });
    });
    test("常规阶段保存不能伪造或删除模型确认", [&] {
        auto bible = project["bible"].toObject(); bible.remove("video_model_selection");
        rejected([&] { store.save(pid, project["revision"].toInt(), {{"bible", bible}}, "伪造", true); });
    });
    test("切换模型及同模型线路变动均更换设计依据", [&] {
        const auto before = digest(DirectionReview::input(project, {}));
        chooseUi("sd2.5", "sd25-15s");
        const auto changed = digest(DirectionReview::input(project, {}));
        if (before == changed) throw Failure("模型切换未使旧依据失效");
        chooseUi("sd2.5", "route-other");
        if (changed == digest(DirectionReview::input(project, {}))) throw Failure("同模型线路切换沿用旧依据");
    });
#if FBWX_DEVELOPER_BUILD
    auto readAll = [&](Object &job, const QString &document = QString(), int firstOffset = 0) {
        Object result;
        int offset = firstOffset;
        for (int pages = 0; pages < 30; ++pages) {
            Object args{{"stage", "P1"}, {"offset", offset}};
            if (!document.isEmpty()) args["document"] = document;
            result = engine.callTool(store, pid, "read_director_rules", args, job);
            if (!result["next_offset"].isDouble()) return result;
            offset = result["next_offset"].toInt();
        }
        throw Failure("规则分页未结束");
    };
    test("模型相关设计写入要求本轮完整专项读取且原稿分析保持可用", [&] {
        chooseUi("sd2.5");
        Object proof;
        engine.callTool(store, pid, "save_direction", {{"revision", project["revision"]},
            {"patch", Object{{"analysis", Object{{"theme", "先收到刺激再改变注意"}}}}}, {"note", "事实分析"}}, proof);
        project = store.get(pid);
        const Object changes{{"bible", Object{{"visual", "当前SD设计画风"}}}};
        rejected([&] { engine.callTool(store, pid, "save_direction", {{"revision", project["revision"]},
            {"patch", changes}, {"note", "未读专项"}}, proof); });
        rejected([&] { engine.callTool(store, pid, "stage_direction", {{"draft_id", "unchecked"}, {"revision", project["revision"]},
            {"draft_revision", 0}, {"patch", changes}}, proof); });
        readAll(proof);
        engine.callTool(store, pid, "save_direction", {{"revision", project["revision"]},
            {"patch", changes}, {"note", "读完当前专项后设计"}}, proof);
        project = store.get(pid);
        chooseUi("wan3");
        rejected([&] { engine.callTool(store, pid, "save_direction", {{"revision", project["revision"]},
            {"patch", Object{{"bible", Object{{"visual", "切换后的新设计"}}}}}, {"note", "旧专项证据"}}, proof); });
    });
    test("所选Wan3通过统一规则入口读取专项与官方全文", [&] {
        chooseUi("wan3");
        Object job;
        const auto result = readAll(job);
        if (!result["model_rules_complete"].toBool() || !job["wan_skill_read"].toBool() ||
            job["model_rules_selection_id"] != ModelSelection::state(project)["selection_id"])
            throw Failure("统一读取未形成当前模型完整证据");
    });
    test("Wan3包装规则与官方正文可分别累积完整阅读", [&] {
        Object job;
        readAll(job, "references/wan3-execution.md");
        if (job["wan_skill_read"].toBool()) throw Failure("只读包装文档即冒充完整官方读取");
        readAll(job, "references/wan3-official.md");
        if (!job["wan_skill_read"].toBool()) throw Failure("分别完整阅读不能合并证据");
    });
    test("跳过官方文档开头不能伪装完整覆盖", [&] {
        Object job;
        readAll(job, "references/wan3-execution.md");
        readAll(job, "references/wan3-official.md", 1);
        if (job["wan_skill_read"].toBool()) throw Failure("缺首字符却授予完整规则证据");
    });
    test("模型切换后旧规则证据不能保存新正文且其他专项不代签当前模型", [&] {
        Object job;
        readAll(job);
        chooseUi("sd2.5");
        rejected([&] { engine.callTool(store, pid, "save_video_prompt", {{"target_id", "S1"}, {"prompt", "测试正文"}}, job); });
        Object other;
        const auto result = engine.callTool(store, pid, "read_director_rules", {{"stage", "P1"}, {"model", "wan3"}}, other);
        if (result["model_matches_selection"].toBool() || other.contains("model_rules_selection_id"))
            throw Failure("读取其他模型专项授予当前模型证据");
    });
    test("普通摄影镜头按所选SD线路准备且启用Wan配置仍不改派", [&] {
        auto step = [&](const QString &name) { writeBytes(appRoot + "/acceptance/model-selection-route-progress.json", json(Object{{"step", name}}, true)); };
        step("setup");
        QTemporaryDir folder;
        Store isolated(folder.path() + "/production");
        const auto toolsRoot = folder.path() + "/app";
        const Object model{{"id", "sd25-isolated"}, {"name", "SD2.5 隔离线路"}, {"model", "seedance2.5"},
            {"output", "video"}, {"protocol", "legacy-video"}, {"max_references", 9}, {"seconds", Array{15}},
            {"presets", Array{Object{{"id", "720p-9_16"}, {"size", "720p"}, {"aspect_ratio", "9:16"}}}},
            {"formats", Array{"provider"}}};
        writeBytes(toolsRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{model}}})));
        isolated.setSetting("wan-api", {{"enabled", true}});
        auto film = isolated.create("摄影镜头SD隔离验证");
        const auto filmId = film["id"].toString();
        film = ModelSelection::choose(isolated, filmId, film["revision"].toInt(), "sd2.5", "sd25-isolated", {{"actor", "user_interface"}});
        auto spec = film["spec"].toObject(); spec["width"] = 720; spec["height"] = 1280;
        QImage image(72, 128, QImage::Format_RGB32); image.fill(Qt::white);
        const auto file = folder.path() + "/geometry.png";
        if (!image.save(file)) throw Failure("隔离分镜无法保存");
        const auto medium = isolated.ingest(filmId, file, {{"kind", "image"}, {"width", 72}, {"height", 128}, {"mime", "image/png"}});
        const Object shot{{"id", "S1"}, {"title", "等待后抬眼"}, {"duration", 15}, {"asset_ids", Array{}},
            {"intent", "看见注意力的变化"}, {"action", "先整理桌面，敲门后抬眼"}, {"camera", "固定近景"},
            {"sound", "画外敲门与环境底"}, {"continuity", "手留在桌面"}, {"storyboard", medium["id"]}, {"imageReview", "隔离图已核对"}};
        film = isolated.save(filmId, film["revision"].toInt(), {{"spec", spec}, {"shots", Array{shot}}}, "隔离设计");
        step("design_saved");
        Engine selectedEngine(isolated.root(), toolsRoot, skillRoot);
        selectedEngine.timer_.stop();
        const auto sameSelection = ModelSelection::state(film);
        const auto request = isolated.enqueue(filmId, "agent", {{"text", "继续用SD2.5"}, {"actor", "user"}});
        Object choiceJob;
        selectedEngine.callTool(isolated, filmId, "select_video_model", {{"revision", film["revision"]},
            {"family", "sd2.5"}, {"source_job_id", request["id"]}, {"quote", "继续用SD2.5"}}, choiceJob);
        if (ModelSelection::state(isolated.get(filmId)) != sameSelection) throw Failure("省略线路的重复模型确认清除了既有线路");
        Object proof;
        int offset = 0;
        for (;;) {
            const auto page = selectedEngine.callTool(isolated, filmId, "read_director_rules", {{"stage", "P1"}, {"offset", offset}}, proof);
            if (!page["next_offset"].isDouble()) break;
            offset = page["next_offset"].toInt();
        }
        step("rules_read");
        selectedEngine.callTool(isolated, filmId, "save_video_prompt", {{"target_id", "S1"}, {"prompt", "持续整理桌面，画外敲门后抬眼。"}}, proof);
        step("prompt_saved");
        const auto queued = selectedEngine.enqueueGeneration(isolated, filmId, "S1", "video");
        step("queued");
        const auto payload = queued["payload"].toObject(), plan = payload["plan"].toObject();
        if (payload.contains("wan_api") || payload["canvas_provider"].toObject()["id"] != "sd25-isolated" ||
            plan["model_route"] != "sd25-isolated" || plan["provider_plan"].toObject()["seconds"] != 15)
            throw Failure("已选SD的摄影镜头误入Wan或丢失规格");
        auto hashInput = plan; hashInput.remove("sha256");
        if (plan["sha256"] != digest(hashInput)) throw Failure("最终任务快照哈希未覆盖实际选择");
        film = isolated.get(filmId);
        ModelSelection::choose(isolated, filmId, film["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        step("switched");
        auto attempt = queued;
        rejected([&] { selectedEngine.generate(isolated, attempt, std::make_shared<std::atomic_bool>(false), [](const QString &) {}); });
        step("old_queue_blocked");
    });
    test("同轮规则热更新后旧完整阅读证据无法继续保存正文", [&] {
        QTemporaryDir folder;
        const auto rulesPath = folder.path() + "/rules";
        writeBytes(rulesPath + "/SKILL.md", "isolated director entry");
        writeBytes(rulesPath + "/VERSION", "isolated");
        for (const auto &name : {"creative_baseline.md", "scene-direction-and-execution.md", "local-integration-policy.md"})
            writeBytes(rulesPath + "/references/" + name, "isolated director rules");
        writeBytes(rulesPath + "/references/seedance25-auto-production.md", "first rule version");
        Engine isolatedEngine(store.root(), appRoot, rulesPath);
        isolatedEngine.timer_.stop();
        Object proof;
        const auto page = isolatedEngine.callTool(store, pid, "read_director_rules", {{"stage", "P1"}}, proof);
        if (!page["model_rules_complete"].toBool()) throw Failure("隔离规则全文未形成证据");
        writeBytes(rulesPath + "/references/seedance25-auto-production.md", "second rule version");
        QString error;
        try { isolatedEngine.callTool(store, pid, "save_video_prompt", {{"target_id", "S1"}, {"prompt", "测试正文"}}, proof); }
        catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
        if (!error.contains("规则已更新")) throw Failure("规则热更新未在正文保存前拦截");
    });
#endif
    writeBytes(appRoot + "/acceptance/model-selection-tests.json", json(Object{{"checks", checks}}, true));
    return checks;
}
