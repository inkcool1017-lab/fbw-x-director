#include "image-inspection.h"
#include "engine.h"
#include "model-selection.h"
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object side(const QString &screen, const QString &anatomical, const QString &orientation,
            const QString &chain) {
    return {{"subject", "figure_1"}, {"part", "hand"}, {"screen_position", screen},
        {"anatomical_side", anatomical}, {"torso_orientation", orientation}, {"limb_chain", chain}};
}
Array frontalSides() {
    return {side("screen_left", "right", "front",
                 "躯干画左肩连接画左肘，前臂连续到石面上的腕和手"),
        side("screen_right", "left", "front",
             "躯干画右肩连接画右肘，前臂连续到低处持物的腕和手")};
}
Object facts(const Array &sides) {
    return {{"people", Array{"合成单人几何示意"}}, {"poses", Array{"画左手接触石面，画右手低处持物"}},
        {"props", Array{"低石台和单件道具"}}, {"camera", Array{"固定中景"}},
        {"occlusions", Array{"躯干和双臂关节连线可见"}}, {"uncertainties", Array{}}, {"side_observations", sides}};
}
QString checked(const QString &criteria, const Array &sides,
                const std::function<void(Object &)> &change = {}) {
    const auto shape = QJsonDocument::fromJson(criteria.section("输出对象结构\n", 1).toUtf8()).object().value("checks").toObject();
    need(shape.size() > 8, "冻结要求缺少逐句模板");
    Object checks;
    for (const auto &key : shape.keys()) {
        need(shape.value(key).toObject().value("expected").isString(), "审查模板expected被null覆盖");
        checks[key] = Object{{"status", "passed"}, {"observed", "合成图的当前支撑与持物可见"},
            {"expected", "当前入点图中的设计关系"}, {"evidence", "合成图躯干与关节路径"}, {"repair", ""}};
    }
    auto body = checks.value("body_side").toObject(); body["side_observations"] = sides; checks["body_side"] = body;
    if (change) change(checks);
    return QString::fromUtf8(json(Object{{"checks", checks}}));
}
Object recoveryFixture(Store &store, const QString &directory) {
    auto project = store.create("图审原任务恢复隔离夹具");
    project = ModelSelection::choose(store, project.value("id").toString(), project.value("revision").toInt(), "wan3", {}, {{"actor", "user_interface"}});
    const auto pid = project.value("id").toString();
    QImage pixels(64, 64, QImage::Format_RGB32); pixels.fill(Qt::red);
    const auto file = directory + "/recovery.png"; need(pixels.save(file), "恢复合成图保存失败");
    const auto medium = store.ingest(pid, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
    const Object shot{{"id", "S1"}, {"duration", 3}, {"asset_ids", Array{}}, {"title", "当前入点"},
        {"intent", "当前几何侧别"}, {"camera", "中景"}, {"action", "之后起身"},
        {"geometry_prompt", "入点冻结。左手与右手的关节归属可追溯"}, {"sound", "环境"}, {"continuity", "当前支撑"}, {"storyboard", medium.value("id")}};
    project = store.save(pid, project.value("revision").toInt(), {{"shots", Array{shot}}}, "恢复夹具入档");
    return {{"project", project}, {"media", medium}};
}
}

