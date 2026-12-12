#include "production-input-review.h"
#include "direction-review.h"
#include "native-protected-director.h"
#include "canvas.h"
#include "model-selection.h"
#include "native-protected-generation.h"
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
void rejected(const std::function<void()> &run) {
    bool blocked = false; try { run(); } catch (const Failure &) { blocked = true; }
    need(blocked, "未通过实际输入内容审查的请求被接受");
}
Object response(const Object &input, const QString &failed = {}) {
    Array checks;
    for (const auto &value : ProductionInputReview::requiredChecks()) {
        const auto id = value.toString();
        Array evidence{Object{{"path", "/request/prompt"}, {"quote", input["request"].toObject()["prompt"]}}};
        if ((id == "reference_identity" || id == "reference_roles") && !input["reference_images"].toArray().isEmpty())
            evidence.append(Object{{"path", "/reference_images/0"}, {"image_id", "reference-1"}});
        checks.append(Object{{"check_id", id}, {"status", id == failed ? "failed" : "passed"},
            {"observed", id == failed ? "实际正文与参考职责或前段状态存在具体冲突" : "本项具备实际输入依据"},
            {"repair", id == failed ? "按实际裸手、乙身份与旧段双膝跪地状态修正对应输入后重审" : ""}, {"evidence", evidence}});
    }
    return {{"schema", "production-input-review-result/1"}, {"scope", "prepared_input"},
        {"request_basis", input["request_basis"]}, {"status", failed.isEmpty() ? "passed" : "needs_revision"},
        {"checks", checks}, {"evidence", Array{Object{{"path", "/request/prompt"}, {"quote", input["request"].toObject()["prompt"]}}}}};
}
Object wire(const Object &request, const Object &result) {
    return {{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "completed"},
        {"finish_reason", "stop"}, {"content", QString::fromUtf8(json(result))},
        {"usage", Object{{"prompt_tokens", 12}, {"completion_tokens", 8}}},
        {"billing", Object{{"currency", "CNY"}, {"amount", .001}, {"status", "settled"}}}};
}
}

