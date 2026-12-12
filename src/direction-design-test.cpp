#include "direction-design.h"
#include "direction-review.h"
#include "engine.h"
#include "model-selection.h"
#include "direction-contract.h"
#include "access.h"
#include <QImage>
#include <cmath>

namespace {
void need(bool value, const QString &message) {
    if (!value)
        throw Failure(message);
}
Object edit(const Array &items) {
    return {{"schema", "direction-edit-plan/1"}, {"clips", items}};
}
Object designed(const Object &input) {
    const auto scope = input["scope"].toObject();
    Object patch;
    patch["scenes"] = Array{Object{{"id", "SC1"}, {"duration", 8}, {"title", "室内取杯"}}};
    if (scope["kind"] == "global")
        patch["bible"] = Object{
            {"edit_plan",
             edit(Array{Object{{"id", "scene-SC1"}, {"kind", "scene"}, {"scene_id", "SC1"}, {"duration", 8}},
                        Object{{"id", "title"}, {"kind", "title"}, {"duration", 2}, {"text", "结尾题卡"}}})}};
    else {
        patch["shots"] = Array{Object{{"id", "S1"},
                                      {"scene_id", "SC1"},
                                      {"duration", 8},
                                      {"intent", "观察任务与注意力"},
                                      {"action", "甲取杯，听到乙说话后看向门口"},
                                      {"camera", "固定中景"},
                                      {"geometry_prompt", "入点甲的手尚未接触杯子"},
                                      {"sound", "杯具与画外对白"},
                                      {"continuity", "先取杯，再听见并反应"},
                                      {"asset_ids", Array{}}}};
        patch["bible"] = Object{{"edit_plan", edit(Array{Object{{"id", "clip-S1"},
                                                                {"kind", "shot"},
                                                                {"scene_id", "SC1"},
                                                                {"shot_id", "S1"},
                                                                {"duration", 8}}})}};
    }
    return {{"schema", "direction-design-result/1"},
            {"scope", scope},
            {"proposal", patch},
            {"summary", "合成协议提案，尚未采用"},
            {"unresolved", Array{}},
            {"binding", Object{{"project_id", input["current_project"].toObject()["id"]},
                               {"design_basis", digest(input["design"])},
                               {"input_basis", digest(input)}}}};
}
Object completed(const Object &request) {
    return {{"status", "completed"},
            {"run_id", request["run_id"]},
            {"seq", request["seq"]},
            {"finish_reason", "stop"},
            {"content", QString::fromUtf8(json(designed(request["input"].toObject())))},
            {"tool_calls", Array{}},
            {"usage", Object{{"total_tokens", 100}}},
            {"billing",
             Object{{"ledger_ref", request["request_id"]}, {"actual_charge_micros", QJsonValue::Null}}}};
}
} // namespace