Array imageInspectionTests(const QString &appRoot, const QString &skillRoot) {
    Array results;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); results.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { results.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    // All images and observations in this file are synthetic protocol fixtures.
    // No production image, source script or provider credential is read.
    auto inspect = [&](const Array &blindSides, const Array &verifiedSides,
                       const std::function<void(Object &)> &change = {},
                       const QString &geometry = "入点冻结。双手位置可见，左手与右手的关节归属可追溯",
                       bool immediate = false) {
        QTemporaryDir directory;
        Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "image-scope-fixture"}, {"account_id", "image-scope-owner"}});
        auto project = store.create("冻结图侧别协议隔离样例");
        project = ModelSelection::choose(store, project.value("id").toString(), project.value("revision").toInt(),
            "wan3", {}, {{"actor", "user_interface"}});
        const auto pid = project.value("id").toString();
        QImage pixels(64, 64, QImage::Format_RGB32); pixels.fill(Qt::red);
        const auto path = directory.path() + "/synthetic.png"; need(pixels.save(path), "合成图保存失败");
        const auto medium = store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
        Object shot{{"id", "S1"}, {"duration", 3}, {"title", "冻结入点"}, {"asset_ids", Array{}},
            {"intent", "核对当前支撑"}, {"camera", "中景，后段小幅随动"}, {"action", "之后松手起跑"},
            {"geometry_prompt", geometry}, {"sound", "环境声"}, {"continuity", "当前持物"}, {"storyboard", medium.value("id")}};
        project = store.save(pid, project.value("revision").toInt(), {{"shots", Array{shot}}}, "合成镜头入档");
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
        int calls = 0;
        auto observe = [&](const Array &content) {
            ++calls;
            const auto criteria = content.first().toObject().value("text").toString();
            need(criteria.contains("腰挂刀鞘或水壶不等于手持") && criteria.contains("背景无杂物只核背景"), "通用来源语义范围缺失");
            const auto data = content.at(1).toObject().value("image_url").toObject().value("url").toString();
            const auto image = QImage::fromData(QByteArray::fromBase64(data.section(',', 1).toLatin1()));
            need(!image.isNull() && image.pixelColor(20, 20).red() > 200, "实际合成像素未送入图审");
            if (criteria.contains("独立观察阶段")) {
                need(!criteria.contains("之后松手起跑") && !criteria.contains(geometry), "盲读阶段泄入设计答案");
                need(criteria.contains("跨身动作按肢体连续路径判断"), "盲读缺少跨身肢体归属说明");
                return QString::fromUtf8(json(Object{{"visible_facts", facts(blindSides)}}));
            }
            need(criteria.contains("不得仅凭未发生或不适用而提出 repair") && criteria.contains("不得移入 note 隐藏"), "冻结帧范围约束缺失");
            return checked(criteria, verifiedSides, change);
        };
#if FBWX_DEVELOPER_BUILD
        engine.visionTransport_ = [&](const Object &request) {
            const auto text = observe(request.value("messages").toArray().last().toObject().value("content").toArray());
            return json(Object{{"choices", Array{Object{{"finish_reason", "stop"}, {"message", Object{{"content", text}}}}}}});
        };
#else
        engine.protectedTransport_ = [&](const Object &request) {
            need(request.value("role") == "storyboard_review", "分镜送入错误角色");
            return Object{{"status", "completed"}, {"run_id", request.value("run_id")}, {"seq", request.value("seq")},
                {"content", observe(request.value("input").toObject().value("content").toArray())},
                {"tool_calls", Array{}}, {"finish_reason", "stop"}, {"continue_required", false}};
        };