Array productionInputReviewTests(const QString &appRoot, const QString &skillRoot) {
    Array tests;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); tests.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { tests.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
        writeBytes(appRoot + "/acceptance/production-input-review-tests.json", json(Object{{"checks", tests}}, true));
    };
    QTemporaryDir temporary;
    Store store(temporary.path());
    store.setSetting("canvas-session", {{"account_id", "input-owner"}, {"identity_epoch", "input-epoch"}});
    auto project = store.create("真实问题输入传递回归", "甲前臂有护甲，双手裸露。乙在后景。前段莉娜双膝跪地。");
    const auto pid = project["id"].toString();
    project = ModelSelection::choose(store, pid, project["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
    Array shots;
    for (const auto &id : {"G2", "G3"}) shots.append(Object{{"id", id}, {"scene_id", "SC1"}, {"title", id},
        {"duration", 6}, {"intent", "反击与接续"}, {"action", id == QString("G2") ? "双膝跪地" : "从低半蹲反击"},
        {"camera", "中景"}, {"sound", "环境声"}, {"continuity", "按实际前段末态"}, {"asset_ids", Array{}}});
    project = store.save(pid, project["revision"].toInt(), {{"shots", shots}, {"scenes", Array{Object{{"id", "SC1"}, {"title", "废墟"}}}}}, "已知失败输入夹具");
    const auto imageFile = temporary.path() + "/reference.png";
    QImage image(96, 160, QImage::Format_RGB32); image.fill(QColor("#937d6c")); image.save(imageFile);
    const auto medium = store.ingest(pid, imageFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 96}, {"height", 160}, {"name", "甲母图"}});
    const Object reference{{"role", "subject"}, {"roles", Array{"subject", "identity"}}, {"source_node_id", "甲"},
        {"name", "甲"}, {"note", "甲双手裸露，分段护甲覆盖前臂"}, {"entity_ids", Array{"甲"}}, {"media", medium}};
    Object plan{{"project_id", pid}, {"target_id", "G3"}, {"shot_ids", Array{"G3"}}, {"purpose", "video"}, {"media_type", "video"},
        {"automatic_director", true}, {"mode", "reference"}, {"model_route", "test-video"}, {"model_label", "离线视频"},
        {"preset", "720p-9_16"}, {"duration", 6}, {"prompt", "莉娜从低半蹲起步，碎片刺入甲右手背护甲活动缝，乙在后景停住。"}, {"references", Array{reference}}};
    Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
    int calls = 0;
    Object captured;
    engine.protectedTransport_ = [&](const Object &request) {
        ++calls; captured = request;
        need(request["role"] == "production_input_review", "P5角色未独立");
        const auto input = request["input"].toObject()["prepared_input"].toObject();
        return wire(request, response(input, "reference_identity"));
    };
    test("完整实际正文及甲裸手职责和真实预览送专用审查且P4设计摘要不污染", [&] {
        const auto oldDesign = DirectionReview::input(store.get(pid), {"G3"});
        const auto result = engine.inspectProductionInput(store, pid, "G3", {}, {}, plan);
        const auto input = captured["input"].toObject()["prepared_input"].toObject();
        need(result["status"] == "needs_revision" && input["request"].toObject()["prompt"] == plan["prompt"], "实际正文或失败被丢失");
        const auto ref = input["request"].toObject()["references"].toArray().first().toObject();
        need(ref["roles"].toArray().size() == 2 && ref["note"] == reference["note"] && ref["entity_ids"].toArray().contains("甲"), "完整参考职责未送达");
        const auto picture = input["reference_images"].toArray().first().toObject();
        need(picture["source_sha256"] == medium["sha256"] && picture["image_url"].toString().startsWith("data:image/jpeg;base64,") &&
             picture["transform"].toObject()["original_preserved"] == true, "真实像素与来源SHA缺失");
        need(DirectionReview::input(store.get(pid), {"G3"}) == oldDesign && input["design_basis"] == digest(oldDesign), "P5污染P4设计版本");
    });
    test("参考顺序职责SHA与正文变化使请求审查失效而报价临时上传不改变basis", [&] {
        auto input = ProductionInputReview::input(store, plan, engine.ffmpeg());
        const auto original = input["request_basis"];
        auto changed = plan; changed["pricing_version"] = "refreshed"; changed["upload_id"] = "temporary";
        need(ProductionInputReview::input(store, changed, engine.ffmpeg())["request_basis"] == original, "报价或临时上传污染内容版本");
        changed["prompt"] = plan["prompt"].toString() + "改为前臂护甲缝";
        need(ProductionInputReview::input(store, changed, engine.ffmpeg())["request_basis"] != original, "正文变化未失效");
        auto ref = reference; ref["roles"] = Array{"material"}; changed = plan; changed["references"] = Array{ref};
        const auto after = ProductionInputReview::input(store, changed, engine.ffmpeg());
        need(after["request_basis"] != original && ProductionInputReview::state(store, after)["status"] == "unverified", "职责变化仍复用旧通过");
    });
    test("虚构像素或错误basis证据无法通过八项审查", [&] {
        const auto input = ProductionInputReview::input(store, plan, engine.ffmpeg());
        auto result = response(input); auto checks = result["checks"].toArray();
        auto check = checks[1].toObject(); check["evidence"] = Array{Object{{"path", "/reference_images/0"}, {"image_id", "invented"}}};
        checks[1] = check; result["checks"] = checks;
        need(ProductionInputReview::verdict(input, result)["status"] == "unverified", "伪造像素被接受");
        result = response(input); result["request_basis"] = "old";
        need(ProductionInputReview::verdict(input, result)["status"] == "unverified", "旧basis被接受");
    });
    test("前段实际绑定状态仅精确源路径完整枚举可作证据", [&] {
        auto input = ProductionInputReview::input(store, plan, engine.ffmpeg());
        auto validate = [&](const QString &path, const QString &quote) {
            input["request_basis"] = ProductionInputReview::basis(input);
            auto result = response(input); auto checks = result["checks"].toArray();
            auto check = checks.first().toObject();
            check["evidence"] = Array{Object{{"path", path}, {"quote", quote}}};
            checks[0] = check; result["checks"] = checks;
            return ProductionInputReview::verdict(input, result);
        };
        for (const auto &status : {"first_input", "planned_boundary_only", "needs_adoption_binding", "bound"}) {
            input["predecessor_binding"] = Object{{"status", status}};
            need(validate("/predecessor_binding/status", status)["checks"].toArray().first().toObject()["status"] == "passed",
                 "真实前段绑定枚举无法作为源证据");
        }
        input["predecessor_binding"] = Object{{"status", "needs_adoption_binding"}};
        need(validate("/predecessor_binding/status", "bound")["status"] == "unverified" &&
             validate("/predecessor_binding/status", "adoption_binding")["status"] == "unverified", "错枚举或部分片段被当成实际绑定状态");
        input["predecessor_binding"] = Object{{"status", "invented_state"}};
        need(validate("/predecessor_binding/status", "invented_state")["status"] == "unverified", "未知前段绑定状态被接受");
        auto request = input["request"].toObject(); request["status"] = "passed"; input["request"] = request;
        need(validate("/request/status", "passed")["status"] == "unverified", "精确例外放开其它status源路径");
        auto design = input["design"].toObject(); design["status"] = "passed"; input["design"] = design;
        need(validate("/design/status", "passed")["status"] == "unverified", "作者status结论被提升为源证据");
    });
    test("首次无前片允许正常准备且合法空参考文本模式无需强制资产ID", [&] {
        auto textPlan = plan; textPlan["target_id"] = "G2"; textPlan["shot_ids"] = Array{"G2"};
        textPlan["mode"] = "text"; textPlan["references"] = Array{}; textPlan["prompt"] = "废墟空镜，风吹过碎石。";
        const auto input = ProductionInputReview::input(store, textPlan, engine.ffmpeg());
        need(input["predecessor_observations"].toArray().isEmpty() && input["reference_images"].toArray().isEmpty() &&
            ProductionInputReview::verdict(input, response(input))["status"] == "passed", "首次空镜被不存在的依赖阻断");
    });
    test("已提交与未知原任务恢复不触发新P5请求", [&] {
        const auto before = calls;
        Object submitted{{"submitted", true}};
        need(engine.requireProductionInputReview(store, pid, plan, submitted).isEmpty(), "已提交原任务开始新审查");
        Object unknown{{"status", "unknown"}};
        need(engine.requireProductionInputReview(store, pid, plan, unknown).isEmpty() && calls == before, "未知原任务开始新审查");
        auto manual = plan; manual["automatic_director"] = false;
        need(!ProductionInputReview::required(manual), "人工画布兼容入口被自动导演闸门覆盖");
    });
    test("P5未知响应沿原账号原request_id GET恢复并合并单份账本", [&] {
        auto fresh = plan; fresh["prompt"] = "甲仍裸手，碎片只刺前臂甲缝。";
        QString originalId; int posts = 0, gets = 0;
        engine.protectedTransport_ = [&](const Object &request) -> Object {
            if (request["_http_method"] == "GET") {
                ++gets; need(request["request_id"] == originalId, "恢复请求编号变化");
                return wire(request, response(request["input"].toObject()["prepared_input"].toObject()));
            }
            ++posts; originalId = request["request_id"].toString();
            return {{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "unknown"}};
        };
        rejected([&] { engine.inspectProductionInput(store, pid, "G3", {}, {}, fresh); });
        const auto result = engine.inspectProductionInput(store, pid, "G3", {}, {}, fresh);
        need(posts == 1 && gets == 1 && result["status"] == "passed" && result["service_usage"].toArray().size() == 1,
             "P5恢复重复POST或费用未归并");
    });
    const auto realRoot = qEnvironmentVariable("FBWX_P5_REAL_FIXTURE_ROOT");
    if (!realRoot.isEmpty()) test("真实G3完整prompt有序母图及旧G2采用出点像素离线传递回归", [&] {
        const auto audit = readJson(realRoot + "/fresh-review/input-design-audit.json");
        const auto actual = audit["jobs"].toArray()[2].toObject();
        need(actual["group"] == "G3" && actual["phase"] == "first", "真实输入证据fixture位置已变化");
        Array refs;
        for (const auto &value : actual["references"].toArray()) {
            const auto reference = value.toObject(), source = audit["assets"].toObject()[reference["id"].toString()].toObject();
            const auto path = source["path"].toString();
            const auto medium = store.ingest(pid, path, probeMedia(path, engine.ffmpeg()));
            need(medium["sha256"] == reference["sha256"], "真实参考原件SHA与既有出站审计不符");
            refs.append(Object{{"role", reference["role"]}, {"roles", Array{reference["role"]}},
                {"source_node_id", reference["id"]}, {"name", source["name"]}, {"note", ""}, {"media", medium}});
        }
        const auto clipsDoc = QJsonDocument::fromJson(readBytes(realRoot + "/actual-first-generation-clips.json")).array();
        Object oldG2;
        for (const auto &value : clipsDoc) if (value.toObject()["group"] == "G2") oldG2 = value.toObject();
        const auto path = oldG2["path"].toString();
        const auto predecessor = store.ingest(pid, path, probeMedia(path, engine.ffmpeg()));
        need(predecessor["sha256"] == oldG2["media"].toObject()["sha256"], "真实旧G2原件SHA不符");
        auto current = store.get(pid);
        const Array groups{Object{{"id", "G2"}, {"video_canvas_node", "gen-g2"}, {"shots", Array{"G2"}}},
            Object{{"id", "G3"}, {"video_canvas_node", "gen-g3"}, {"shots", Array{"G3"}}}};
        current = store.save(pid, current["revision"].toInt(), {{"bible", Object{{"generation_groups", groups}}}}, "隔离回归保存真实候选与制作组关联");
        auto canvas = store.canvas(pid), document = canvas["document"].toObject();
        auto nodes = document["nodes"].toArray();
        nodes.append(Object{{"id", "gen-g2"}, {"type", "video"}, {"x", 0}, {"y", 0}, {"data", Object{{"name", "G2生成节点"}}}});
        const auto alias = "real-g2-candidate";
        auto candidateMedia = predecessor; candidateMedia["id"] = alias;
        nodes.append(Object{{"id", "result-g2"}, {"type", "asset"}, {"x", 300}, {"y", 0},
            {"data", Object{{"name", "旧G2候选"}, {"generated_from", "gen-g2"}, {"asset_role", "result"}, {"media", candidateMedia}}}});
        document["nodes"] = nodes; canvas["document"] = document;
        auto mapping = canvas["local_media"].toObject(); mapping[alias] = predecessor["id"]; canvas["local_media"] = mapping;
        store.saveCanvas(pid, canvas["revision"].toInt(), canvas);
        auto actualPlan = plan; actualPlan["prompt"] = actual["prompt"]; actualPlan["duration"] = actual["seconds"];
        actualPlan["references"] = refs;
        const auto unbound = ProductionInputReview::input(store, actualPlan, engine.ffmpeg());
        need(unbound["predecessor_observations"].toArray().isEmpty() &&
            unbound["predecessor_binding"].toObject()["status"] == "needs_adoption_binding", "候选被擅自当作前段采用原件");
        auto reviewRequest = [&](const Object &input) {
            return Object{{"stage", "P5"}, {"current_project", Object{{"id", pid}, {"spec", current["spec"]}, {"bible", Object{}}}},
                {"prepared_input", input}, {"required_checks", ProductionInputReview::requiredChecks()}};
        };
        writeBytes(appRoot + "/acceptance/production-input-review-real-unbound.json", json(reviewRequest(unbound), true));
        current = store.save(pid, current["revision"].toInt(), {{"timeline", Array{Object{{"id", "reused-G2"},
            {"shot_id", "G2"}, {"media_id", predecessor["id"]}, {"track", "video"}, {"start", 0}, {"in", 0}, {"out", 9}, {"volume", 1}}}}}, "隔离回归绑定真实旧段");
        const auto input = ProductionInputReview::input(store, actualPlan, engine.ffmpeg());
        writeBytes(appRoot + "/acceptance/production-input-review-real-bound.json", json(reviewRequest(input), true));
        need(input["request"].toObject()["prompt"] == actual["prompt"] && input["reference_images"].toArray().size() == 4,
             "真实裸手冲突/乙漏绑输入未完整保留");
        const auto observed = input["predecessor_observations"].toArray().first().toObject();
        const auto frames = observed["frames"].toArray();
        need(observed["source_sha256"] == predecessor["sha256"] && observed["actual_out_seconds"] == 9 && frames.size() == 1,
             "旧G2真实采用出点未取得实际帧");
        const auto frame = frames.first().toObject();
        need(frame["time_seconds"].toDouble() > 8.8 && frame["time_seconds"].toDouble() < 9 &&
            frame["image_url"].toString().startsWith("data:image/jpeg;base64,") && frame["source_sha256"] == predecessor["sha256"],
            "前段帧缺实际解码时点、像素或原件绑定");
        auto candidate = response(input); auto entries = candidate["checks"].toArray();
        need(ProductionInputReview::verdict(input, candidate)["status"] == "unverified", "未引用真实前段的计划接续被接受");
        for (int index = 0; index < entries.size(); ++index) {
            auto check = entries[index].toObject(); if (check["check_id"] != "timing_handoff") continue;
            check["status"] = "failed"; check["observed"] = "回归注入指向旧G2原件实际出点，禁止以新G2文字冒充已执行姿态";
            check["repair"] = "按真实旧G2出点重新设计G3入点";
            auto evidence = check["evidence"].toArray();
            evidence.append(Object{{"path", "/predecessor_observations/0/frames/0"}, {"image_id", frame["id"]}});
            check["evidence"] = evidence; entries[index] = check;
        }
        candidate["checks"] = entries; candidate["status"] = "needs_revision";
        need(ProductionInputReview::verdict(input, candidate)["status"] == "needs_revision", "旧G2真实前段具体问题未保留");
        actualPlan["prompt"] = audit["jobs"].toArray()[5].toObject()["prompt"];
        const auto repaired = ProductionInputReview::input(store, actualPlan, engine.ffmpeg());
        need(repaired["request_basis"] != input["request_basis"] &&
            repaired["predecessor_observations"] == input["predecessor_observations"], "新增G3正文替换了真实旧段状态");
        need(ProductionInputReview::state(store, repaired)["status"] == "unverified", "真实参考/正文变化仍复用旧审查");
    });
    const auto actualInputFile = qEnvironmentVariable("FBWX_P5_ACTUAL_INPUT");
    const auto actualResultFile = qEnvironmentVariable("FBWX_P5_ACTUAL_RESULT");
    if (!actualInputFile.isEmpty() && !actualResultFile.isEmpty()) test("真实服务canonical回执由原生严格证据校验完整消费", [&] {
        const auto data = readJson(actualInputFile), server = readJson(actualResultFile);
        auto input = data["prepared_input"].toObject();
        if (input.isEmpty()) input = data["input"].toObject()["prepared_input"].toObject();
        if (input.isEmpty() && data["schema"] == "production-input-review-input/1") input = data;
        need(!input.isEmpty() && server["schema"] == "production-input-review-result/1", "真实输入或canonical回执格式不符");
        const auto native = ProductionInputReview::verdict(input, server);
        need(native["status"] == server["status"] && native["request_basis"] == server["request_basis"] &&
            native["request_basis"] == input["request_basis"] && native["validation_problems"].toArray().isEmpty(),
            "真实canonical回执总体状态、依据或源证据校验不一致");
        QMap<QString, Object> expected;
        for (const auto &value : server["checks"].toArray()) {
            const auto check = value.toObject(); expected[check["check_id"].toString()] = check;
        }
        need(expected.size() == ProductionInputReview::requiredChecks().size() &&
            native["checks"].toArray().size() == ProductionInputReview::requiredChecks().size(), "真实回执缺少完整八项");
        for (const auto &value : native["checks"].toArray()) {
            const auto check = value.toObject(), source = expected.value(check["check_id"].toString());
            need(!source.isEmpty() && check["status"] == source["status"] && check["validation_error"].toString().isEmpty(),
                 "真实canonical逐项状态改变或存在未核证据");
        }
        auto truncated = server;
        auto partialChecks = server["checks"].toArray(); partialChecks.removeLast(); truncated["checks"] = partialChecks;
        need(ProductionInputReview::verdict(input, truncated)["status"] != "passed", "截断真实逐项回执被提升通过");
    });
    return tests;
}