Array directionDesignTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        writeBytes(appRoot + "/acceptance/native-direction-design-case-progress.json",
                   json(Object{{"running", name}, {"checks", checks}}, true));
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &error) {
            checks.append(
                Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
        }
        writeBytes(appRoot + "/acceptance/native-direction-design-case-progress.json",
                   json(Object{{"completed", name}, {"checks", checks}}, true));
    };
    test("历史分量更新经正常暂存提交重建接续且保留记录与重试边界", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("旧接续分量回归", "人物与虫茧的位置由导演设计确定。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        QImage pixels(8, 8, QImage::Format_RGB32);
        pixels.fill(Qt::white);
        const auto imagePath = directory.path() + "/board.png";
        need(pixels.save(imagePath), "合成分镜保存失败");
        const auto medium = store.ingest(pid, imagePath, {{"kind", "image"}, {"width", 8}, {"height", 8}});
        Object shot{{"id", "S103"}, {"duration", 1}, {"asset_ids", Array{}},
                    {"continuity_in", "她动作停住、影到膝前之后抬头。"},
                    {"continuity_out", "两人站定在她左后方、约 1.5 米内；她抬头、指节收紧；虫茧在膝上。"},
                    {"storyboard", medium["id"]}, {"geometry_prompt", "既有冻结构图"},
                    {"state_out", "既有状态"}, {"custom", Object{{"retained", true}}}};
        const Object other{{"id", "S104"}, {"duration", 1}, {"asset_ids", Array{}}, {"custom", "other"}};
        project = store.save(pid, project["revision"].toInt(), {{"shots", Array{shot, other}}}, "旧版接续");
        const auto oldRevision = project["revision"].toInt();
        const auto oldShots = project["shots"].toArray();
        const auto expectedOut = "两人站定于她左后侧一步半；她抬头、指节收紧；虫茧竖在地面草垫上。";
        auto draft = store.stageDirection(pid, "alias-components", oldRevision, 0,
                                          {{"shots", Array{Object{{"id", "S104"}, {"sound", "风声"}}}}}, {}, 0, {});
        const Object incoming{{"shots", Array{Object{{"id", "S103"}, {"continuity_out", expectedOut}}}}};
        draft = store.stageDirection(pid, "alias-components", oldRevision, 1, incoming, {}, 0, {});
        need(store.stageDirection(pid, "alias-components", oldRevision, 1, incoming, {}, 0, {}) == draft,
             "相同分量更新重试改变了暂存稿");
        bool denied = false;
        try {
            store.stageDirection(pid, "alias-components", oldRevision, 1,
                                 {{"shots", Array{Object{{"id", "S103"}, {"sound", "过时请求"}}}}}, {}, 0, {});
        } catch (const Failure &) { denied = true; }
        need(denied && store.directionDraft(pid, "alias-components") == draft && store.get(pid) == project,
             "冲突写入改变了暂存稿或提前提交");
        project = store.commitDirection(pid, "alias-components", 2);
        const auto shots = project["shots"].toArray();
        const auto updated = shots[1].toObject();
        need(shots[0].toObject()["id"] == "S104" && updated["id"] == "S103" &&
                 updated["continuity_out"] == expectedOut &&
                 updated["continuity"].toString().contains("地面草垫") &&
                 !updated["continuity"].toString().contains("膝上") &&
                 updated["continuity_in"] == oldShots[0].toObject()["continuity_in"] &&
                 updated["storyboard"] == medium["id"] && updated["geometry_prompt"] == shot["geometry_prompt"] &&
                 updated["state_out"] == shot["state_out"] && updated["custom"] == shot["custom"] &&
                 store.getRevision(pid, oldRevision)["shots"].toArray() == oldShots &&
                 store.commitDirection(pid, "alias-components", 2) == project,
             "接续更新遗留旧派生值、丢失媒体/附加字段或改写旧版本");
        auto conflicted = updated;
        conflicted["continuity"] = "旧原生接续仍写虫茧在膝上。";
        auto conflictedShots = shots;
        conflictedShots[1] = conflicted;
        project = store.save(pid, project["revision"].toInt(), {{"shots", conflictedShots}}, "既有双字段冲突");
        const auto repairRevision = project["revision"].toInt();
        draft = store.stageDirection(pid, "same-value-repair", repairRevision, 0,
                                     {{"shots", Array{Object{{"id", "S103"}, {"action", "只改动作"}}}}}, {}, 0, {});
        need(draft["patch"].toObject()["shots"].toArray().first().toObject()["continuity"] == conflicted["continuity"],
             "无关动作更新擅自迁移旧冲突");
        draft = store.stageDirection(pid, "same-value-repair", repairRevision, 1, incoming, {}, 0, {});
        const auto repairedShots = draft["patch"].toObject()["shots"].toArray();
        need(repairedShots.first().toObject()["continuity"].toString().contains("地面草垫") &&
                 !repairedShots.first().toObject()["continuity"].toString().contains("膝上"),
             "同值重设旧分量未修复既有派生冲突");
        draft = store.stageDirection(pid, "same-value-repair", repairRevision, 2, incoming, {}, 0, {});
        need(draft["patch"].toObject()["shots"].toArray() == repairedShots &&
                 store.stageDirection(pid, "same-value-repair", repairRevision, 2, incoming, {}, 0, {}) == draft &&
                 store.get(pid) == project,
             "正确分量重复设置改变镜头内容、重复请求改变草稿或提前写入项目");
        store.stageDirection(pid, "same-value-repair", repairRevision, 3,
                             {{"shots", Array{Object{{"id", "S104"}}}}}, {}, 0, {});
        const auto repaired = store.commitDirection(pid, "same-value-repair", 4);
        need(repaired["shots"].toArray().size() == 2 &&
                 repaired["shots"].toArray().first().toObject()["continuity"].toString().contains("地面草垫") &&
                 store.getRevision(pid, repairRevision)["shots"].toArray()[1].toObject()["continuity"] == conflicted["continuity"],
             "同值修复提交丢失其他镜号或改写旧冲突版本");
    });
    test("四组旧分量只重建本组且显式原生字段优先", [&] {
        const Object project{{"assets", Array{Object{{"id", "A"}}, Object{{"id", "B"}}, Object{{"id", "C"}}}}};
        auto normalize = [&](const Object &shot) {
            return DirectionContract::normalizePatch(project, {{"shots", Array{shot}}})["shots"].toArray().first().toObject();
        };
        const Object original{{"id", "S1"}, {"why_now", "old purpose"}, {"shot_size", "old size"},
                              {"lens", "old lens"}, {"angle", "old angle"}, {"movement", "old move"},
                              {"frame", "old frame"}, {"continuity_in", "old in"}, {"continuity_out", "old out"},
                              {"assets", Array{"A"}}, {"characters", Array{"B"}}, {"props", Array{"C"}},
                              {"custom", Array{1, "retained"}}, {"storyboard", "retained-media-id"}};
        const auto before = normalize(original);
        for (const auto &field : {"shot_size", "lens", "angle", "movement", "frame"}) {
            const auto updated = normalize(DirectionContract::mergeShot(before, {{field, "new component"}}));
            need(updated["camera"].toString().contains("new component") &&
                     updated["continuity"] == before["continuity"] && updated["intent"] == before["intent"] &&
                     updated["asset_ids"] == before["asset_ids"] && updated["custom"] == before["custom"] &&
                     updated["storyboard"] == before["storyboard"], "摄影分量未按来源更新或改变了其他组");
        }
        for (const auto &field : {"continuity_in", "continuity_out"}) {
            const auto updated = normalize(DirectionContract::mergeShot(before, {{field, "new state"}}));
            need(updated["continuity"].toString().contains("new state") && updated["camera"] == before["camera"],
                 "接续分量未重建本组");
        }
        need(normalize(DirectionContract::mergeShot(before, {{"why_now", "new purpose"}}))["intent"] == "new purpose",
             "why_now 更新没有重建 intent");
        for (const auto &field : {"assets", "characters", "props"}) {
            const auto updated = normalize(DirectionContract::mergeShot(before, {{field, Array{}}}));
            need(updated["asset_ids"].toArray().size() == 2 && updated["camera"] == before["camera"],
                 "资产分量清空没有重新合并其余引用");
        }
        const QList<QPair<QString, Object>> explicitValues{
            {"intent", {{"why_now", "alias purpose"}, {"intent", "explicit canonical"}}},
            {"camera", {{"frame", "alias frame"}, {"camera", "explicit canonical"}}},
            {"continuity", {{"continuity_out", "alias out"}, {"continuity", "explicit canonical"}}},
            {"asset_ids", {{"props", Array{"A"}}, {"asset_ids", Array{"B"}}}}};
        for (const auto &item : explicitValues)
            need(normalize(DirectionContract::mergeShot(before, item.second))[item.first] == item.second[item.first],
                 "显式原生字段被同批旧分量反向覆盖");
        need(normalize(DirectionContract::mergeShot(before, {{"sound", "wind"}}))["camera"] == before["camera"] &&
                 normalize(DirectionContract::mergeShot(before, {{"frame", before["frame"]}})) == before,
             "无关更新或未变的旧分量改写了既有设计");
    });
    test("save_direction按id合并在字段来源丢失前更新原生接续", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("正常按id保存旧分量", "人物看向门口。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        project = store.save(pid, project["revision"].toInt(),
                             {{"shots", Array{Object{{"id", "S1"}, {"duration", 1}, {"asset_ids", Array{}},
                                                      {"continuity_in", "enter"}, {"continuity_out", "old exit"},
                                                      {"custom", "keep"}}}}}, "旧输入");
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        auto job = store.enqueue(pid, "agent", {{"text", "更新接续分量"}, {"actor", "codex"}});
        engine.callTool(store, pid, "save_direction",
                        {{"revision", project["revision"]}, {"merge_arrays", true},
                         {"patch", Object{{"shots", Array{Object{{"id", "S1"}, {"continuity_out", "new exit"}}}}}}}, job);
        const auto shot = store.get(pid)["shots"].toArray().first().toObject();
        need(shot["continuity"] == "入点 · enter\n出点 · new exit" && shot["duration"] == 1 && shot["custom"] == "keep",
             "正常按id保存没有更新派生接续或丢失未改字段");
    });
    test("独立设计正常工具入口按引用暂存场次与摄影且图文独立计时", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("独立高推理设计协议", "甲取杯。乙画外说等等，甲随后看向门口。结尾题卡。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        store.setSetting("canvas-session",
                         {{"account_id", "design-owner"}, {"identity_epoch", "design-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        auto job =
            store.enqueue(pid, "agent", {{"text", "设计完整十秒制作方案并暂存提交"}, {"actor", "codex"}});
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls;
            need(request["role"] == "direction_design" && !request.contains("tools"),
                 "独立设计未使用专属账号角色");
            const auto input = request["input"].toObject();
            const auto name = input["scope"].toObject()["kind"].toString();
            if (name == "scene")
                need(input["scope"].toObject()["target_duration"] == 8, "误把全片时长派发给了单场设计");
            writeBytes(appRoot + "/acceptance/native-direction-design-" + name + "-contract.json",
                       json(Object{{"input", input},
                                   {"response", designed(input)},
                                   {"qt_design_basis", digest(input["design"])},
                                   {"qt_input_basis", digest(input)}},
                            true));
            return completed(request);
        };
        const auto global = engine.callTool(store, pid, "plan_direction",
                                            {{"scope", "global"}, {"target_duration", 10}}, job);
        need(global["status"] == "completed" && global["production_ready"] == false &&
                 !global.contains("proposal") && store.get(pid) == project,
             "提案未通过引用返回或提前改写正式项目");
        const auto repeated = engine.callTool(store, pid, "plan_direction",
                                              {{"scope", "global"}, {"target_duration", 10}}, job);
        need(calls == 1 && repeated["plan_id"] == global["plan_id"], "同一独立提案重复收费");
        engine.callTool(store, pid, "stage_direction",
                        {{"draft_id", "design-draft"},
                         {"revision", project["revision"]},
                         {"draft_revision", 0},
                         {"plan_id", global["plan_id"]},
                         {"expected_counts", Object{{"scenes", 1}}},
                         {"expected_duration", 10}},
                        job);
        bool denied = false;
        try {
            store.commitDirection(pid, "design-draft", 1);
        } catch (const Failure &) {
            denied = true;
        }
        need(denied && store.get(pid) == project, "全局场次占位被当成已完成摄影提交");
        const auto scene = engine.callTool(store, pid, "plan_direction",
                                           {{"scope", "scene"},
                                            {"scene_id", "SC1"},
                                            {"target_duration", 10},
                                            {"draft_id", "design-draft"},
                                            {"foundation_plan_id", global["plan_id"]}},
                                           job);
        engine.callTool(store, pid, "stage_direction",
                        {{"draft_id", "design-draft"},
                         {"revision", project["revision"]},
                         {"draft_revision", 1},
                         {"plan_id", scene["plan_id"]}},
                        job);
        const auto again = engine.callTool(store, pid, "stage_direction",
                                           {{"draft_id", "design-draft"},
                                            {"revision", project["revision"]},
                                            {"draft_revision", 1},
                                            {"plan_id", scene["plan_id"]}},
                                           job);
        need(again["draft_revision"] == 2, "同一引用暂存重放没有复用原操作");
        const auto expectedShots =
            store.directionDraft(pid, "design-draft")["patch"].toObject()["shots"].toArray();
        for (int index = 0; index < 30; ++index) {
            const QByteArray allocation(16384, char(index));
            const auto page = engine.callTool(
                store, pid, "read_direction_draft",
                {{"draft_id", "design-draft"}, {"field", "shots"}, {"offset", 0}, {"limit", 1}}, job);
            need(page["shots"].toArray() == expectedShots && page["next_offset"].isNull() &&
                     allocation.size() == 16384,
                 "正常草稿分页读取丢失完整字段或使用了悬空JSON代理");
        }
        const auto saved = store.commitDirection(pid, "design-draft", 2);
        need(saved["shots"].toArray().size() == 1 && DirectionDesign::plannedDuration(saved) == 10 &&
                 saved["shots"].toArray().first().toObject()["duration"] == 8 &&
                 saved["timeline"].toArray().isEmpty() &&
                 DirectionDesign::productionIssues(saved).isEmpty() && calls == 2 &&
                 job["service_usage"].toArray().size() == 2,
             "完整提案转写失真、图文被造为摄影镜或费用丢失");
        need(saved["reviews"].toArray().isEmpty(), "提案被伪造为独立审查通过");
    });
    test("完整制作机械核缺场次归属与旧剪辑计划漏镜", [&] {
        Object project{{"scenes", Array{Object{{"id", "SC1"}, {"duration", 8}}}},
                       {"shots", Array{Object{{"id", "S1"}, {"duration", 8}}}}};
        need(!DirectionDesign::productionIssues(project).isEmpty(), "完整项目遗漏场次归属");
        project["shots"] = Array{Object{{"id", "S1"}, {"scene_id", "SC1"}, {"duration", 8}}};
        project["bible"] = Object{
            {"edit_plan",
             Object{{"clips", Array{Object{{"id", "old"}, {"shot_id", "removed"}, {"duration", 8}}}}}}};
        need(!DirectionDesign::productionIssues(project).isEmpty(), "旧剪辑计划引用与当前镜表错配仍通过");
    });
    test("执行源绑定保留摄影提示和分镜依据而真实设计变更仍使其失效", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("执行绑定依赖回归");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        auto bible = project["bible"].toObject();
        bible["edit_plan"] =
            edit(Array{Object{{"id", "clip"}, {"kind", "shot"}, {"shot_id", "S1"}, {"duration", 8}}});
        Object shot{{"id", "S1"},
                    {"duration", 8},
                    {"asset_ids", Array{}},
                    {"camera", "固定中景"},
                    {"geometry_prompt", "手尚未接触杯"},
                    {"imageReview", "离线依赖夹具记录"},
                    {"video_prompt", "原执行正文"},
                    {"video_prompt_basis", "fixture-basis"}};
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}, {"shots", Array{shot}}},
                             "依赖夹具");
        const auto boardBasis =
                       Store::storyboardBasis(project, project["shots"].toArray().first().toObject()),
                   filmBasis = Store::contextHash(project);
        const auto directionBasis = digest(DirectionReview::input(project, {}));
        auto plan = bible["edit_plan"].toObject();
        auto entries = plan["clips"].toArray();
        auto clip = entries.first().toObject();
        clip["source_binding"] = Object{{"media_id", "fixture-source"}, {"in", 2}, {"out", 10}};
        entries[0] = clip;
        plan["clips"] = entries;
        bible["edit_plan"] = plan;
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}}, "只更新执行源绑定");
        auto retained = project["shots"].toArray().first().toObject();
        need(retained["video_prompt"] == "原执行正文" && retained["imageReview"] == "离线依赖夹具记录" &&
                 Store::storyboardBasis(project, retained) == boardBasis &&
                 Store::contextHash(project) != filmBasis &&
                 digest(DirectionReview::input(project, {})) == directionBasis,
             "执行绑定无谓清空摄影设计或整片观察未失效");
        retained["camera"] = "改为俯视全景";
        project =
            store.save(pid, project["revision"].toInt(), {{"shots", Array{retained}}}, "实际摄影要求变化");
        need(!project["shots"].toArray().first().toObject().contains("video_prompt") &&
                 Store::storyboardBasis(project, project["shots"].toArray().first().toObject()) !=
                     boardBasis &&
                 digest(DirectionReview::input(project, {})) != directionBasis,
             "实际camera变更被执行元数据排除掩盖");
    });
    test("完整计划反序暂存按真实剪辑顺序提交并保留题卡后的摄影时间", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("反序场次暂存");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        auto bible = project["bible"].toObject();
        bible.remove("video_model_selection");
        bible["direction_plan_contract"] = Object{{"schema", "direction-production-plan/1"},
                                                  {"global_plan_id", "fixture-global"},
                                                  {"complete", true},
                                                  {"target_duration", 9}};
        const Object first{{"id", "scene1"}, {"kind", "scene"}, {"scene_id", "SC1"}, {"duration", 3}};
        const Object second{{"id", "scene2"}, {"kind", "scene"}, {"scene_id", "SC2"}, {"duration", 4}};
        const Object title{{"id", "title"}, {"kind", "title"}, {"duration", 2}, {"text", "转场"}};
        bible["edit_plan"] = edit(Array{first, title, second});
        store.stageDirection(pid, "reverse", project["revision"].toInt(), 0,
                             {{"bible", bible},
                              {"scenes", Array{Object{{"id", "SC1"}, {"duration", 3}},
                                               Object{{"id", "SC2"}, {"duration", 4}}}}},
                             {}, 9, "全局声画");
        Object b{{"id", "B"},
                 {"scene_id", "SC2"},
                 {"duration", 4},
                 {"asset_ids", Array{}},
                 {"custom", "原样保留B"}};
        const Object clipB{
            {"id", "clipB"}, {"kind", "shot"}, {"scene_id", "SC2"}, {"shot_id", "B"}, {"duration", 4}};
        store.stageDirection(
            pid, "reverse", project["revision"].toInt(), 1,
            {{"shots", Array{b}}, {"bible", Object{{"edit_plan", edit(Array{first, title, clipB})}}}}, {}, 0,
            "先写第二场");
        Object a{{"id", "A"},
                 {"scene_id", "SC1"},
                 {"duration", 3},
                 {"asset_ids", Array{}},
                 {"custom", "原样保留A"}};
        const Object clipA{
            {"id", "clipA"}, {"kind", "shot"}, {"scene_id", "SC1"}, {"shot_id", "A"}, {"duration", 3}};
        store.stageDirection(
            pid, "reverse", project["revision"].toInt(), 2,
            {{"shots", Array{a}}, {"bible", Object{{"edit_plan", edit(Array{clipA, title, clipB})}}}}, {}, 0,
            "后写第一场");
        need(store.directionDraft(pid, "reverse")["patch"]
                     .toObject()["shots"]
                     .toArray()
                     .first()
                     .toObject()["id"] == "B",
             "夹具没有实际反序暂存");
        const auto saved = store.commitDirection(pid, "reverse", 3);
        const auto shots = saved["shots"].toArray();
        need(shots == Array{a, b}, "完整提交没有依真实剪辑引用顺序确定性投影原摄影记录");
        const auto reviewed = DirectionReview::input(saved, {});
        need(reviewed["shot_ids"] == Array{"A", "B"} &&
                 reviewed["shots"].toArray()[1].toObject()["edit_plan_range"].toObject()["start"] == 5 &&
                 reviewed["cut_pairs"].toArray().first().toObject()["from"] == "A",
             "审查相邻关系或题卡后的真实摄影时间错误");
    });
    test("摄影上移下移保留独立记录并同步真实剪辑引用和共同时间", [&] {
        const Object a{{"id", "A"}, {"scene_id", "SC1"}, {"duration", 1.4}, {"custom", "完整原镜A"}};
        const Object b{{"id", "B"}, {"scene_id", "SC1"}, {"duration", .6}, {"custom", "完整原镜B"}};
        const Object c{{"id", "C"}, {"scene_id", "SC1"}, {"duration", .4}, {"custom", "完整原镜C"}};
        Object project{{"shots", Array{a, b, c}}};
        const auto moved = DirectionDesign::moveShotPatch(project, "B", -1);
        need(moved["shots"].toArray() == Array{b, a, c} && !moved.contains("bible"), "旧项目上移丢失原镜或增加剪辑计划");
        project["shots"] = moved["shots"];
        need(DirectionDesign::moveShotPatch(project, "B", 1)["shots"].toArray() == Array{a, b, c} &&
            DirectionDesign::moveShotPatch(project, "B", -1).isEmpty(), "旧项目下移或边界位置错误");
        project["shots"] = Array{a, b, c};
        project["bible"] = Object{{"edit_plan", edit(Array{
            Object{{"id", "ca"}, {"kind", "shot"}, {"scene_id", "SC1"}, {"shot_id", "A"}, {"duration", 1.4}},
            Object{{"id", "title"}, {"kind", "title"}, {"duration", .2}, {"text", "原位题卡"}},
            Object{{"id", "cb"}, {"kind", "shot"}, {"scene_id", "SC1"}, {"shot_id", "B"}, {"duration", .6},
                {"source_binding", Object{{"media_id", "actual-B"}, {"in", 3}, {"out", 3.6}, {"mute", true}}}},
            Object{{"id", "cc"}, {"kind", "shot"}, {"scene_id", "SC1"}, {"shot_id", "C"}, {"duration", .4}}})}};
        const auto changed = DirectionDesign::moveShotPatch(project, "B", -1);
        project["shots"] = changed["shots"]; project["bible"] = changed["bible"];
        const auto plan = project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray();
        const auto ranges = DirectionDesign::shotRanges(project);
        need(DirectionDesign::orderedShots(project) == Array{b, a, c} && plan[1].toObject()["id"] == "title" &&
            plan[0].toObject()["source_binding"].toObject()["media_id"] == "actual-B" &&
            std::abs(ranges["A"].toObject()["start"].toDouble() - .8) < .000001 &&
            std::abs(DirectionDesign::plannedDuration(project) - 2.6) < .000001,
            "新计划箭头被规范顺序覆盖或丢失原绑定、题卡、共同时间");
        const auto restored = DirectionDesign::moveShotPatch(project, "B", 1);
        need(restored["shots"].toArray() == Array{a, b, c} &&
            restored["bible"].toObject()["edit_plan"].toObject()["clips"].toArray()[2].toObject()["shot_id"] == "B",
            "新计划下移没有同步摄影和剪辑顺序");
    });
    test("完成提案缓存按账号隔离且取回时再次验证归属", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("提案账号缓存");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls;
            return completed(request);
        };
        store.setSetting("canvas-session", {{"account_id", "owner-A"}, {"identity_epoch", "epoch-A"}});
        const auto a = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        store.setSetting("canvas-session", {{"account_id", "owner-B"}, {"identity_epoch", "epoch-B"}});
        const auto b = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        const auto repeat = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        const auto direct = engine.planDirection(store, pid, {{"plan_id", b["plan_id"]}});
        const auto repairLookup = engine.planDirection(store, pid, {{"plan_id", b["plan_id"]}, {"repair_notes", "补一行对白"}});
        need(calls == 2 && a["plan_id"] != b["plan_id"] && repeat["plan_id"] == b["plan_id"],
             "跨账号复用提案账单或本账号缓存失效");
        need(repeat["reused"].toBool() && repairLookup["reused"].toBool() &&
                 repairLookup["instruction"].toString().contains("局部修正") && calls == 2,
             "已有提案的局部返修定位触发了独立导演重跑");
        need(direct["status"] == "completed" && direct["plan_id"] == b["plan_id"] &&
                 direct["current_design_matches"].toBool(), "完成提案读取改变了既有恢复语义");
        bool denied = false;
        try {
            engine.planDirection(store, pid, {{"scope", "global"}, {"plan_id", a["plan_id"]}});
        } catch (const Failure &) {
            denied = true;
        }
        need(denied && calls == 2, "按plan_id取回绕过账号校验");
    });
    test("已定位的剧本附件先选取原文，漏选时独立导演零派发", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("附件剧本选取");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        const QString first = "第1集\n甲取杯。\n甲：算了。\n随后结尾题卡。";
        const auto file = directory.path() + "/script.txt";
        writeBytes(file, (first + "\n第2集\n乙走出房间。").toUtf8());
        const auto media = store.ingest(pid, file, {{"kind", "document"}});
        project = store.save(pid, project["revision"].toInt(), {{"facts", Array{Object{{"id", "source-line"},
            {"kind", "source_fact"}, {"text", "甲说出原稿台词"}, {"quote", "甲：算了。"}, {"source_media_id", media["id"]}}}}},
            "绑定附件事实");
        store.setSetting("canvas-session", {{"account_id", "source-owner"}, {"identity_epoch", "source-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        int calls = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls;
            need(request["input"].toObject()["design"].toObject()["source"] == first,
                 "独立导演请求未携带所选原文");
            return completed(request);
        };
        auto job = store.enqueue(pid, "agent", {{"actor", "codex"}, {"text", "设计第1集"}});
        const Object args{{"scope", "global"}, {"target_duration", 10}};
        const auto blocked = engine.callTool(store, pid, "plan_direction", args, job, {});
        need(blocked["status"] == "needs_script_source" && blocked["dispatch_state"] == "not_dispatched" &&
                 blocked["source_document_ids"].toArray() == Array{media["id"]} && calls == 0,
             "附件原稿未选取时产生了独立导演请求");
        engine.callTool(store, pid, "select_script_source", {{"media_id", media["id"]}, {"revision", project["revision"]},
            {"start_marker", "第1集"}, {"end_marker", "第2集"}}, job, {});
        const auto completedPlan = engine.callTool(store, pid, "plan_direction", args, job, {});
        need(completedPlan["status"] == "completed" && calls == 1, "选取原稿后的设计未正常完成");
    });
    test("独立导演后台回执待核对时父任务暂停，恢复仅读取原子任务", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        const auto pid = store.create("独立导演原任务恢复", "甲取杯。")["id"].toString();
        store.setSetting("canvas-session", {{"account_id", "pause-owner"}, {"identity_epoch", "pause-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        int mainCalls = 0, designPosts = 0, designGets = 0;
        bool ready = false;
        QString original;
        engine.protectedTransport_ = [&](const Object &request) -> Object {
            if (request["role"] == "direction_design") {
                if (!request.contains("_http_method")) {
                    ++designPosts;
                    original = request["request_id"].toString();
                } else {
                    ++designGets;
                    need(request["_http_method"] == "GET" && request["request_id"] == original,
                         "恢复原设计时更换了请求或重新派发");
                }
                if (!ready) throw ServiceFailure("fixture heartbeat stale", 503, true,
                    {{"code", "DIRECTOR_BACKGROUND_HEARTBEAT_STALE"}});
                return completed(request);
            }
            ++mainCalls;
            Object reply{{"status", "completed"}, {"run_id", request["run_id"]}, {"seq", request["seq"]}};
            if (request["seq"] == 0) {
                reply["content"] = "";
                reply["finish_reason"] = "tool_calls";
                reply["tool_calls"] = Array{Object{{"id", "fixture-design-pause"}, {"function", Object{
                    {"name", "plan_direction"}, {"arguments", R"({"scope":"global","complete":false,"target_duration":10})"}}}}};
            } else {
                reply["content"] = "已读回独立设计。";
                reply["finish_reason"] = "stop";
                reply["tool_calls"] = Array{};
            }
            return reply;
        };
        auto job = store.enqueue(pid, "agent", {{"actor", "user"}, {"text", "设计这一场"}});
        bool waiting = false;
        try { engine.runProtectedAgent(store, job, {}, [](const QString &) {}); }
        catch (const ServiceFailure &error) {
            waiting = error.uncertain && error.diagnostic["code"] == "DIRECTION_ORIGINAL_RESULT_PENDING";
        }
        const auto saved = store.job(job["id"].toString());
        need(waiting && mainCalls == 1 && designPosts == 1 &&
            saved["protected_pending_request"].toObject()["seq"] == 0 &&
            saved["protected_native_receipts"].toObject()["results"].toObject().isEmpty(),
            "未核对的独立回执推动了主导演新回合或破坏了原工具断点");
        ready = true;
        job = saved;
        const auto result = engine.runProtectedAgent(store, job, {}, [](const QString &) {});
        need(mainCalls == 2 && designPosts == 1 && designGets == 1 && result["summary"] == "已读回独立设计。",
             "待核对的原设计未按同一个请求恢复完成");
    });
    test("终态未核验提案读取保留原回执且不重发或干扰其他提案", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("终态提案读取", "甲取杯。随后结尾题卡。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        store.setSetting("canvas-session", {{"account_id", "terminal-owner"}, {"identity_epoch", "terminal-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        int requests = 0;
        engine.protectedTransport_ = [&](const Object &request) {
            ++requests;
            auto response = completed(request);
            response["content"] = "fixture invalid design JSON";
            response["billing"] = Object{{"ledger_ref", "fixture-unverified-ledger"},
                                           {"actual_charge_micros", QJsonValue::Null}, {"currency", "CNY"}};
            return response;
        };
        const auto original = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        const auto planId = original["plan_id"].toString();
        const auto planKey = "direction-design-plan-" + planId;
        const auto activeKey = "active-direction-design-" + pid;
        const auto saved = store.setting(planKey);
        need(requests == 1 && original["status"] == "unverified" && original["phase"] == "complete" &&
                 !original["production_ready"].toBool() && !original["error"].toString().isEmpty() &&
                 !original["service_usage"].toArray().isEmpty() && json(original["service_usage"]).contains("fixture-unverified-ledger") &&
                 saved["status"] == "unverified" && store.setting(activeKey).isEmpty(), "未建立真实终态未核验回执夹具");
        const auto projectBefore = store.get(pid);
        const auto networkBefore = Access::testNetworkAudit();
        auto verifyRead = [&] {
            const auto result = engine.planDirection(store, pid, {{"plan_id", planId}, {"repair_notes", "读取原回执"}});
            for (auto entry = original.begin(); entry != original.end(); ++entry)
                need(result[entry.key()] == entry.value(), "原终态回执字段被改写");
            need(result["terminal"].toBool() && result["recovery_instruction"].toString().contains("省略plan_id") &&
                     result["recovery_instruction"].toString().contains("repair_notes") && requests == 1 &&
                     Access::testNetworkAudit() == networkBefore && store.setting(planKey) == saved && store.get(pid) == projectBefore,
                 "终态读取重发服务、覆写原状态账单或改变了项目");
        };
        verifyRead();
        need(store.setting(activeKey).isEmpty(), "终态读取重新激活了原提案");
        const auto duplicate = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        need(requests == 1 && duplicate["plan_id"] == planId && duplicate["status"] == "unverified" &&
            duplicate["reused"] == true && store.get(pid) == projectBefore,
            "相同冻结输入的已计量终态重复派发或污染项目");
        const Object unrelated{{"plan_id", "fixture-other-plan"}, {"status", "pending"}, {"retained", true}};
        store.setSetting(activeKey, unrelated);
        verifyRead();
        need(store.setting(activeKey) == unrelated, "读取历史终态干扰了其他活动提案");
        store.setSetting("canvas-session", {{"account_id", "other-owner"}});
        bool denied = false;
        try { engine.planDirection(store, pid, {{"plan_id", planId}}); } catch (const Failure &) { denied = true; }
        need(denied && requests == 1 && store.setting(planKey) == saved, "终态读取绕过账号校验");
        store.setSetting("canvas-session", {{"account_id", "terminal-owner"}, {"identity_epoch", "terminal-epoch"}});
        const auto otherPid = store.create("另一个隔离项目")["id"].toString();
        denied = false;
        try { engine.planDirection(store, otherPid, {{"plan_id", planId}}); } catch (const Failure &) { denied = true; }
        need(denied && requests == 1 && store.setting(planKey) == saved && store.setting(activeKey) == unrelated,
             "终态读取绕过项目校验或改变了其他原请求");
    });
    test("局部讨论不强迫摄影字段并保留提案引用校验", [&] {
        Object input{{"current_project", Object{{"id", "discussion"}}},
                     {"scope", Object{{"kind", "global"}, {"complete", false}}},
                     {"design", Object{{"assets", Array{}}}}};
        Object result{{"schema", "direction-design-result/1"},
                      {"scope", input["scope"]},
                      {"proposal", Object{{"analysis", Object{{"conception", "局部观看方向"}}}}},
                      {"unresolved", Array{}},
                      {"binding", Object{{"project_id", "discussion"},
                                         {"design_basis", digest(input["design"])},
                                         {"input_basis", digest(input)}}}};
        need(DirectionDesign::proposal(input, result)["analysis"].isObject(), "局部讨论被机械完整性误杀");
        result["binding"] = Object{};
        bool denied = false;
        try {
            DirectionDesign::proposal(input, result);
        } catch (const Failure &) {
            denied = true;
        }
        need(denied, "提案没有绑定实际输入");
    });
    test("独立设计断线恢复原输入且变更后的旧提案不能暂存", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("原提案恢复", "甲取杯。随后结尾题卡。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {},
                                         {{"actor", "user_interface"}});
        store.setSetting("canvas-session",
                         {{"account_id", "original-owner"}, {"identity_epoch", "original-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        bool disconnected = true;
        int posts = 0, gets = 0;
        Object frozen;
        engine.protectedTransport_ = [&](const Object &request) -> Object {
            if (request["_http_method"] != "GET") {
                ++posts;
                frozen = request;
            } else {
                ++gets;
                auto original = request;
                original.remove("_http_method");
                original.remove("_http_path");
                need(original == frozen, "恢复改变了冻结设计输入");
            }
            if (disconnected)
                throw ServiceFailure("fixture network unavailable", 0, true);
            return completed(request);
        };
        const auto pending = engine.planDirection(store, pid, {{"scope", "global"}, {"target_duration", 10}});
        need(pending["phase"] == "running" && posts == 1 && gets == 3, "网络不确定时重派了新设计任务");
        const auto conflict = engine.planDirection(store, pid, {{"scope", "scene"}, {"scene_id", "s1"}});
        need(conflict["status"] == "scope_conflict" && conflict["plan_id"] == pending["plan_id"] &&
            conflict["scope"].toObject()["kind"] == "global" && posts == 1 && gets == 3,
            "待核全局任务被误当成逐场请求或引发重复派发");
        auto unknown = store.setting("active-direction-design-" + pid);
        unknown["status"] = "unknown";
        store.setSetting("active-direction-design-" + pid, unknown);
        store.setSetting("direction-design-plan-" + pending["plan_id"].toString(), unknown);
        disconnected = false;
        const auto result =
            engine.planDirection(store, pid, {{"scope", "global"}, {"plan_id", pending["plan_id"]}});
        need(result["status"] == "completed" && posts == 1 && gets == 4 &&
                 result["plan_id"] == pending["plan_id"],
             "原提案没有沿同key查询恢复");
        project =
            store.save(pid, project["revision"].toInt(), {{"source", "用户改为甲放下杯子。"}}, "原稿修订");
        bool denied = false;
        try {
            DirectionDesign::stagePatch(store, pid, result["plan_id"].toString(), {});
        } catch (const Failure &) {
            denied = true;
        }
        need(denied && posts == 1, "旧依据提案覆写了修订稿或自动重派");
    });
    test("免费真实坏镜头保存诊断与无损规范化可沿原项目修复", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("真实导演字段契约", "甲举杯。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        store.setStoryboardImagesPaused(true, "离线文字分镜夹具");
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        Object job{{"payload", Object{{"actor", "codex"}}}};
        const auto networkBefore = Access::testNetworkAudit();
        const QJsonValue reviewsBefore = project.value("reviews");
        for (const auto &value : engine.toolDefinitions()["tools"].toArray()) {
            const auto tool = value.toObject()["function"].toObject();
            if (tool["name"] != "save_direction" && tool["name"] != "stage_direction") continue;
            const auto properties = tool["parameters"].toObject()["properties"].toObject()["patch"].toObject()["properties"].toObject()["shots"].toObject()["items"].toObject()["properties"].toObject();
            need(properties["intent"].toObject()["type"] == "string" && properties["asset_ids"].toObject()["type"] == "array" &&
                properties["continuity"].toObject()["oneOf"].toArray().size() == 2,
                "保存与暂存仍未向模型公布原生字段类型");
        }
        const Object shot{{"id", "S1"}, {"scene_id", "SC1"}, {"duration", 4},
            {"action", "甲举杯"}, {"camera", "固定中景"}, {"geometry_prompt", "入点杯仍在桌面"},
            {"sound", "室内声"}, {"continuity", Object{{"entry", "杯在桌面"}, {"exit", "杯在右手"}}},
            {"reference_asset_ids", Array{}}, {"direction", "这不是已整理的实际Wan请求"}};
        auto saved = engine.callTool(store, pid, "save_direction", {{"revision", project["revision"]},
            {"patch", Object{{"scenes", Array{Object{{"id", "SC1"}}}}, {"shots", Array{shot}}}}, {"note", "保存未完成设计"}}, job);
        const auto normalized = store.get(pid)["shots"].toArray().first().toObject();
        need(saved["saved"].toBool() && !saved["production_ready"].toBool() && !saved["structure_ready"].toBool() &&
            saved["native_contract_issues"].toArray().size() == 1 &&
            saved["native_contract_issues"].toArray().first().toObject()["fields"].toArray() == Array{"intent"} &&
            saved["next_actions"].toArray().first().toObject()["tool"] == "save_direction",
            "未完成保存没有返回精确缺项、后续修复或冒充生产就绪");
        need(normalized["asset_ids"].isArray() && normalized["asset_ids"].toArray().isEmpty() &&
            normalized["continuity"] == "入点 · 杯在桌面\n出点 · 杯在右手" &&
            normalized["reference_asset_ids"] == shot["reference_asset_ids"] && normalized["direction"] == shot["direction"] &&
            !normalized.contains("wan_prompt"), "等义字段丢失语义或direction被偷偷提升成实际正文");
        const auto draft = engine.callTool(store, pid, "stage_direction", {{"revision", saved["revision"]},
            {"draft_id", "partial"}, {"draft_revision", 0}, {"patch", Object{{"shots", Array{Object{{"id", "S1"}, {"title", "保留草稿"}}}}}}}, job);
        const auto committed = engine.callTool(store, pid, "commit_direction", {{"draft_id", "partial"}, {"draft_revision", draft["draft_revision"]}}, job);
        need(draft["saved"].toBool() && draft["persistence_scope"] == "draft" && !draft["production_ready"].toBool() &&
            committed["saved"].toBool() && !committed["production_ready"].toBool() && !committed["native_contract_issues"].toArray().isEmpty(),
            "部分草稿被禁止保存或commit冒充生产就绪");
        saved = engine.callTool(store, pid, "save_direction", {{"revision", store.get(pid)["revision"]}, {"merge_arrays", true},
            {"patch", Object{{"shots", Array{Object{{"id", "S1"}, {"intent", "观看举杯动作"}}}}}}, {"note", "修复原镜而非重建"}}, job);
        auto plan = store.compile(pid, "S1");
        need(saved["native_contract_issues"].toArray().isEmpty() && !saved["production_ready"].toBool() &&
            plan["status"] == "draft" && !plan["input_ready"].toBool() && !plan["missing"].toArray().isEmpty() &&
            plan["next_actions"].toArray().first().toObject()["tool"] == "save_video_prompt",
            "原生字段修好但实际Wan正文为空仍被称为prepared");
#if FBWX_DEVELOPER_BUILD
        int offset = 0;
        for (;;) {
            const auto page = engine.callTool(store, pid, "read_director_rules", {{"stage", "P1"}, {"offset", offset}}, job);
            if (!page["next_offset"].isDouble()) break;
            offset = page["next_offset"].toInt();
        }
        const QJsonValue basis = plan.value("basis");
        const auto promptSaved = engine.callTool(store, pid, "save_wan3_prompt", {{"target_id", "S1"},
            {"prompt", "【核心任务】\n按已确认设计生成举杯镜头。\n【情节概要】\n甲从桌面举杯，结束时杯在右手。"}}, job);
        plan = store.compile(pid, "S1");
        need(promptSaved["prompt_saved"].toBool() && plan["status"] == "prepared" && plan["input_ready"].toBool() &&
            plan["missing"].toArray().isEmpty() && plan["basis"] == basis &&
            plan["direction_review"].toObject()["status"] != "passed",
            "缺正文的plan不能用于合法保存正文，或合法整理未就绪，或跳过独立审查");
#endif
        need(store.get(pid)["reviews"] == reviewsBefore && store.jobs(pid).isEmpty() && Access::testNetworkAudit() == networkBefore,
            "免费修复调用了网络、创建制作任务或伪造审查");
    });
    test("接续对象未知信息不丢弃且正确canonical引用优先", [&] {
        auto project = Store::freshProject("无损契约");
        const Object shot{{"id", "S1"}, {"asset_ids", Array{}}, {"reference_asset_ids", Array{"missing-alias"}},
            {"continuity", Object{{"entry", "杯在桌面"}, {"exit", "杯在右手"}, {"constraint", "杯口朝上"}}}};
        auto result = DirectionContract::normalizePatch(project, {{"shots", Array{shot}}})["shots"].toArray().first().toObject();
        need(result == shot, "接续未知字段丢失或已有正确canonical被参考别名覆盖");
        project["shots"] = Array{result};
        need(DirectionContract::issues(project).first().toObject()["fields"].toArray().contains("continuity"), "不可无损转换的接续未诊断");
        result = DirectionContract::mergeShot(result, {{"reference_asset_ids", Array{"other-alias"}}});
        need(result["asset_ids"].toArray().isEmpty(), "局部参考别名覆盖明确canonical");
        project["assets"] = Array{Object{{"id", "A"}}};
        const Object alias{{"id", "S2"}, {"reference_asset_ids", Array{"A"}}};
        result = DirectionContract::normalizePatch(project, {{"shots", Array{alias}}})["shots"].toArray().first().toObject();
        need(result["asset_ids"].toArray() == Array{"A"} && result["reference_asset_ids"] == alias["reference_asset_ids"],
            "真实非空参考id未转为原生引用或丢失来源字段");
        need(!result.contains("continuity"), "探测不存在的接续对象插入了null并阻断旧分量归一化");
        const Object legacy{{"id", "S3"}, {"continuity_in", "入点原状态"}, {"continuity_out", "出点新状态"}};
        result = DirectionContract::normalizePatch(project, {{"shots", Array{legacy}}})["shots"].toArray().first().toObject();
        need(result["continuity"] == "入点 · 入点原状态\n出点 · 出点新状态", "对象别名探测遮蔽了旧分量接续");
        const Object textShot{{"id", "S4"}, {"intent", "观看人物"}, {"action", "人物举杯"}, {"camera", "固定中景"},
            {"sound", "室内声"}, {"continuity", "杯移到右手"}, {"asset_ids", Array{}}};
        project["shots"] = Array{textShot};
        need(DirectionContract::issues(project, "video_prompt_only").isEmpty() && !DirectionContract::issues(project).isEmpty(),
            "文字视频编译被几何首帧字段阻塞，或静态设计范围缺项被静默隐藏");
    });
    test("免费暂存回执汇总23秒缺场次与错误剪辑结构且保留部分草稿", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("18秒暂存诊断", "甲走来，乙随后反应。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        auto job = store.enqueue(pid, "agent", {{"text", "只测试免费暂存诊断"}, {"actor", "codex"}});
        const auto networkBefore = Access::testNetworkAudit();
        Array shots;
        const QList<double> durations{3.2, 4.8, 3.6, 5.6, 5.8};
        for (int index = 0; index < durations.size(); ++index)
            shots.append(Object{{"id", "S" + QString::number(index + 1)}, {"scene", "SC1"}, {"duration", durations[index]},
                {"intent", "观察人物目标"}, {"action", "人物按原稿行动"}, {"camera", "固定中景"},
                {"sound", "现场对白"}, {"continuity", "保持持物状态"}, {"custom", "keep"}});
        const auto staged = engine.callTool(store, pid, "stage_direction",
            {{"revision", project["revision"]}, {"draft_id", "diagnostic-18s"}, {"draft_revision", 0},
             {"expected_duration", 18}, {"expected_counts", Object{{"scenes", 1}, {"shots", 5}}},
             {"patch", Object{{"scenes", Array{Object{{"id", "SC1"}, {"duration", 18}}}}, {"shots", shots},
                {"bible", Object{{"edit_plan", edit(Array{Object{{"id", "scene-SC1"}, {"kind", "scene"}, {"scene_id", "SC1"}, {"duration", 18}}})}}}}}}, job);
        need(staged["status"] == "draft" && staged["shot_total_duration"] == 23 && staged["edit_plan_duration"] == 0 &&
             staged["scene_placeholder_count"] == 1 && staged["scene_placeholder_duration"] == 18 && !staged["structure_ready"].toBool(),
             "免费暂存没有报告真实23秒镜表或未展开占位");
        need(staged["native_contract_issues"].toArray().size() == 5 &&
             json(staged["native_contract_issues"]).contains("geometry_prompt") && json(staged["native_contract_issues"]).contains("asset_ids") &&
             QString::fromUtf8(json(staged["production_issues"])).contains("S1") && !staged["contract"].toObject()["quote"].toString().isEmpty(),
             "暂存没有一次汇总场次和原生字段缺项或连续quote契约");
        Array clips;
        for (const auto &shot : shots) clips.append(Object{{"shot_id", shot.toObject()["id"]}, {"duration", shot.toObject()["duration"]}});
        const auto malformed = engine.callTool(store, pid, "stage_direction",
            {{"revision", project["revision"]}, {"draft_id", "diagnostic-18s"}, {"draft_revision", 1},
             {"patch", Object{{"bible", Object{{"edit_plan", Object{{"clips", clips}, {"total_duration", 18}}}}}}}}, job);
        const auto errors = QString::fromUtf8(json(malformed["production_issues"]));
        need(malformed["shot_total_duration"] == 23 && malformed["edit_plan_duration"] == 23 &&
             errors.contains("schema") && errors.contains("kind") && errors.contains("唯一id") &&
             errors.contains("S1") && errors.contains("23") && errors.contains("18"),
             "错误剪辑结构未在免费暂存时同时报告实际时长、schema、kind、id和场次问题");
        const auto readback = engine.callTool(store, pid, "read_direction_draft",
            {{"draft_id", "diagnostic-18s"}, {"field", "shots"}, {"offset", 0}, {"limit", 3}}, job);
        need(readback["production_issues"] == malformed["production_issues"] &&
             readback["native_contract_issues"] == malformed["native_contract_issues"] && readback["shots"].toArray().size() == 3 &&
             store.get(pid) == project && Access::testNetworkAudit() == networkBefore &&
             store.directionDraft(pid, "diagnostic-18s")["patch"].toObject()["shots"].toArray().first().toObject()["custom"] == "keep",
             "分页裁剪了整体诊断、改写部分草稿或触发网络");
    });
    test("独立提案预算回执透传未派发状态并停止委托批次后续操作", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto project = store.create("未派发预算回归", "甲取杯。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        store.setSetting("canvas-session", {{"account_id", "budget-owner"}, {"identity_epoch", "budget-epoch"}});
        Engine engine(store.root(), directory.path() + "/isolated-app", skillRoot);
        engine.timer_.stop();
        int requests = 0;
        int billingCase = 0;
        engine.protectedTransport_ = [&](const Object &request) -> Object {
            ++requests;
            Object diagnostic{{"code", "API_BUDGET_EXCEEDED"}, {"error_status", 402}, {"billing", QJsonValue::Null}, {"usage", Object{}},
                {"request_id", request["request_id"]}, {"run_id", request["run_id"]}, {"seq", request["seq"]}};
            if (billingCase == 1) diagnostic.remove("billing");
            if (billingCase == 2) diagnostic["billing"] = Object{{"state", "uncertain"}};
            throw ServiceFailure("项目预算不足以预留本轮请求", 402, false, diagnostic);
        };
        auto job = store.enqueue(pid, "agent", {{"text", "读取预算错误"}, {"actor", "codex"}});
        const auto refused = engine.callTool(store, pid, "plan_direction", {{"scope", "global"}, {"target_duration", 10}}, job);
        need(refused["status"] == "unverified" && refused["code"] == "API_BUDGET_EXCEEDED" &&
             refused["error_status"] == 402 && refused["dispatch_state"] == "not_dispatched" &&
             refused["production_ready"] == false && !refused["recovery_instruction"].toString().isEmpty(),
             "预算拒绝没有透传真实未核验和未派发信息");
        billingCase = 1;
        const auto missingBilling = engine.callTool(store, pid, "plan_direction",
            {{"scope", "global"}, {"target_duration", 10}, {"repair_notes", "missing-billing fixture"}}, job);
        need(missingBilling["code"] == "API_BUDGET_EXCEEDED" && missingBilling["dispatch_state"] == "not_dispatched",
             "缺少billing字段的明确未派发预算拒绝未透传");
        billingCase = 2;
        const auto retainedBilling = engine.callTool(store, pid, "plan_direction",
            {{"scope", "global"}, {"target_duration", 10}, {"repair_notes", "retained-billing fixture"}}, job);
        need(retainedBilling["status"] == "unverified" && !retainedBilling.contains("dispatch_state"),
             "已有计费状态被标成明确未派发");
        const auto definitions = engine.directorTools();
        need(!json(definitions).contains("manual_enqueue_canvas"), "委托操作者手动入口暴露给了模型");
        if (!Access::developmentBuild()) {
            bool denied = false;
            try {
                engine.executeDirectorActions({{"schema", "fbwx-director-actions/1"}, {"project_id", pid},
                    {"expected_revision", project["revision"]},
                    {"actions", Array{Object{{"tool", "manual_enqueue_canvas_generation"}, {"args", Object{{"node_id", "missing"}}}}}}});
            } catch (const Failure &failure) {
                denied = QString::fromUtf8(failure.what()).contains("本机私有执行器未启用");
            }
            need(denied && requests == 3 && store.get(pid) == project,
                 "普通版未保持委托操作者入口权限边界");
            return;
        }
        const auto batch = engine.executeDirectorActions({{"schema", "fbwx-director-actions/1"}, {"project_id", pid},
            {"expected_revision", project["revision"]}, {"text", "委托批次预算回归"},
            {"actions", Array{Object{{"tool", "plan_direction"}, {"args", Object{{"plan_id", refused["plan_id"]}}}},
                Object{{"tool", "save_direction"}, {"args", Object{{"revision", project["revision"]}, {"note", "不得执行的后续项"},
                    {"patch", Object{{"analysis", Object{{"theme", "should-not-run"}}}}}}}}}}});
        const auto summary = batch["actions"].toArray().first().toObject();
        need(batch["status"] == "failed" && summary["status"] == "unverified" && summary["plan_status"] == "unverified" &&
             summary["production_ready"] == false && summary["code"] == "API_BUDGET_EXCEEDED" &&
             !summary["error"].toString().isEmpty() && store.get(pid) == project && requests == 3,
             "未核验提案被摘要成成功、重复请求或继续修改项目");
        for (const auto &name : {"manual_enqueue_canvas_generation", "manual_enqueue_canvas_batch"}) {
            const auto manual = engine.executeDirectorActions({{"schema", "fbwx-director-actions/1"}, {"project_id", pid},
                {"expected_revision", project["revision"]}, {"text", "手动入口保留参数校验"},
                {"actions", Array{Object{{"tool", name}, {"args", Object{{"node_id", "missing"}, {"node_ids", "invalid"}}}}}}});
            need(manual["status"] == "failed" && requests == 3 && store.get(pid) == project,
                 "手动映射绕过节点校验或触发模型请求");
        }
    });
    return checks;
}