#endif
        Object result;
        if (immediate) {
            auto parent = store.enqueue(pid, "agent", {{"text", "只检查当前合成分镜"}});
            result = engine.callTool(store, pid, "inspect_image", {{"shot_id", "S1"}, {"media_id", medium.value("id")}}, parent);
        } else {
            const auto queued = engine.enqueueStoryboardReview(store, pid, "S1", medium.value("id").toString());
            engine.execute(queued.value("id").toString(), std::make_shared<std::atomic_bool>(false));
            const auto completed = store.job(queued.value("id").toString());
            need(completed.value("status") == "succeeded", "正常排队审查任务未完成");
            result = completed.value("result").toObject();
        }
        need(calls == 2, "正常图审入口未完成两阶段");
        need(result.value("audit_protocol").toInt() == 4, "新审查未绑定协议版本");
        need(result.value("frozen_requirements").toObject().size() == 2, "普通维度被插成null冻结要求");
        for (const auto &key : {"framing", "body_side", "camera"})
            need(result.value("checks").toObject().value(key).toObject().value("expected").isString(), "普通维度expected丢失");
        need(store.media(pid).size() == 1, "审查修改或新增了素材");
        return result;
    };

    test("冻结图拒绝将屏幕左右直接当解剖侧的两阶段盲断", [&] {
        auto sides = frontalSides(); auto left = sides.first().toObject();
        left["anatomical_side"] = "left"; left["limb_chain"] = "画面左所以左手"; sides[0] = left;
        const auto result = inspect(sides, sides, {}, "入点冻结。左手扶石，右手低持道具");
        need(result.value("status") == "unverified" && result.value("checks").toObject().value("body_side").toObject().value("recorded_status") == "passed",
             "无连续关节证据的侧别仍通过");
    });
    test("冻结图可追溯侧别支持真实不符且保留其他裁切失败", [&] {
        const auto result = inspect(frontalSides(), frontalSides(), [](Object &checks) {
            auto body = checks.value("body_side").toObject(); body["status"] = "failed";
            body["observed"] = "画左扶石的手连到解剖右臂，画右持物的手连到解剖左臂";
            body["repair"] = "按当前设计修正扶石与持物的手别"; checks["body_side"] = body;
            auto clipping = checks.value("occlusion").toObject(); clipping["status"] = "failed";
            clipping["repair"] = "完整展示当前支撑手"; checks["occlusion"] = clipping;
        }, "入点冻结。左手扶石，右手低持道具");
        need(result.value("status") == "failed" && result.value("checks").toObject().value("body_side").toObject().value("status") == "failed" &&
            result.value("checks").toObject().value("occlusion").toObject().value("status") == "failed", "真实失败被清除或改为note");
    });
    test("背视和跨身动作沿真实关节链判断而不套正背面翻转", [&] {
        Array back{side("screen_left", "left", "back", "背侧画左肩连接画左肘直至腕和手"),
            side("screen_right", "right", "back", "背侧画右肩连接画右肘直至腕和手")};
        need(inspect(back, back).value("status") == "passed", "可追溯背视侧别被固定映射误杀");
        Array crossed{side("screen_left", "left", "front", "画右肩连到横跨躯干的肘，再连至画左腕和手"),
            side("screen_right", "right", "front", "画左肩连到横跨躯干的肘，再连至画右腕和手")};
        need(inspect(crossed, crossed).value("status") == "passed", "可追溯跨身动作被正面翻转误杀");
    });
    test("头身归属或肢体链不确定时侧别保留待核", [&] {
        auto uncertain = frontalSides(); auto left = uncertain.first().toObject();
        left["anatomical_side"] = "uncertain"; left["torso_orientation"] = "uncertain"; uncertain[0] = left;
        need(inspect(uncertain, frontalSides()).value("status") == "unverified", "盲读未知被核证推成已知");
        left["anatomical_side"] = "right"; uncertain[0] = left;
        need(inspect(uncertain, uncertain).value("status") == "unverified", "躯干朝向未知仍推断解剖侧");
        need(inspect(frontalSides(), {}).value("status") == "unverified", "缺侧别记录仍通过");
    });
    test("两阶段同一可见肢体的解剖侧冲突保留原观测并待核", [&] {
        auto changed = frontalSides(); auto left = changed.first().toObject(); left["anatomical_side"] = "left"; changed[0] = left;
        const auto result = inspect(frontalSides(), changed);
        need(result.value("status") == "unverified" && result.value("visible_facts").toObject().value("side_observations") == frontalSides(), "冲突观测被重写或被通过");
    });
    test("冻结图后续运动与材质身份待核说明不构成当前帧返修", [&] {
        const auto result = inspect(frontalSides(), frontalSides(), [](Object &checks) {
            for (const auto &key : {"camera", "entry_phase", "state_scope"}) {
                auto item = checks.value(key).toObject(); item["note"] = "后续随动与松手起跑、写实材质待对应成片核验"; checks[key] = item;
            }
        });
        need(result.value("status") == "passed" && result.value("checks").toObject().value("camera").toObject().value("note").isString(), "独立后段说明误降当前帧结论");
    });
    test("冻结图旧通过兼返修仍待核且实际出口缺失仍失败", [&] {
        const auto inconsistent = inspect(frontalSides(), frontalSides(), [](Object &checks) {
            auto item = checks.value("camera").toObject(); item["repair"] = "后续随动尚未见"; checks["camera"] = item;
        });
        need(inconsistent.value("status") == "unverified", "旧通过加repair被自动清空后提升通过");
        const auto missingExit = inspect(frontalSides(), frontalSides(), [](Object &checks) {
            auto item = checks.value("framing").toObject(); item["status"] = "failed"; item["repair"] = "展示当前要求的可辨出口";
            item["note"] = "后续运动待实片核验"; checks["framing"] = item;
        });
        need(missingExit.value("status") == "failed", "note隐藏了当前真实缺陷");
    });
    test("无解剖侧要求的冻结图保留不适用侧别结论", [&] {
        const auto result = inspect({}, {}, {}, "入点冻结。无人物的几何道具，位置在左");
        need(result.value("status") == "passed", "无人物要求强加肢体记录");
    });
    test("Main正常即时图审入口应用新协议且不依赖排队任务标记", [&] {
        auto bad = frontalSides(); auto left = bad.first().toObject();
        left["anatomical_side"] = "left"; left["limb_chain"] = "画面左就是人物左手"; bad[0] = left;
        need(inspect(bad, bad, {}, "入点冻结。左手扶石，右手低持道具", true).value("status") == "unverified", "Main匿名审查绕过了新侧别门");
        need(inspect(frontalSides(), frontalSides(), {}, "入点冻结。双手位置可见，左手与右手的关节归属可追溯", true).value("status") == "passed", "Main当前可追溯观察被旧协议误杀");
    });
    test("主图与参考图的实际像素及来源索引沿正常图审入口保持顺序", [&] {
        QTemporaryDir directory; Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "order-fixture"}, {"account_id", "order-owner"}});
        const auto project = store.create("主参考顺序合成测试"); const auto pid = project.value("id").toString();
        Array media;
        for (int i = 0; i < 2; ++i) {
            QImage pixels(32, 32, QImage::Format_RGB32); pixels.fill(i ? Qt::blue : Qt::red);
            const auto path = directory.path() + "/" + QString::number(i) + ".png"; need(pixels.save(path), "顺序夹具创建失败");
            media.append(store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}}));
        }
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
        auto job = store.enqueue(pid, "agent", {{"text", "只读检查合成图"}});
        auto observe = [&](const Array &content) {
            for (int i = 0; i < 2; ++i) {
                const auto url = content.at(i + 1).toObject().value("image_url").toObject().value("url").toString();
                const auto pixels = QImage::fromData(QByteArray::fromBase64(url.section(',', 1).toLatin1()));
                need(!pixels.isNull() && (i ? pixels.pixelColor(10, 10).blue() : pixels.pixelColor(10, 10).red()) > 200, "主图参考图发生换位");
            }
            return QString("合成主图红色，参考蓝色");
        };
#if FBWX_DEVELOPER_BUILD
        engine.visionTransport_ = [&](const Object &request) {
            return json(Object{{"choices", Array{Object{{"message", Object{{"content", observe(request.value("messages").toArray().last().toObject().value("content").toArray())}}}}}}});
        };
#else
        engine.protectedTransport_ = [&](const Object &request) {
            const auto input = request.value("input").toObject(); const auto sources = input.value("image_sources").toArray();
            need(sources.first().toObject().value("media_id") == media.first().toObject().value("id"), "主图来源索引被换位");
            return Object{{"status", "completed"}, {"run_id", request.value("run_id")}, {"seq", request.value("seq")}, {"finish_reason", "stop"},
                {"content", observe(input.value("content").toArray())}, {"tool_calls", Array{}}};
        };
#endif
        const auto observation = engine.inspectImage(store, pid, {{"media_id", media.first().toObject().value("id")},
            {"reference_media_ids", Array{media.last().toObject().value("id")}}, {"criteria", "核对主图和参考的实际色块"}}, job, {});
        const auto sources = observation.value("sources").toArray();
        need(sources.size() == 2 && sources.first().toObject().value("sha256") == media.first().toObject().value("sha256") &&
            sources.last().toObject().value("sha256") == media.last().toObject().value("sha256"), "来源回执未绑定真实顺序和SHA");
    });
    test("分镜审查去重保留旧pending协议并按明确检查范围和账号分离新请求", [&] {
        QTemporaryDir directory; Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "scope-A"}, {"account_id", "owner-A"}});
        const auto fixture = recoveryFixture(store, directory.path());
        const auto pid = fixture.value("project").toObject().value("id").toString();
        const auto media = fixture.value("media").toObject().value("id").toString();
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
        auto old = engine.enqueueStoryboardReview(store, pid, "S1", media, {}, "原检查范围");
        auto payload = old.value("payload").toObject(); payload.remove("audit_protocol"); payload.remove("audit_owner");
        old["payload"] = payload; old["status"] = "unknown"; store.putJob(old);
        const auto reused = engine.enqueueStoryboardReview(store, pid, "S1", media, {}, "原检查范围");
        need(reused.value("id") == old.value("id") && reused.value("payload") == payload, "旧pending被迁移或另起新请求");
        old["status"] = "cancelled"; old["storyboard_review_pending"] = Object{{"uncertain", true}}; store.putJob(old);
        need(engine.enqueueStoryboardReview(store, pid, "S1", media, {}, "原检查范围").value("id") == old.value("id"), "取消后丢失了原pending请求");
        const auto separate = engine.enqueueStoryboardReview(store, pid, "S1", media, {}, "另一个明确检查范围");
        need(separate.value("id") != old.value("id") && separate.value("payload").toObject().value("audit_owner") == "owner-A", "不同检查范围被吞并");
        store.setSetting("canvas-session", {{"identity_epoch", "scope-B"}, {"account_id", "owner-B"}});
        const auto otherOwner = engine.enqueueStoryboardReview(store, pid, "S1", media, {}, "另一个明确检查范围");
        need(otherOwner.value("id") != separate.value("id") && store.job(separate.value("id").toString()).value("payload").toObject().value("audit_owner") == "owner-A", "不同已知owner复用了旧请求或改写原owner");
    });
#if FBWX_DEVELOPER_BUILD
    test("开发直连图审不确定后保留原任务并禁止自动重投", [&] {
        QTemporaryDir directory; Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "direct-scope"}, {"account_id", "direct-owner"}});
        const auto fixture = recoveryFixture(store, directory.path());
        const auto pid = fixture.value("project").toObject().value("id").toString();
        const Object args{{"shot_id", "S1"}, {"media_id", fixture.value("media").toObject().value("id")}, {"criteria", "只检查当前入点"}};
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop(); int calls = 0;
        engine.visionTransport_ = [&](const Object &) -> QByteArray { ++calls; throw ServiceFailure("合成直连503", 503, true); };
        auto parent = store.enqueue(pid, "agent", {{"text", "检查本张分镜"}});
        const auto first = engine.callTool(store, pid, "inspect_image", args, parent);
        const auto second = engine.callTool(store, pid, "inspect_image", args, parent);
        const auto audit = store.job(first.value("job_id").toString());
        need(calls == 1 && first.value("job_id") == second.value("job_id") && audit.value("status") == "unknown" &&
            audit.value("storyboard_review_pending").toObject().value("direct_unknown").toBool(), "直连不确定请求被重新派发");
    });
#else
    test("普通Main图审503沿完整原job和原请求恢复且终态复用不重复计量", [&] {
        for (const auto &finalStatus : {"passed", "unverified"}) {
            QTemporaryDir directory; Store store(directory.path() + "/data");
            store.setSetting("canvas-session", {{"identity_epoch", "recovery-scope"}, {"account_id", "recovery-owner"}});
            const auto fixture = recoveryFixture(store, directory.path());
            const auto pid = fixture.value("project").toObject().value("id").toString();
            const Object args{{"shot_id", "S1"}, {"media_id", fixture.value("media").toObject().value("id")}, {"criteria", "只检查当前入点"}};
            Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
            int calls = 0, blindCalls = 0; Object originalRequest;
            const int failingCall = QString(finalStatus) == "passed" ? 1 : 2;
            engine.protectedTransport_ = [&](const Object &request) {
                ++calls;
                const auto criteria = request.value("input").toObject().value("content").toArray().first().toObject().value("text").toString();
                if (criteria.contains("独立观察阶段")) ++blindCalls;
                const auto ledger = "synthetic-ledger-" + request.value("request_id").toString();
                const Object billing{{"ledger_ref", ledger}, {"schema", "desktop-api-cost/1"}, {"currency", "CNY"}, {"usage_cost_micros", 100}};
                if (calls == failingCall) {
                    originalRequest = request;
                    throw ServiceFailure("合成503待核", 503, true, {{"run_id", request.value("run_id")}, {"request_id", request.value("request_id")},
                        {"seq", request.value("seq")}, {"service_usage", Array{Object{{"role", "storyboard_review"}, {"run_id", request.value("run_id")},
                            {"seq", request.value("seq")}, {"billing", billing}}}}});
                }
                if (calls == failingCall + 1) need(request == originalRequest, "恢复时原run/request/input发生变化");
                const auto text = criteria.contains("独立观察阶段") ? QString::fromUtf8(json(Object{{"visible_facts", facts(frontalSides())}})) :
                    checked(criteria, frontalSides(), [&](Object &checks) {
                        if (QString(finalStatus) == "unverified") { auto body = checks.value("body_side").toObject(); body["status"] = "unverified"; checks["body_side"] = body; }
                    });
                return Object{{"status", "completed"}, {"run_id", request.value("run_id")}, {"seq", request.value("seq")},
                    {"content", text}, {"tool_calls", Array{}}, {"finish_reason", "stop"}, {"billing", billing}};
            };
            auto parent = store.enqueue(pid, "agent", {{"text", "检查本张分镜"}});
            const auto first = engine.callTool(store, pid, "inspect_image", args, parent);
            const auto auditId = first.value("job_id").toString(); need(!auditId.isEmpty(), "未返回完整审查任务编号");
            need(store.job(auditId).value("status") == "unknown" && store.job(auditId).value("storyboard_review_pending").toObject().value("uncertain").toBool(), "503被伪装成最终已观察结论");
            need(store.get(pid).value("reviews").toArray().size() == 1, "不确定HTTP响应被重签成实际图审结论");
            auto changed = store.get(pid); auto shots = changed.value("shots").toArray(); auto shot = shots.first().toObject();
            shot["imageReview"] = ""; shots[0] = shot;
            auto spec = changed.value("spec").toObject(); spec["targetDuration"] = 61;
            store.save(pid, changed.value("revision").toInt(), {{"shots", shots}, {"spec", spec}}, "合成无关元数据更新");
            const auto second = engine.callTool(store, pid, "inspect_image", args, parent);
            const auto audit = store.job(auditId);
            need(second.value("job_id").toString() == auditId && calls == 3 && audit.value("status") == "succeeded" &&
                audit.value("result").toObject().value("status").toString() == finalStatus && !audit.contains("storyboard_review_pending"),
                "原job恢复未取得真实终态 " + QString::fromUtf8(json(Object{{"calls", calls}, {"failing_call", failingCall},
                    {"wanted_status", finalStatus}, {"job_status", audit.value("status")}, {"actual_status", audit.value("result").toObject().value("status")},
                    {"pending", audit.value("storyboard_review_pending")}, {"returned_evidence", second.value("evidence")},
                    {"result_evidence", audit.value("result").toObject().value("evidence")}})));
            need(blindCalls == (failingCall == 1 ? 2 : 1) && !audit.contains("storyboard_review_request"), "二阶段恢复重复执行已完成盲读或未清最终marker");
            need(audit.value("service_usage").toArray().size() == 2, "同请求恢复出现重复计量行");
            const auto reviews = store.get(pid).value("reviews").toArray();
            const auto third = engine.callTool(store, pid, "inspect_image", args, parent);
            need(third.value("job_id").toString() == auditId && calls == 3 && store.get(pid).value("reviews").toArray() == reviews, "同范围终态被新调用或改写历史");
        }
    });
    test("普通Main同范围图审已在running时直接返回原job且不并发再调用", [&] {
        QTemporaryDir directory; Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "running-scope"}, {"account_id", "running-owner"}});
        const auto fixture = recoveryFixture(store, directory.path());
        const auto pid = fixture.value("project").toObject().value("id").toString();
        const Object args{{"shot_id", "S1"}, {"media_id", fixture.value("media").toObject().value("id")}, {"criteria", "只检查当前入点"}};
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop(); int calls = 0; QString runningId;
        auto parent = store.enqueue(pid, "agent", {{"text", "检查本张分镜"}});
        engine.protectedTransport_ = [&](const Object &request) {
            ++calls;
            if (calls == 1) {
                const auto nested = engine.callTool(store, pid, "inspect_image", args, parent);
                runningId = nested.value("job_id").toString();
                need(!runningId.isEmpty() && nested.value("pending").toBool() && store.job(runningId).value("status") == "running" && calls == 1, "running复调另开了审查请求");
            }
            const auto criteria = request.value("input").toObject().value("content").toArray().first().toObject().value("text").toString();
            const auto text = criteria.contains("独立观察阶段") ? QString::fromUtf8(json(Object{{"visible_facts", facts(frontalSides())}})) : checked(criteria, frontalSides());
            return Object{{"status", "completed"}, {"run_id", request.value("run_id")}, {"seq", request.value("seq")},
                {"content", text}, {"tool_calls", Array{}}, {"finish_reason", "stop"}};
        };
        const auto completed = engine.callTool(store, pid, "inspect_image", args, parent);
        need(calls == 2 && completed.value("job_id").toString() == runningId && completed.value("status") == "passed", "running原任务未正常收尾");
    });
#endif
#if !FBWX_DEVELOPER_BUILD
    test("历史待核图审恢复保持原输入和原请求键且不迁移历史结论", [&] {
        QTemporaryDir directory; Store store(directory.path() + "/data");
        store.setSetting("canvas-session", {{"identity_epoch", "legacy-image"}, {"account_id", "legacy-owner"}});
        const auto project = store.create("历史图审恢复合成测试"); const auto pid = project.value("id").toString();
        QImage pixels(32, 32, QImage::Format_RGB32); pixels.fill(Qt::red);
        const auto path = directory.path() + "/legacy.png"; need(pixels.save(path), "历史夹具创建失败");
        const auto medium = store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"}, {"width", 32}, {"height", 32}});
        auto job = store.enqueue(pid, "agent", {{"text", "恢复既有图审"}});
        const Object args{{"media_id", medium.value("id")}, {"criteria", "历史范围"}};
        const Array sources{Object{{"media_id", medium.value("id")}, {"sha256", medium.value("sha256")}, {"width", 32}, {"height", 32}}};
        const auto runId = job.value("id").toString() + "-image-" + digest(Object{{"args", args}, {"sources", sources}, {"observation_schema", 2}}).left(16);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); need(pixels.save(&buffer, "JPEG", 92), "历史像素编码失败");
        const Array content{Object{{"type", "text"}, {"text", "第一张是待检查图，其后是身份或风格参考。\n历史范围"}},
            Object{{"type", "image_url"}, {"image_url", Object{{"url", "data:image/jpeg;base64," + QString::fromLatin1(bytes.toBase64())}, {"detail", "original"}}}}};
        const Object input{{"current_project", Object{{"id", project.value("id")}, {"spec", project.value("spec")},
            // Historical no-selection requests serialized an explicit JSON null.
            {"bible", Object{{"video_model_selection", QJsonValue(QJsonValue::Null)}}}}},
            {"content", content}, {"criteria", "历史范围"}, {"image_sources", sources}, {"json_mode", false}};
        store.setSetting("protected-review-identity-" + runId, {{"identity_epoch", "legacy-image"}, {"account_id", "legacy-owner"}, {"input_hash", digest(input)}});
        Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
        int calls = 0; QJsonValue requestId;
        engine.protectedTransport_ = [&](const Object &request) {
            need(request.value("run_id") == runId && request.value("input") == input, "历史待核图审被换键或改输入");
            if (calls++ == 0) requestId = request.value("request_id");
            need(request.value("request_id") == requestId, "恢复时请求键发生变化");
            return Object{{"status", calls == 1 ? "unknown" : "completed"}, {"run_id", request.value("run_id")}, {"seq", request.value("seq")},
                {"content", "历史合成观察"}, {"finish_reason", "stop"}, {"tool_calls", Array{}}};
        };
        bool unknown = false;
        try { engine.inspectImage(store, pid, args, job, {}); }
        catch (const ServiceFailure &error) { unknown = error.uncertain; }
        need(unknown, "历史unknown未保留");
        const auto restored = engine.inspectImage(store, pid, args, job, {});
        need(calls == 2 && restored.value("scope_protocol").toInt() == 2 && store.get(pid).value("reviews").toArray().isEmpty(), "历史观察被重判或恢复未沿原请求");
    });
#endif
    return results;
}
