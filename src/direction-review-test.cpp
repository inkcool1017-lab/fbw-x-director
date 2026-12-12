#include "direction-review.h"
#include "engine.h"
#include "access.h"
#include "model-selection.h"
#include "direction-contract.h"
#include "native-protected-director.h"
#include <limits>

namespace {
constexpr int callsPerReview = FBWX_DEVELOPER_BUILD ? 2 : 1;
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object passing(const Object &input) {
    const auto required = DirectionReview::requirements(input);
    Array checks;
    for (auto it = required.begin(); it != required.end(); ++it)
        checks.append(Object{{"check_id", it.key()}, {"status", "passed"}, {"observed", "S1持续整理桌面，S2听见话后停手"},
            {"evidence", "S1/S2已有共同时间与画外对白，人物先听后反应，桌上物件和手部状态接续"}, {"repair", ""},
            {"grounding", Object{{"classification", "supported"}, {"references", Array{
                Object{{"path", "/source"}, {"quote", input["source"].toString()}},
                Object{{"path", "/shot_ids"}, {"quote", QString::fromUtf8(json(input["shot_ids"]))}}}}}}});
    return {{"checks", checks}, {"evidence", "S1整理任务跨S2持续，画外声音先到达，视线与停手形成信息变化"}};
}
QByteArray response(const Object &value, const QString &finish = "stop") {
    auto result = value; Array checks;
    for (const auto &entry : value["checks"].toArray()) {
        auto check = entry.toObject();
        if (check["status"] == "failed") { auto grounding = check["grounding"].toObject(); grounding["classification"] = "contradiction"; check["grounding"] = grounding; }
        checks.append(check);
    }
    result["checks"] = checks;
    return json(Object{{"choices", Array{Object{{"finish_reason", finish},
        {"message", Object{{"content", QString::fromUtf8(json(result))}}}}}}});
}
Object fixture() {
    auto project = Store::freshProject("设计审查隔离样例", "甲正在整理桌面。乙在画外说等等，甲听见后停手看向门口。");
    project["scenes"] = Array{Object{{"id", "SC1"}, {"title", "室内"}, {"direction", Object{
        {"schema", "scene-direction/1"}, {"conception", "先维持日常任务，话语到达后再改变注意力"},
        {"audiovisual_flow", "乙的画外对白跨镜延续，落在听者停手之前"}}}}, Object{{"id", "SC2"}, {"title", "后场"}}};
    project["shots"] = Array{Object{{"id", "S1"}, {"scene_id", "SC1"}, {"title", "整理"}, {"duration", 4},
        {"asset_ids", Array{}}, {"action", "甲持续整理桌面，乙的画外话语进入"}, {"camera", "固定中景"},
        {"sound", "乙画外说等等，跨切点延续"}},
        Object{{"id", "S2"}, {"scene_id", "SC1"}, {"title", "停手"}, {"duration", 2}, {"asset_ids", Array{}},
            {"action", "听到话语后停手，随后看向门口"}, {"camera", "听者手部到脸"}, {"sound", "前镜画外话语尾音与持续环境声"}},
        Object{{"id", "S3"}, {"scene_id", "SC2"}, {"title", "后场环境"}, {"duration", 3}, {"asset_ids", Array{}},
            {"action", "空房间的光线"}, {"camera", "固定远景"}, {"sound", "环境低声"}}};
    auto shots = project["shots"].toArray();
    for (int i = 0; i < shots.size(); ++i) {
        auto shot = shots[i].toObject();
        shot["intent"] = "核对任务持续与注意力变化";
        shot["continuity"] = "保持桌面持物与手部支撑，听到声音后停手";
        shot["geometry_prompt"] = "本镜入点，人物双手停在桌上整理动作中，地形与桌面关系可读";
        shots[i] = shot;
    }
    project["shots"] = shots;
    return project;
}
}

Array directionReviewTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &fn) {
        try { fn(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    test("证据核证保留同字段真实矛盾并拒绝无依据或未观察升级", [&] {
        Object design{{"source", "门保持关闭。门已经打开。"}, {"shots", Array{}},
            {"trusted_review_brief", Object{{"text", "本轮只讨论局部机位"}}}};
        Object claim{{"check_id", "C"}, {"status", "failed"}, {"observed", "原轮状态观察"}, {"evidence", "实际状态原句"}, {"repair", ""}};
        Object item{{"check_id", "C"}, {"status", "failed"}, {"observed", "同一状态互斥"}, {"evidence", "两条实际原句"}, {"repair", "统一共同时间状态"},
            {"grounding", Object{{"classification", "contradiction"}, {"references", Array{
                Object{{"path", "/source"}, {"quote", "门保持关闭"}}, Object{{"path", "/source"}, {"quote", "门已经打开"}}}}}}};
        auto verify = [&] { return DirectionReview::verifiedClaims(design, {{"checks", Array{claim}}}, {{"checks", Array{item}}, {"evidence", "仅核机械引用协议"}})["checks"].toArray().first().toObject(); };
        need(verify()["status"] == "failed", "同字段两条真实矛盾被额外字段配额误杀");
        auto grounding = item["grounding"].toObject(); grounding["references"] = Array{Object{{"path", "/source"}, {"quote", "凭空编造的句子"}}}; item["grounding"] = grounding;
        need(verify()["status"] == "unverified", "无原文的失败结论被采用");
        claim["status"] = "unverified"; item["status"] = "passed"; item["repair"] = "";
        item["grounding"] = Object{{"classification", "supported"}, {"references", Array{Object{{"path", "/trusted_review_brief/text"}, {"quote", "只讨论局部机位"}}}}};
        need(verify()["status"] == "unverified", "首轮未观察被核证自动升级通过");
        claim["status"] = "passed";
        need(verify()["status"] == "passed", "真实范围原句无法用于核证");
        const auto completeClaim = claim; claim = Object{{"check_id", "C"}, {"status", "passed"}};
        need(verify()["status"] == "unverified", "首轮空壳passed被引用真实性冒充完整观察");
        claim = completeClaim;
        auto mixed = item["grounding"].toObject(); auto references = mixed["references"].toArray();
        references.append(Object{{"path", "/source"}, {"quote", "并不存在的事实"}}); mixed["references"] = references; item["grounding"] = mixed;
        need(verify()["status"] == "unverified", "部分合法引用掩盖了非法引用");
    });
    test("核证有限数值引用精确匹配真实字段且保留原回执与未观察边界", [&] {
        Object design{{"duration", 12}, {"fraction", 4.5}, {"text", "实际时长12秒"},
            {"items", Array{12}}, {"object", Object{{"duration", 12}}}, {"empty", QJsonValue()}};
        Object claim{{"check_id", "numeric"}, {"status", "passed"}, {"observed", "实际字段观察"},
            {"evidence", "仅核对数值引用合同"}, {"repair", ""}};
        Object check = claim;
        auto verify = [&](const Object &source, const Array &references) {
            check["grounding"] = Object{{"classification", check["status"] == "failed" ? "contradiction" : "supported"}, {"references", references}};
            const Object first{{"checks", Array{claim}}}, second{{"checks", Array{check}}};
            const auto originalSource = source, originalFirst = first, originalSecond = second;
            const auto result = DirectionReview::verifiedClaims(source, first, second)["checks"].toArray().first().toObject();
            need(source == originalSource && first == originalFirst && second == originalSecond, "核证修改了原始来源或两轮回执");
            return result;
        };
        auto reference = [](const QString &path, const QJsonValue &quote) { return Object{{"path", path}, {"quote", quote}}; };
        for (const auto &quote : Array{12, "12"})
            need(verify(design, Array{reference("/duration", quote)})["status"] == "passed", "真实整数引用被拒绝");
        need(verify(design, Array{reference("/fraction", 4.5)})["status"] == "passed" &&
            verify(design, Array{reference("/fraction", "4.5")})["status"] == "passed", "真实小数引用被拒绝");
        for (const auto &quote : Array{2, "2", "12.0", " 12 ", "1.2e1", QJsonValue(), true, Object{}, Array{},
                                      std::numeric_limits<double>::infinity()})
            need(verify(design, Array{reference("/duration", quote)})["status"] == "unverified", "错误数值或非法引用形状获通过");
        for (const auto path : {"/missing", "/text", "/items", "/object", "/empty"})
            need(verify(design, Array{reference(path, 12)})["status"] == "unverified", "数值引用匹配了缺失或非数值来源");
        need(verify(design, Array{reference("/text", "时长12秒")})["status"] == "passed", "既有字符串逐字引用被改变");
        claim["status"] = "unverified";
        need(verify(design, Array{reference("/duration", 12)})["status"] == "unverified", "有限数值引用升级了首轮未观察项");
        claim["status"] = "passed"; check["status"] = "failed"; check["repair"] = "按实际来源继续核对";
        need(verify(design, Array{reference("/duration", 12), reference("/duration", "12")})["status"] == "unverified",
            "同值数值与字符串被算作两条不同矛盾依据");
        check["status"] = "passed"; check["repair"] = "";
        QTemporaryDir directory; Store archive(directory.path());
        const Object oldReceipt{{"request_id", "original-unknown-key"}, {"status", "unverified"},
            {"raw_response_base64", "b3JpZ2luYWwtcmF3"}, {"billing", Object{{"ledger_ref", "original-ledger"}}}};
        archive.setSetting("original-review-raw", oldReceipt);
        const auto fixturePath = appRoot + "/acceptance/actual-numeric-reference-fixture.json";
        Object evidence{{"passed", true}, {"actual_references_verified", 0}};
        if (QFileInfo::exists(fixturePath)) {
            const auto fixture = QJsonDocument::fromJson(readBytes(fixturePath)).object();
            const auto actualDesign = fixture["numeric_design"].toObject();
            for (const auto &value : fixture["references"].toArray()) {
                const auto item = value.toObject();
                need(item["quote"].isDouble() && item["source_value"].isDouble() && item["quote"] == item["source_value"] &&
                    verify(actualDesign, Array{reference(item["path"].toString(), item["quote"])})["status"] == "passed",
                    "真实provider数值引用未逐值核实");
            }
            evidence["actual_references_verified"] = fixture["references"].toArray().size();
            evidence["fixture_sha256"] = QString::fromLatin1(QCryptographicHash::hash(readBytes(fixturePath), QCryptographicHash::Sha256).toHex());
        }
        need(archive.setting("original-review-raw") == oldReceipt, "离线核证改写了原raw、终态、账或未知请求key");
        evidence["original_receipt_unchanged"] = true; evidence["first_unverified_preserved"] = true;
        writeBytes(appRoot + "/acceptance/numeric-reference-verification.json", json(evidence, true));
    });
    test("核证无损兼容完整证据行与唯一grounding且保留真实分项门", [&] {
        const auto data = DirectionReview::input(fixture(), Array{"S1"});
        auto claims = passing(data), verified = passing(data);
        auto first = claims["checks"].toArray(), second = verified["checks"].toArray();
        for (int index = 0; index < first.size(); ++index) {
            auto claim = first[index].toObject(), check = second[index].toObject();
            claim["evidence"] = Array{"第一条实际观察", "第二条实际观察"}; first[index] = claim;
            check["evidence"] = Array{"第一条核证依据", "第二条核证依据"};
            check["grounding"] = Array{check["grounding"]}; check["status"] = "supported"; second[index] = check;
        }
        claims["checks"] = first; verified["checks"] = second; verified["evidence"] = Array{"总体实际依据甲", "总体实际依据乙"};
        const auto originalClaims = claims, originalVerified = verified;
        const auto normalized = DirectionReview::verifiedClaims(data, claims, verified);
        const auto verdict = DirectionReview::verdict(data, normalized);
        need(verdict["status"] == "passed" && normalized["checks"].toArray().first().toObject()["evidence"] == "第一条核证依据\n第二条核证依据" &&
            normalized["evidence"] == "总体实际依据甲\n总体实际依据乙" && normalized["checks"].toArray().first().toObject()["grounding"].isObject() &&
            claims == originalClaims && verified == originalVerified, "合法序列化形状丢失原序内容、原输入或观察闸门");
    });
    test("核证形状兼容拒绝混型空证据多grounding与冲突或首轮别名", [&] {
        Object design{{"source", "门保持关闭。门已经打开。"}};
        const Object claim{{"check_id", "C"}, {"status", "passed"}, {"observed", "已有实际观察"}, {"evidence", "原始依据"}, {"repair", ""}};
        const Object grounding{{"classification", "supported"}, {"references", Array{Object{{"path", "/source"}, {"quote", "门保持关闭"}}}}};
        const Object check{{"check_id", "C"}, {"status", "supported"}, {"observed", "核对实际原句"}, {"evidence", Array{"原句依据"}},
            {"repair", ""}, {"grounding", Array{grounding}}};
        for (const auto &mode : {"mixed", "empty_line", "empty", "multiple", "non_object", "conflict", "first_alias", "first_empty", "observed_array", "repair_array"}) {
            auto original = claim, decision = check;
            if (QString(mode) == "mixed") decision["evidence"] = Array{"真实依据", 1};
            if (QString(mode) == "empty_line") decision["evidence"] = Array{"真实依据", " "};
            if (QString(mode) == "empty") decision["evidence"] = Array{};
            if (QString(mode) == "multiple") decision["grounding"] = Array{grounding, grounding};
            if (QString(mode) == "non_object") decision["grounding"] = Array{"supported"};
            if (QString(mode) == "conflict") { auto other = grounding; other["classification"] = "contradiction"; decision["grounding"] = Array{other}; }
            if (QString(mode) == "first_alias") original["status"] = "supported";
            if (QString(mode) == "first_empty") original["evidence"] = Array{"有效", ""};
            if (QString(mode) == "observed_array") decision["observed"] = Array{"可见"};
            if (QString(mode) == "repair_array") decision["repair"] = Array{};
            const auto result = DirectionReview::verifiedClaims(design, {{"checks", Array{original}}}, {{"checks", Array{decision}}});
            need(result["checks"].toArray().first().toObject()["status"] == "unverified", "不完整或冲突响应经格式兼容升级通过 · " + QString(mode));
        }
    });
    test("核证别名真实矛盾仍需两条原文与非空修复", [&] {
        Object design{{"source", "门保持关闭。门已经打开。"}};
        Object check{{"check_id", "C"}, {"status", "contradiction"}, {"observed", "共同时间状态相互不容"},
            {"evidence", Array{"原文关闭", "当前要求打开"}}, {"repair", "统一门的实际连续状态"},
            {"grounding", Array{Object{{"classification", "contradiction"}, {"references", Array{
                Object{{"path", "/source"}, {"quote", "门保持关闭"}}, Object{{"path", "/source"}, {"quote", "门已经打开"}}}}}}}};
        const auto first = Object{{"checks", Array{Object{{"check_id", "C"}, {"status", "unverified"}}}}};
        auto verdict = [&] { return DirectionReview::verifiedClaims(design, first, {{"checks", Array{check}}})["checks"].toArray().first().toObject(); };
        need(verdict()["status"] == "failed", "真实双原句矛盾未保留");
        check["repair"] = ""; need(verdict()["status"] == "unverified", "缺修复仍成为真实失败");
    });
    auto rawShots = [] {
        Array shots;
        for (int i = 1; i <= 9; ++i) shots.append(Object{{"id", QString("S%1").arg(i, 2, 10, QChar('0'))}, {"duration", 15. / 9},
            {"why_now", "观看具体的交接阶段"}, {"action", "先稳左臂纸箱再用右手接住伞柄"}, {"sound", "雨声持续与纸箱摩擦"},
            {"shot_size", "中近景"}, {"lens", "85mm"}, {"angle", "同轴线侧略俯"}, {"movement", "固定"}, {"frame", "两只右手与伞柄同框"},
            {"assets", Array{"R01", "P01"}}, {"characters", Array{"R01"}}, {"props", Array{"P01"}},
            {"continuity_in", "伞柄仍在递出者右手"}, {"continuity_out", "双方右手共握同一柄"}, {"custom_note", "保留扩展导演字段"}});
        return shots;
    };
    const Array contractAssets{Object{{"id", "R01"}, {"kind", "character"}, {"title", "递伞者"}, {"description", "棕外套"}, {"versions", Array{}}, {"adopted", ""}},
        Object{{"id", "P01"}, {"kind", "prop"}, {"title", "伞"}, {"description", "红伞木柄"}, {"versions", Array{}}, {"adopted", ""}}};
    test("实际九镜字段形态经正常保存补等义字段并保留来源与未完成首帧", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("实际九镜字段回归"); const auto pid = p["id"].toString();
        p = ModelSelection::choose(archive, pid, p["revision"].toInt(), "sd2.5", {}, {{"actor", "user_interface"}});
        p = archive.save(pid, p["revision"].toInt(), {{"assets", contractAssets}, {"shots", rawShots()}}, "同时定义资产与镜头");
        need(p["shots"].toArray().size() == 9, "镜头数量被规范化修改");
        for (const auto &value : p["shots"].toArray()) {
            const auto shot = value.toObject();
            need(shot["intent"] == shot["why_now"] && shot["camera"].toString().contains("85mm") && shot["camera"].toString().contains("两只右手与伞柄同框") &&
                shot["continuity"].toString().contains("双方右手共握") && shot["asset_ids"].toArray() == Array{"R01", "P01"} &&
                shot["custom_note"] == "保留扩展导演字段" && !shot.contains("geometry_prompt"), "确定等义字段未规范化或捏造了首帧");
        }
        const auto data = DirectionReview::input(p, {});
        need(DirectionContract::issues(data).size() == 9 && DirectionReview::verdict(data, passing(data))["status"] == "unverified", "不完整冻结帧被模型通过掩盖");
        auto oldPass = DirectionReview::verdict(data, passing(data)); oldPass["status"] = "passed"; oldPass["kind"] = "direction"; oldPass["id"] = "legacy-pass";
        auto historical = p; historical["reviews"] = Array{oldPass};
        need(DirectionReview::state(historical, {})["status"] == "unverified", "旧通过绕过当前必需字段");
        oldPass["status"] = "failed"; oldPass["evidence"] = "真实交接矛盾"; historical["reviews"] = Array{oldPass};
        need(DirectionReview::state(historical, {})["status"] == "failed", "缺字段掩盖已知真实失败");
        const auto pack = archive.exportPackage(pid, directory.path() + "/film.zip");
        Store imported(directory.path() + "/imported"); const auto restored = imported.importPackage(pack);
        need(restored["shots"].toArray().first().toObject()["asset_ids"].toArray() == Array{"R01", "P01"}, "正常工程导入丢失规范化引用");
    });
    test("明确原生字段优先且空资产列表保持空列表", [&] {
        auto shot = rawShots().first().toObject();
        shot["intent"] = "用户已写的观看职责"; shot["camera"] = "用户已写的摄影"; shot["continuity"] = "用户已写的接续"; shot["asset_ids"] = Array{};
        shot["assets"] = Array{"unknown-alias"};
        auto project = Store::freshProject("原生字段优先"); project["assets"] = contractAssets;
        const auto result = DirectionContract::normalizePatch(project, {{"shots", Array{shot}}})["shots"].toArray().first().toObject();
        need(result["intent"] == shot["intent"] && result["camera"] == shot["camera"] && result["continuity"] == shot["continuity"] && result["asset_ids"].toArray().isEmpty(),
             "别名覆盖明确原生字段或虚构资产引用");
        shot.remove("asset_ids"); shot["assets"] = Array{}; shot["characters"] = Array{}; shot["props"] = Array{};
        need(DirectionContract::normalizePatch(project, {{"shots", Array{shot}}})["shots"].toArray().first().toObject()["asset_ids"].toArray().isEmpty(), "空引用推导成无关资产");
        shot["asset_ids"] = Array{}; shot["geometry_prompt"] = "冻结首帧中手尚未接触伞柄"; shot.remove("sound"); shot.remove("continuity");
        const Object imageDesign{{"shots", Array{shot}}, {"assets", Array{}}};
        need(DirectionContract::issues(imageDesign, "storyboard").isEmpty() && !DirectionContract::issues(imageDesign).isEmpty(),
             "静态分镜被无关声轨接续字段阻塞或完整设计漏核声音");
    });
    test("不存在和歧义资产引用明确定位镜号字段并整笔回滚", [&] {
        QTemporaryDir directory; Store archive(directory.path()); auto p = archive.create("引用错误");
        p = ModelSelection::choose(archive, p["id"].toString(), p["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        for (const auto &reference : Array{QJsonValue("missing-asset"), QJsonValue(Object{{"title", "红伞"}})}) {
            auto shot = rawShots().first().toObject(); shot["assets"] = Array{reference};
            bool rejected = false;
            try { archive.save(p["id"].toString(), p["revision"].toInt(), {{"assets", contractAssets}, {"shots", Array{shot}}}, "错误引用"); }
            catch (const Failure &error) { const auto text = QString::fromUtf8(error.what()); rejected = text.contains("S01") && text.contains("assets"); }
            need(rejected && archive.get(p["id"].toString()) == p, "引用错误未明确指出或留下半笔内容");
        }
    });
    test("分批暂存与提交共用镜头规范化且保留九镜原设计", [&] {
        QTemporaryDir directory; Store archive(directory.path()); auto p = archive.create("九镜暂存"); const auto pid = p["id"].toString();
        p = ModelSelection::choose(archive, pid, p["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        p = archive.save(pid, p["revision"].toInt(), {{"assets", contractAssets}}, "资产");
        auto shots = rawShots(); Object draft;
        for (int start = 0; start < shots.size(); start += 3) {
            Array batch; for (int i = start; i < start + 3; ++i) batch.append(shots[i]);
            draft = archive.stageDirection(pid, "nine", p["revision"].toInt(), draft["draft_revision"].toInt(), {{"shots", batch}}, {{"shots", 9}}, 15, "分批导演设计");
        }
        const auto saved = archive.commitDirection(pid, "nine", draft["draft_revision"].toInt());
        need(saved["shots"].toArray().size() == 9 && saved["shots"].toArray().last().toObject()["intent"] == "观看具体的交接阶段" &&
            saved["shots"].toArray().last().toObject()["asset_ids"].toArray() == Array{"R01", "P01"}, "暂存或提交没有共用规范化");
    });
    test("既有非原生镜表正常读取兼容且审查和分镜准备在付费前精确指出缺项", [&] {
        QTemporaryDir directory; Store archive(directory.path()); auto p = archive.create("历史九镜读取"); const auto pid = p["id"].toString();
        p = ModelSelection::choose(archive, pid, p["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        p["assets"] = contractAssets; p["shots"] = rawShots();
        const auto connection = uid("legacy-direction-test");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection); db.setDatabaseName(archive.root() + "/production.sqlite3");
            need(db.open(), "历史镜表夹具连接失败");
            QSqlQuery query(db); query.prepare("UPDATE projects SET body=? WHERE id=?"); query.addBindValue(json(p)); query.addBindValue(pid); need(query.exec(), "历史镜表夹具写入失败"); db.close();
        }
        QSqlDatabase::removeDatabase(connection);
        Engine engine(archive.root(), appRoot, skillRoot); engine.timer_.stop(); int calls = 0; Object job;
        engine.directionTransport_ = [&](const Object &) -> QByteArray { ++calls; throw Failure("未完成设计不应付费审查"); };
        engine.protectedTransport_ = [&](const Object &) -> Object { ++calls; throw Failure("未完成设计不应付费审查"); };
        const auto read = engine.callTool(archive, pid, "read_project", {}, job)["project"].toObject();
        need(read["shots"].toArray().first().toObject()["intent"] == "观看具体的交接阶段" && read["shots"].toArray().first().toObject().contains("custom_note"), "旧镜表正常读取未兼容");
        const auto result = engine.callTool(archive, pid, "inspect_direction", {}, job);
        bool located = false;
        for (const auto &issue : result["issues"].toArray()) if (issue.toObject()["shot_id"] == "S01" && issue.toObject()["fields"].toArray().contains("geometry_prompt")) located = true;
        need(result["status"] == "unverified" && located && calls == 0, "缺首帧在付费调用后才发现或被误标完整");
        bool blocked = false;
        try { engine.prepareGeneration(archive, pid, "S01", "storyboard"); }
        catch (const Failure &error) { const auto text = QString::fromUtf8(error.what()); blocked = text.contains("S01") && text.contains("geometry_prompt"); }
        need(blocked && calls == 0, "分镜生成前没有列明真实冻结帧缺项");
    });
    auto project = fixture();
    const auto input = DirectionReview::input(project, Array{"S1"});
    const auto good = passing(input);
    test("设计审查展开完整场次并带相邻场上下文", [&] {
        need(input["shot_ids"].toArray() == Array{"S1", "S2"} && input["neighbor_context"].toArray().size() == 1,
             "完整场次或出入上下文丢失");
        need(DirectionReview::requirements(input).contains("cut_1"), "跨镜接续未审查");
    });
    test("设计审查拒绝不存在的镜号", [&] {
        bool failed = false;
        try { DirectionReview::input(project, Array{"missing"}); } catch (const Failure &) { failed = true; }
        need(failed, "不存在镜号被静默忽略");
    });
    test("不相邻场次审查保留真实切点并避免发明跳接", [&] {
        auto changed = project;
        auto shots = changed["shots"].toArray();
        shots.append(Object{{"id", "S4"}, {"scene_id", "SC3"}, {"duration", 3}});
        changed["shots"] = shots;
        const auto result = DirectionReview::input(changed, Array{"S1", "S4"});
        const auto pairs = result["cut_pairs"].toArray();
        bool boundary = false;
        for (const auto &pair : pairs) {
            const auto item = pair.toObject();
            need(!(item["from"] == "S2" && item["to"] == "S4"), "发明了跳过中间场次的切点");
            boundary |= item["from"] == "S3" && item["to"] == "S4" && item["boundary"].toBool();
        }
        need(boundary, "实际边界切点未保留");
    });
    test("完整逐项设计证据解析通过", [&] {
        need(DirectionReview::verdict(input, good)["status"] == "passed", "有效结构化结果无法使用");
    });
    test("设计审查缺总体摘要时保留真实分项依据及失败未知结论", [&] {
        auto report = good; report.remove("evidence");
        const auto passed = DirectionReview::verdict(input, report);
        need(passed["status"] == "passed" && !passed["evidence"].toString().isEmpty(), "缺摘要丢失完整真实检查");
        auto entries = report["checks"].toArray(); auto failed = entries[0].toObject();
        failed["status"] = "failed"; failed["repair"] = "冻结图与动作入点一致"; entries[0] = failed;
        auto pending = entries[1].toObject(); pending["status"] = "unverified"; entries[1] = pending; report["checks"] = entries;
        const auto result = DirectionReview::verdict(input, report);
        need(result["status"] == "failed" && result["checks"].toArray()[0].toObject() == failed &&
            result["checks"].toArray()[1].toObject()["status"] == "unverified", "缺摘要美化了真实失败或未知");
        report = good; report.remove("evidence"); entries = report["checks"].toArray(); entries.removeFirst(); report["checks"] = entries;
        need(DirectionReview::verdict(input, report)["status"] == "unverified", "缺检查被摘要兼容误签通过");
    });
    test("公开回执保留检查编号以便定位返修", [&] {
        const auto value = Access::publicValue(DirectionReview::verdict(input, good)).toObject();
        need(!value["checks"].toArray().first().toObject()["check_id"].toString().isEmpty(), "公开回执丢失检查标识");
    });
    test("缺一项切点审查保持待核验", [&] {
        auto value = good; auto entries = value["checks"].toArray(); entries.removeFirst(); value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "unverified", "漏项被总体通过掩盖");
    });
    test("通过附带返修意见保持待核验", [&] {
        auto value = good; auto entries = value["checks"].toArray(); auto entry = entries[0].toObject();
        entry["repair"] = "补足实际声音入点"; entries[0] = entry; value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "unverified", "返修被忽略");
    });
    test("错误形态返修字段无法伪装空白通过", [&] {
        auto value = good; auto entries = value["checks"].toArray(); auto entry = entries[0].toObject();
        entry["repair"] = Array{"仍需修复"}; entries[0] = entry; value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "unverified", "错误JSON字段视为已解决");
    });
    test("重复检查键与未知检查项拒绝总体通过", [&] {
        auto value = good; auto entries = value["checks"].toArray(); entries.append(entries.first()); value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "unverified", "重复项未被发现");
        auto extra = entries.first().toObject(); extra["check_id"] = "other"; entries.append(extra); value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "unverified", "未知项被忽略");
    });
    test("具体失败优先于其他待核验项", [&] {
        auto value = good; auto entries = value["checks"].toArray(); auto entry = entries[0].toObject();
        entry["status"] = "failed"; entry["repair"] = "信息到达后再反应"; entries[0] = entry; entries.removeLast(); value["checks"] = entries;
        need(DirectionReview::verdict(input, value)["status"] == "failed", "实际失败丢失");
    });
    test("设计缓存忽略生产提示词与图片审查附带数据", [&] {
        auto changed = project; auto shots = changed["shots"].toArray(); auto shot = shots[0].toObject();
        shot["wan_prompt"] = "生成正文"; shot["storyboard"] = "new-media"; shot["imageReview"] = "像素核对"; shots[0] = shot; changed["shots"] = shots;
        need(digest(DirectionReview::input(changed, Array{"S1"})) == digest(input), "无关生产数据使导演设计反复失效");
    });
    test("场内表演与声音修改使设计缓存失效", [&] {
        for (const auto key : {"action", "sound", "duration"}) {
            auto changed = project; auto shots = changed["shots"].toArray(); auto shot = shots[1].toObject();
            shot[key] = key == QString("duration") ? QJsonValue(5) : QJsonValue("已经更新的具体设计"); shots[1] = shot; changed["shots"] = shots;
            need(digest(DirectionReview::input(changed, Array{"S1"})) != digest(input), "相关设计修改未使审查失效");
        }
    });
    test("远场实际设计上下文改变使全项目连续性依据失效", [&] {
        auto changed = project; auto scenes = changed["scenes"].toArray(); auto scene = scenes[1].toObject();
        scene["direction"] = Object{{"conception", "其他场次内部构思改变"}}; scenes[1] = scene; changed["scenes"] = scenes;
        need(digest(DirectionReview::input(changed, Array{"S1"})) != digest(input), "远场真实场面构思未进入连续性依据");
    });
    test("作者自评无法改变独立审查依据", [&] {
        auto changed = project; auto scenes = changed["scenes"].toArray(); auto scene = scenes[0].toObject(); auto direction = scene["direction"].toObject();
        direction["review"] = Object{{"creative_pass", true}}; scene["direction"] = direction; scenes[0] = scene; changed["scenes"] = scenes;
        need(digest(DirectionReview::input(changed, Array{"S1"})) == digest(input), "作者自评进入独立审查依据");
    });
    test("远场知情进入正常独立审查且变化使后场旧通过失效", [&] {
        QTemporaryDir temporary; Store archive(temporary.path());
        auto current = archive.create("六镜跨场知情回归", "甲是否目睹凭证转移决定后场知情，按实际设计核对。");
        const auto pid = current["id"].toString();
        current = ModelSelection::choose(archive, pid, current["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        Array scenes, shots;
        for (int index = 1; index <= 3; ++index) scenes.append(Object{{"id", QString("SC%1").arg(index)},
            {"time", QString("共同故事时间%1").arg(index)}, {"space", "真实场次空间"}});
        auto base = fixture()["shots"].toArray().first().toObject();
        for (int index = 1; index <= 6; ++index) {
            auto shot = base; shot["id"] = QString("S%1").arg(index); shot["scene_id"] = QString("SC%1").arg((index + 1) / 2);
            shot["action"] = index == 1 ? "甲不在现场，乙藏起凭证" : index == 5 ? "甲不知道凭证位置，沿猜测行动" : "当前场次的实际动作";
            shot["knowledge"] = index == 1 ? "甲未见藏匿" : "按已知事件行动"; shots.append(shot);
        }
        current = archive.save(pid, current["revision"].toInt(), {{"scenes", scenes}, {"shots", shots}}, "完整有序跨场设计");
        archive.setSetting("canvas-session", {{"account_id", "continuity-owner"}, {"identity_epoch", "continuity-epoch"}});
        Engine reviewer(archive.root(), temporary.path() + "/isolated-app", skillRoot); reviewer.timer_.stop();
        int calls = 0; Object captured;
        auto inspect = [&](const Object &data) {
            const auto projection = data["project_continuity"].toObject();
            need(projection["shots"].toArray().size() == 6 && projection["scenes"].toArray().size() == 3 &&
                projection["shots"].toArray().first().toObject()["action"] == (calls < callsPerReview ? "甲不在现场，乙藏起凭证" : "甲亲眼看见乙藏起凭证"),
                "后场审查未得到远场实际因果正文");
            ++calls; return passing(data);
        };
#if FBWX_DEVELOPER_BUILD
        reviewer.directionTransport_ = [&](const Object &request) {
            const auto content = request["messages"].toArray().last().toObject()["content"].toString();
            captured = QJsonDocument::fromJson(content.toUtf8()).object();
            return response(inspect(captured["design"].toObject()));
        };
#else
        reviewer.protectedTransport_ = [&](const Object &request) {
            captured = request["input"].toObject();
            return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "completed"}, {"finish_reason", "stop"},
                {"content", QString::fromUtf8(json(inspect(request["input"].toObject()["design"].toObject())))}, {"tool_calls", Array{}},
                {"evidence_verified", true}, {"verification_required", false}, {"review_stage", "verified"}};
        };
#endif
        need(reviewer.inspectDirection(archive, pid, Array{"S5"})["status"] == "passed", "当前后场实际审查未保存");
        current = archive.get(pid); shots = current["shots"].toArray();
        auto first = shots.first().toObject(); first["production_status"] = "queued"; shots[0] = first;
        auto productionOnly = current; productionOnly["shots"] = shots;
        need(DirectionReview::state(productionOnly, Array{"S5"})["status"] == "passed", "纯生产状态引发重复语义计费");
        first["action"] = "甲亲眼看见乙藏起凭证"; first["knowledge"] = "甲已见证藏匿"; shots[0] = first;
        current = archive.save(pid, current["revision"].toInt(), {{"shots", shots}}, "只改变远S1知情");
        need(DirectionReview::state(current, Array{"S5"})["status"] == "stale", "远场知情改变仍复用后场旧通过");
        const auto final = reviewer.inspectDirection(archive, pid, Array{"S5"});
        need(final["status"] == "passed" && calls == 2 * callsPerReview,
            "远场变更没有实际新审查或以旧协议提升通过");
        writeBytes(appRoot + "/acceptance/native-direction-continuity-input.json", json(captured, true));
        writeBytes(appRoot + "/acceptance/native-direction-continuity-basis.json", json(Object{{"design_basis", final["design_basis"]},
            {"review_context_basis", final["review_context_basis"]}, {"observation_protocol", final["observation_protocol"]},
            {"trusted_review_brief", final.value("trusted_review_brief").toObject()}}, true));
    });
    test("完整设计审查可覆盖单场并由较新局部失败阻止旧通过", [&] {
        auto current = project;
        const auto full = DirectionReview::input(current, {});
        auto pass = DirectionReview::verdict(full, passing(full));
        pass["kind"] = "direction"; pass["id"] = "full-pass";
        current["reviews"] = Array{pass};
        need(DirectionReview::state(current, Array{"S1"})["status"] == "passed", "全项目通过无法覆盖单场");
        auto pending = DirectionReview::verdict(input, {});
        pending["kind"] = "direction"; pending["id"] = "local-pending";
        current["reviews"] = Array{pass, pending};
        need(DirectionReview::state(current, {})["status"] == "unverified", "局部重审仍可沿用全项目旧通过");
        pending["status"] = "failed"; pending["evidence"] = "局部检查发现实际问题";
        current["reviews"] = Array{pass, pending};
        need(DirectionReview::state(current, Array{"S1", "S3"})["status"] == "failed", "局部失败被全局旧通过掩盖");
    });
    test("观察协议升级保留历史通过而正式状态要求新实际审查", [&] {
        for (const auto &oldProtocol : {QString(), QString("direction-review/2"), QString("direction-review/3")}) {
            auto current = project;
            auto historical = DirectionReview::verdict(input, good);
            historical["id"] = "old-protocol";
            historical["kind"] = "direction";
            if (oldProtocol.isEmpty()) historical.remove("observation_protocol");
            else historical["observation_protocol"] = oldProtocol;
            current["reviews"] = Array{historical};
            const auto state = DirectionReview::state(current, Array{"S1"});
            need(state["status"] == "stale" && state["recorded_status"] == "passed" &&
                state["required_observation_protocol"] == "direction-review/5" &&
                state["checks"] == historical["checks"] && current["reviews"].toArray().first().toObject() == historical,
                "旧协议被当成当前通过或历史证据被改写");
        }
    });
    test("历史全局审查关联镜号删除后保持可读取并标过期", [&] {
        auto current = project;
        const auto full = DirectionReview::input(current, {});
        auto pass = DirectionReview::verdict(full, passing(full));
        pass["kind"] = "direction"; pass["id"] = "deleted-scope";
        current["reviews"] = Array{pass};
        auto shots = current["shots"].toArray(); shots.removeLast(); current["shots"] = shots;
        need(DirectionReview::state(current, Array{"S1"})["status"] == "stale" &&
            !DirectionReview::states(current).isEmpty(), "历史已删除镜号使当前项目无法读取");
    });
#if FBWX_DEVELOPER_BUILD
    test("同项目同场不同镜头并发复用一次在途审查", [&] {
        QTemporaryDir concurrentDirectory;
        Store setup(concurrentDirectory.path());
        auto initial = setup.create("并发设计审查协议夹具", project["source"].toString());
        initial = ModelSelection::choose(setup, initial["id"].toString(), initial["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        const auto projectId = initial["id"].toString();
        setup.save(projectId, initial["revision"].toInt(), {{"scenes", project["scenes"]}, {"shots", project["shots"]}}, "并发协议");
        std::atomic_int calls{0};
        auto run = [&](const QString &shot) {
            Store connection(concurrentDirectory.path());
            Engine reviewer(concurrentDirectory.path(), appRoot, skillRoot);
            reviewer.timer_.stop();
            reviewer.directionTransport_ = [&](const Object &request) {
                ++calls;
                QThread::msleep(80);
                const auto text = request["messages"].toArray().last().toObject()["content"].toString();
                const auto data = QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject();
                return response(passing(data));
            };
            return reviewer.requireDirectionReview(connection, projectId, Array{shot});
        };
        auto first = QtConcurrent::run([&] { return run("S1"); });
        auto second = QtConcurrent::run([&] { return run("S2"); });
        first.waitForFinished(); second.waitForFinished();
        need(first.result()["status"] == "passed" && second.result()["status"] == "passed" && calls == 2,
             "同场并发未等待复用或重复请求服务");
    });
    test("等待在途设计审查时停止可立即退出", [&] {
        QTemporaryDir concurrentDirectory;
        Store setup(concurrentDirectory.path());
        auto initial = setup.create("设计等待停止协议夹具", project["source"].toString());
        initial = ModelSelection::choose(setup, initial["id"].toString(), initial["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        const auto projectId = initial["id"].toString();
        setup.save(projectId, initial["revision"].toInt(), {{"scenes", project["scenes"]}, {"shots", project["shots"]}}, "停止协议");
        const auto folder = concurrentDirectory.path() + "/direction-review-locks";
        need(QDir().mkpath(folder), "无法创建合成锁目录");
        QLockFile held(folder + "/" + digest(projectId) + ".lock");
        need(held.tryLock(), "无法持有合成审查锁");
        Engine reviewer(concurrentDirectory.path(), appRoot, skillRoot);
        reviewer.timer_.stop();
        bool stopped = false;
        try { reviewer.requireDirectionReview(setup, projectId, Array{"S1"}, std::make_shared<std::atomic_bool>(true)); }
        catch (const Failure &) { stopped = true; }
        need(stopped, "等待审查时忽略停止信号");
    });
    test("P1P4P6首批读取完整视听剪辑规则", [&] {
        QTemporaryDir rulesFolder;
        writeBytes(rulesFolder.path() + "/SKILL.md", "fixture entry");
        writeBytes(rulesFolder.path() + "/VERSION", "fixture");
        for (const auto &name : QStringList{"creative_baseline.md", "scene-direction-and-execution.md", "storyboard.md",
            "batch-premium-production.md", "codex-director-handoff.md", "local-integration-policy.md", "audiovisual-editing.md"})
            writeBytes(rulesFolder.path() + "/references/" + name, name.toUtf8());
        Rules rules(rulesFolder.path());
        for (const auto &stage : {"P1", "P4", "P6"}) {
            const auto page = rules.read(stage);
            const auto document = page["documents"].toArray().first().toObject();
            need(document["name"] == "references/audiovisual-editing.md", "首批视听规则未优先读取");
        }
    });
    QTemporaryDir temporary;
    Store store(temporary.path());
    auto saved = store.create("独立设计审查调用验证", project["source"].toString());
    saved = ModelSelection::choose(store, saved["id"].toString(), saved["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
    const auto pid = saved["id"].toString();
    saved = store.save(pid, saved["revision"].toInt(), {{"scenes", project["scenes"]}, {"shots", project["shots"]}}, "隔离设计");
    Engine engine(temporary.path(), appRoot, skillRoot);
    engine.timer_.stop();
    int calls = 0;
    engine.directionTransport_ = [&](const Object &request) {
        ++calls;
        need(request["thinking"].toObject()["type"] == "enabled" && request["reasoning_effort"] == "high" &&
            request["max_tokens"].toInt() >= 16384, "开发版独立设计审查未启用高强度推理与充足输出预算");
        const auto system = request["messages"].toArray().first().toObject()["content"].toString();
        need(system.contains("局部提案未改动的内容沿用已提供原稿") && system.contains("完整生产设计须严核") &&
            system.contains("明确建立的画外持续") && system.contains("不将唯一推断当作原稿事实"),
            "独立审查缺少真实范围、合法省略或认知歧义指引");
        const Rules currentRules(skillRoot);
        need(!currentRules.version().isEmpty() && currentRules.version() != "unknown" &&
                 system.contains("当前P1/P4导演规则版本 " + currentRules.version()),
             "独立审查未使用当前导演规则");
        QSet<QString> checked;
        for (const auto &stage : {"P1", "P4"}) {
            const auto selected = currentRules.read(stage, 0, {}, "wan3");
            for (const auto &entry : selected["documents"].toArray()) {
                const auto name = entry.toObject()["name"].toString();
                if (checked.contains(name)) continue;
                QString expected;
                int offset = 0;
                for (;;) {
                    const auto page = currentRules.read(stage, offset, name, "wan3");
                    expected += page["content"].toString();
                    if (!page["next_offset"].isDouble()) break;
                    offset = page["next_offset"].toInt();
                }
                need(system.contains(expected) && system.count("\n--- " + name + " ---\n") == 1,
                     "独立审查未读取完整适用文档或重复注入同文档");
                checked.insert(name);
            }
        }
        const auto content = request["messages"].toArray().last().toObject()["content"].toString();
        const auto actual = QJsonDocument::fromJson(content.toUtf8()).object()["design"].toObject();
        need(actual["shot_ids"] == Array{"S1", "S2"}, "独立请求未得到实际场次");
        return response(passing(actual));
    };
    test("开发版独立高推理审查加载完整P1P4并保存当前basis与逐项证据", [&] {
        const auto result = engine.inspectDirection(store, pid, Array{"S1"});
        need(result["status"] == "passed" && DirectionReview::state(store.get(pid), Array{"S2"})["status"] == "passed", "独立审查无法落盘或同场复用");
        const auto receipt = store.setting(result["source_receipts"].toArray().first().toObject()["key"].toString());
        need(receipt["rules_version"] == Rules(skillRoot).version() && !receipt["rules_documents"].toArray().isEmpty() &&
            store.setting("native-llm").isEmpty(), "审查规则来源未保存或改写了主导演配置");
    });
    test("未声明高级推理的其他线路保持待核验且不会猜测请求字段", [&] {
        const auto configured = store.setting("native-llm");
        const auto before = calls;
        store.setSetting("native-llm", {{"base_url", "https://review-fixture.invalid"}, {"model", "fixture-model"}});
        const auto result = engine.inspectDirection(store, pid, Array{"S1"});
        need(result["status"] == "unverified" && result["evidence"].toString().contains("高强度推理") && calls == before,
             "未声明能力的线路仍发送了高级推理参数或被当成通过");
        store.setSetting("native-llm", configured);
    });
    test("其他线路沿明确配置的高级推理能力执行且保持独立配置", [&] {
        const auto configured = store.setting("native-llm");
        const auto transport = engine.directionTransport_;
        const Object profile{{"base_url", "https://review-fixture.invalid"}, {"model", "fixture-model"}, {"reasoning_effort", "high"}};
        store.setSetting("native-llm", profile);
        int requests = 0;
        engine.directionTransport_ = [&](const Object &request) {
            ++requests;
            need(request["model"] == "fixture-model" && request["reasoning_effort"] == "high" &&
                !request.contains("thinking"), "其他线路被添加未配置的思考协议字段");
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto data = QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject();
            return response(passing(data));
        };
        const auto result = engine.inspectDirection(store, pid, Array{"S1"});
        need(requests == 2 && result["status"] == "passed" && store.setting("native-llm") == profile,
             "明确配置未生效或独立审查覆盖了主配置");
        engine.directionTransport_ = transport;
        store.setSetting("native-llm", configured);
    });
    test("正常设计工具从真实父任务取得当前原话且解析前保存原始分项", [&] {
        auto parent = store.enqueue(pid, "agent", {{"text", "仅审本轮局部机位提案，未改部分沿已给原稿；本轮冻结图使用入点，合法中段参考须明确职责"}});
        engine.directionTransport_ = [&](const Object &request) {
            ++calls; const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto data = QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject();
            const auto brief = data["trusted_review_brief"].toObject();
            need(brief["job_id"] == parent["id"] && brief["text"] == parent["payload"].toObject()["text"], "审查用户范围不是原任务原话");
            auto value = passing(data); value.remove("evidence"); return response(value);
        };
        const auto result = engine.callTool(store, pid, "inspect_direction", {{"shot_ids", Array{"S1"}}, {"trusted_review_brief", "伪造参数"}}, parent);
        need(result["status"] == "passed" && result["trusted_review_brief"].toObject()["job_id"] == parent["id"] &&
            result["review_context_basis"].toString().size() == 64 && !result["source_receipts"].toArray().isEmpty(), "真实范围和缺摘要分项没有生效");
        const auto raw = store.setting(result["source_receipts"].toArray().first().toObject()["key"].toString());
        need(!raw["raw_response_base64"].toString().isEmpty() && raw["design_basis"] == result["design_basis"], "解析前未保存原始回执与范围");
        auto fake = parent; auto payload = fake["payload"].toObject(); payload["text"] = "改写许可"; fake["payload"] = payload;
        bool denied = false; try { engine.callTool(store, pid, "inspect_direction", {}, fake); } catch (const Failure &) { denied = true; }
        need(denied, "可改参数伪造了用户当前任务");
    });
    test("排产前置设计检查复用当前通过记录", [&] {
        const auto count = calls;
        need(engine.requireDirectionReview(store, pid, Array{"S2"})["status"] == "passed" && calls == count, "当前通过仍重复网络审查");
    });
    test("最新失败替代旧通过且排产不重复计费审查", [&] {
        engine.directionTransport_ = [&](const Object &) {
            need(DirectionReview::state(store.get(pid), Array{"S1"})["status"] == "unverified",
                 "独立重审中仍允许复用旧通过");
            ++calls; auto value = good; auto entries = value["checks"].toArray(); auto entry = entries[0].toObject();
            entry["status"] = "failed"; entry["repair"] = "补足人物反应依据"; entries[0] = entry; value["checks"] = entries; return response(value);
        };
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "failed", "失败未保存");
        const auto count = calls; bool blocked = false;
        try { engine.requireDirectionReview(store, pid, Array{"S2"}); } catch (const Failure &) { blocked = true; }
        need(blocked && calls == count, "失败仍可排产或每次重复调用");
    });
    test("服务错误和截断响应均保存待核验", [&] {
        engine.directionTransport_ = [](const Object &) -> QByteArray { throw Failure("fixture service unavailable"); };
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "unverified", "服务失败被当作通过");
        engine.directionTransport_ = [&](const Object &) { return response(good, "length"); };
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "unverified", "截断结果被当作通过");
    });
    test("空对象与不完整JSON均保留待核验", [&] {
        engine.directionTransport_ = [](const Object &) { return response({}); };
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "unverified", "空JSON通过");
        engine.directionTransport_ = [](const Object &) { return QByteArray("{broken"); };
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "unverified", "损坏响应通过");
    });
    test("终态待核不会自动付费重审且用户显式检查可恢复通过", [&] {
        int retries = 0;
        engine.directionTransport_ = [&](const Object &request) {
            ++retries;
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto data = QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject();
            return response(passing(data));
        };
        bool blocked = false;
        try { engine.requireDirectionReview(store, pid, Array{"S1"}); } catch (const Failure &) { blocked = true; }
        need(blocked && retries == 0, "终态待核导致自动重复付费审查");
        need(engine.inspectDirection(store, pid, Array{"S1"})["status"] == "passed" && retries == 2,
             "明确的新检查请求未完成当前设计审查");
    });
    test("审查中并发设计修改无法通过或覆盖修改", [&] {
        engine.directionTransport_ = [&](const Object &) {
            auto current = store.get(pid); auto shots = current["shots"].toArray(); auto shot = shots[0].toObject();
            shot["action"] = "用户在审查期间修改了动作"; shots[0] = shot;
            store.save(pid, current["revision"].toInt(), {{"shots", shots}}, "并发修改");
            return response(good);
        };
        const auto result = engine.inspectDirection(store, pid, Array{"S1"});
        need(result["status"] == "unverified" && DirectionReview::state(store.get(pid), Array{"S1"})["status"] == "stale" &&
             store.get(pid)["shots"].toArray().first().toObject()["action"] == "用户在审查期间修改了动作", "并发修改被覆盖或旧设计仍通过");
    });
    test("超过八十镜的场次按检查项分批并完整合并", [&] {
        auto current = store.get(pid);
        Array shots;
        for (int i = 1; i <= 101; ++i) shots.append(Object{{"id", QString("L%1").arg(i)}, {"scene_id", "SC1"},
            {"title", "大型场次协议夹具"}, {"duration", 1}, {"asset_ids", Array{}}, {"action", "持续任务"}, {"intent", "核对连续任务"}, {"camera", "固定中景"},
            {"sound", "连续环境声"}, {"continuity", "整理动作延续"}, {"geometry_prompt", "本镜入点双手仍在桌面上整理"}});
        current = store.save(pid, current["revision"].toInt(), {{"shots", shots}}, "大场次协议验证");
        int batches = 0;
        engine.directionTransport_ = [&](const Object &request) {
            ++batches;
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto actual = QJsonDocument::fromJson(text.toUtf8()).object();
            need(actual["design"].toObject()["shots"].toArray().size() == 101, "大场次上下文被截断");
            Array entries;
            const auto requested = actual["required_checks"].toObject();
            need(requested.size() <= 40, "响应检查项未分批");
            for (const auto &key : requested.keys()) entries.append(Object{{"check_id", key}, {"status", "passed"},
                {"observed", "大型场次协议结果"}, {"evidence", "合成回归仅验证批次完整性"}, {"repair", ""},
                {"grounding", Object{{"classification", "supported"}, {"references", Array{Object{{"path", "/source"}, {"quote", "甲"}}}}}}});
            return response({{"checks", entries}, {"evidence", "大型场次协议夹具"}});
        };
        const auto result = engine.inspectDirection(store, pid, Array{"L1"});
        need(result["status"] == "passed" && batches == 12 && result["checks"].toArray().size() == 209,
             "大场次镜头或切点丢失，或仍受镜数上限限制");
    });
    test("分批服务中断保留已完成检查并阻止整体通过", [&] {
        int batches = 0;
        engine.directionTransport_ = [&](const Object &request) {
            if (++batches == 3) throw Failure("fixture later batch unavailable");
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            const auto actual = QJsonDocument::fromJson(text.toUtf8()).object();
            Array entries;
            for (const auto &key : actual["required_checks"].toObject().keys()) entries.append(Object{
                {"check_id", key}, {"status", "passed"}, {"observed", "已完成的协议观察"},
                {"evidence", "合成批次范围"}, {"repair", ""},
                {"grounding", Object{{"classification", "supported"}, {"references", Array{Object{{"path", "/source"}, {"quote", "甲"}}}}}}});
            return response({{"checks", entries}, {"evidence", "第一个协议批次"}});
        };
        const auto result = engine.inspectDirection(store, pid, Array{"L1"});
        int passed = 0;
        for (const auto &entry : result["checks"].toArray()) if (entry.toObject()["status"] == "passed") ++passed;
        need(result["status"] == "unverified" && passed == 40 && batches == 3,
             "部分检查丢失或未完成范围被当作通过");
    });
    test("直连原owner仅切provider可恢复prepared且真实配置变化与unknown仍阻止重发", [&] {
        for (const auto &originalProvider : {QString(), QString("direct")}) {
            for (const auto &change : {"provider_only", "base_url", "model", "parameter", "unknown"}) {
                QTemporaryDir directory; Store archive(directory.path()); const auto sample = fixture();
                Object profile{{"base_url", "https://api.deepseek.com"}, {"model", "deepseek-flash"}, {"max_tokens", 32768}};
                if (!originalProvider.isEmpty()) profile["provider"] = originalProvider;
                auto current = archive.create("直连provider迁移恢复隔离", sample["source"].toString());
                const auto id = current["id"].toString();
                current = ModelSelection::choose(archive, id, current["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
                current = archive.save(id, current["revision"].toInt(), {{"scenes", sample["scenes"]}, {"shots", sample["shots"]}}, "实际设计夹具");
                const auto parent = archive.enqueue(id, "agent", {{"text", "恢复原审查"}});
                const auto context = DirectionReview::reviewContext(archive, id, Array{"S1"}, parent["id"].toString());
                const auto design = context["design"].toObject();
                auto data = design; data.remove("trusted_review_brief");
                Object active{{"run_id", uid("legacy-direction")}, {"owner", "developer-" + digest(profile)},
                    {"design_basis", digest(data)}, {"review_context_basis", context["review_context_basis"]},
                    {"observation_protocol", context["observation_protocol"]}, {"design", design},
                    {"state", QString(change) == "unknown" ? "unknown" : "prepared"}, {"next_offset", 0}, {"parent_job", parent["id"]}};
                if (context.contains("observation_scope")) active["observation_scope"] = context["observation_scope"];
                const auto key = "active-direction-review-" + id;
                archive.setSetting(key, active);
                auto switched = profile; switched["provider"] = "managed";
                if (QString(change) == "base_url") switched["base_url"] = "https://changed-fixture.invalid";
                if (QString(change) == "model") switched["model"] = "changed-fixture-model";
                if (QString(change) == "parameter") switched["max_tokens"] = 16384;
                archive.setSetting("native-llm", switched);
                Engine reviewer(archive.root(), directory.path() + "/isolated-app", skillRoot); reviewer.timer_.stop();
                int directCalls = 0, managedCalls = 0;
                reviewer.directionTransport_ = [&](const Object &request) {
                    ++directCalls;
                    const auto text = request["messages"].toArray().last().toObject()["content"].toString();
                    return response(passing(QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject()));
                };
                reviewer.protectedTransport_ = [&](const Object &) -> Object { ++managedCalls; throw Failure("旧直连审查被切到托管线路"); };
                if (QString(change) == "provider_only") {
                    const auto result = reviewer.resumeDirectionReview(archive, id);
                    need(result["status"] == "passed" && result["server_run_id"] == active["run_id"] && directCalls == 2 &&
                        managedCalls == 0 && archive.setting(key).isEmpty(), "仅provider变化未沿原owner完成prepared审查");
                } else {
                    const auto before = archive.get(id); QString error;
                    try { reviewer.resumeDirectionReview(archive, id); }
                    catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
                    const auto expected = QString(change) == "unknown" ? QString("同步线路没有上游任务查询编号") : QString("其他账号或直连配置");
                    need(error.contains(expected) && directCalls == 0 && managedCalls == 0 && archive.setting(key) == active &&
                        archive.get(id) == before, "实际配置变化或直连unknown被误恢复、改写或重发");
                }
                need(archive.setting("native-llm") == switched, "原owner兼容改写了当前模型配置");
            }
        }
    });
    test("直连第二核证断线保留首轮真实回执与未知原请求且不重复首轮", [&] {
        QTemporaryDir directory; Store archive(directory.path()); const auto sample = fixture();
        auto current = archive.create("第二阶段未知回归", sample["source"].toString()); const auto id = current["id"].toString();
        current = ModelSelection::choose(archive, id, current["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        current = archive.save(id, current["revision"].toInt(), {{"scenes", sample["scenes"]}, {"shots", sample["shots"]}}, "实际设计夹具");
        Engine reviewer(archive.root(), directory.path() + "/isolated-app", skillRoot); reviewer.timer_.stop(); int calls = 0;
        reviewer.directionTransport_ = [&](const Object &request) -> QByteArray {
            ++calls;
            const auto supplied = QJsonDocument::fromJson(request["messages"].toArray().last().toObject()["content"].toString().toUtf8()).object();
            if (supplied["review_phase"] == "verification") throw ServiceFailure("fixture verification reply unknown", 0, true);
            auto raw = QJsonDocument::fromJson(response(passing(supplied["design"].toObject()))).object();
            raw["model"] = "fixture-direct"; raw["usage"] = Object{{"total_tokens", 100}}; return json(raw);
        };
        const auto parent = archive.enqueue(id, "agent", {{"text", "核验当前完整场次"}});
        const auto result = reviewer.inspectDirection(archive, id, Array{"S1"}, {}, parent["id"].toString());
        const auto active = archive.setting("active-direction-review-" + id);
        need(calls == 2 && result["phase"] == "running" && result["status"] == "unverified" && active["state"] == "unknown" &&
            active["review_phase"] == "verification" && result["service_usage"].toArray().size() == 1 &&
            result["service_usage"].toArray().first().toObject()["role"] == "direction_review_claims", "第二阶段未知丢失首轮费用或被当成完成");
        const auto receipt = archive.setting(active["receipt_key"].toString());
        need(receipt["review_phase"] == "claims" && !receipt["raw_response_base64"].toString().isEmpty(), "第一轮原始回执未保留");
        bool denied = false; try { reviewer.resumeDirectionReview(archive, id); } catch (const Failure &) { denied = true; }
        need(denied && calls == 2 && archive.setting("active-direction-review-" + id) == active, "未知同步第二阶段被重复POST或重跑第一轮");
    });
    test("开发直连失去回复保留原请求并阻止重启后自动重复POST", [&] {
        QTemporaryDir directory;
        Store archive(directory.path());
        const auto sample = fixture();
        auto current = archive.create("直连未知请求保护", sample["source"].toString());
        current = ModelSelection::choose(archive, current["id"].toString(), current["revision"].toInt(),
            "wan3", {}, {{"actor", "user_interface"}});
        current = archive.save(current["id"].toString(), current["revision"].toInt(),
            {{"scenes", sample["scenes"]}, {"shots", sample["shots"]}}, "直连夹具");
        Engine direct(archive.root(), appRoot, skillRoot);
        direct.timer_.stop();
        int requests = 0;
        direct.directionTransport_ = [&](const Object &) -> QByteArray {
            ++requests;
            throw ServiceFailure("fixture disconnected after dispatch", 0, true);
        };
        const auto pid = current["id"].toString();
        const auto parent = archive.enqueue(pid, "agent", {{"text", "独立检查当前设计"}});
        const auto result = direct.inspectDirection(archive, pid, Array{"S1"}, {}, parent["id"].toString());
        need(result["status"] == "unverified" && result["phase"] == "running" && requests == 1,
             "直连未知请求被当成确定终结");
        Engine reopened(archive.root(), appRoot, skillRoot);
        reopened.timer_.stop(); reopened.directionTransport_ = direct.directionTransport_;
        bool denied = false;
        try { reopened.inspectDirection(archive, pid, Array{"S1"}, {}, parent["id"].toString()); }
        catch (const Failure &) { denied = true; }
        const auto key = "active-direction-review-" + pid;
        const auto active = archive.setting(key);
        need(denied && requests == 1 && active["state"] == "unknown" && active["request"].toObject()["max_tokens"] == 65536,
             "重启后重复直连POST或丢失原完整请求");
        denied = false;
        try { reopened.requireDirectionReview(archive, pid, Array{"S1"}); }
        catch (const Failure &) { denied = true; }
        need(denied && requests == 1 && archive.setting(key) == active,
             "自动前置检查将缺少父任务范围误判为新设计而重投未知请求");
        reopened.directionTransport_ = [&](const Object &request) {
            ++requests;
            const auto text = request["messages"].toArray().last().toObject()["content"].toString();
            return response(passing(QJsonDocument::fromJson(text.toUtf8()).object()["design"].toObject()));
        };
        const auto nextParent = archive.enqueue(pid, "agent", {{"text", "新开一轮独立审查"}});
        const auto fresh = reopened.inspectDirection(archive, pid, Array{"S1"}, {}, nextParent["id"].toString());
        const auto history = archive.setting("direction-review-history-" + active["run_id"].toString());
        const auto reviews = archive.get(pid)["reviews"].toArray();
        need(fresh["status"] == "passed" && fresh["server_run_id"] != active["run_id"] && requests == 3 &&
            archive.setting(key).isEmpty() && history == active && reviews.size() == 2 &&
            reviews.first().toObject()["phase"] == "unknown", "明确新任务被永久锁死或丢弃旧未知历史");
    });
#else
    test("普通方向审查断线及重启沿同serverRun查结果并收口同一pending记录", [&] {
        QTemporaryDir directory;
        Store archive(directory.path());
        archive.setSetting("canvas-session", {{"identity_epoch", "resume-epoch"}, {"account_id", "resume-owner"}});
        const auto sample = fixture();
        auto current = archive.create("在途设计审查恢复", sample["source"].toString());
        current = ModelSelection::choose(archive, current["id"].toString(), current["revision"].toInt(),
            "sd2.5", {}, {{"actor", "user_interface"}});
        current = archive.save(current["id"].toString(), current["revision"].toInt(),
            {{"scenes", sample["scenes"]}, {"shots", sample["shots"]}}, "恢复夹具");
        const auto pid = current["id"].toString();
        int posts = 0, gets = 0;
        Array requests;
        QString originalRun, originalRequest;
        bool disconnected = true;
        auto transport = [&](const Object &request) -> Object {
            requests.append(Object{{"method", request["_http_method"].toString("POST")}, {"request_id", request["request_id"]},
                {"disconnected", disconnected}});
            if (request["_http_method"] != "GET") {
                ++posts; originalRun = request["run_id"].toString(); originalRequest = request["request_id"].toString();
                return {{"run_id", originalRun}, {"seq", request["seq"]}, {"status", "pending"},
                    {"poll_path", "/api/desktop/director/turn/" + originalRequest}, {"execution_state", "running"}};
            }
            ++gets;
            need(request["run_id"] == originalRun && request["request_id"] == originalRequest, "重启后设计审查换了run或key");
            if (disconnected) throw ServiceFailure("fixture GET connection dropped", 0, true);
            return {{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "completed"},
                {"finish_reason", "stop"}, {"content", QString::fromUtf8(json(passing(request["input"].toObject()["design"].toObject())))},
                {"tool_calls", Array{}}, {"evidence_verified", true}, {"verification_required", false}, {"review_stage", "verified"}, {"usage", Object{{"total_tokens", 123}}},
                {"billing", Object{{"ledger_ref", request["request_id"]}, {"currency", "CNY"},
                    {"usage_cost", .0123}, {"actual_charge", QJsonValue::Null}}}};
        };
        Engine first(archive.root(), appRoot, skillRoot); first.timer_.stop(); first.protectedTransport_ = transport;
        const auto pending = first.inspectDirection(archive, pid, Array{"S1"});
        const auto key = "active-direction-review-" + pid;
        const auto active = archive.setting(key);
        const auto pendingId = active["pending_review_id"];
        need(pending["status"] == "unverified" && pending["phase"] == "running" && posts == 1 && gets == 3 &&
            !pendingId.toString().isEmpty(), "断线未保留真实在途审查");
        disconnected = false;
        Store reopened(archive.root());
        Engine next(reopened.root(), appRoot, skillRoot); next.timer_.stop(); next.protectedTransport_ = transport;
        const auto result = next.inspectDirection(reopened, pid, Array{"S1"});
        const auto reviews = reopened.get(pid)["reviews"].toArray();
        need(result["status"] == "passed" && posts == 1 && gets == 4 && reopened.setting(key).isEmpty() &&
            reviews.size() == 1 && reviews.first().toObject()["id"] == pendingId && reviews.first().toObject()["phase"] == "complete",
            "重启重复POST、丢失pending记录或完成后仍永久running");
        current = reopened.get(pid);
        auto history = current["reviews"].toArray();
        auto oldPlaceholder = DirectionReview::verdict(DirectionReview::input(current, Array{"S1"}), {});
        oldPlaceholder["id"] = "legacy-running-placeholder";
        oldPlaceholder["kind"] = "direction"; oldPlaceholder["phase"] = "running";
        history.append(oldPlaceholder);
        current = reopened.save(pid, current["revision"].toInt(), {{"reviews", history}}, "保留历史占位");
        disconnected = true;
        auto parent = reopened.enqueue(pid, "agent", {{"text", "本次原用户只核已有设计，保留当前范围"}});
        parent["status"] = "succeeded";
        parent["result"] = Object{{"summary", "原任务历史摘要"}};
        parent["model_label"] = "original-main-model";
        reopened.putJob(parent);
        const auto secondPending = next.inspectDirection(reopened, pid, Array{"S1"}, {}, parent["id"].toString());
        need(secondPending["phase"] == "running" && reopened.setting(key).value("state") == "unknown",
             "第二轮断线未保留原请求 · " + QString::fromUtf8(json(secondPending)));
        const auto pendingActive = reopened.setting(key), session = reopened.setting("canvas-session");
        const auto wireCount = requests.size();
        auto rejectedWithoutWire = [&](const QString &label, const Cancel &cancel = {}) {
            bool denied = false;
            try { next.resumeDirectionReview(reopened, pid, cancel); } catch (const Failure &) { denied = true; }
            need(denied && requests.size() == wireCount, label + "未在网络前阻断");
        };
        rejectedWithoutWire("取消原审查", std::make_shared<std::atomic_bool>(true));
        reopened.setSetting("canvas-session", {{"identity_epoch", "another-epoch"}, {"account_id", "another-owner"}});
        rejectedWithoutWire("不同owner恢复");
        reopened.setSetting("canvas-session", session);
        auto corrupted = pendingActive; corrupted["design_basis"] = QString(64, '0');
        reopened.setSetting(key, corrupted);
        rejectedWithoutWire("冻结hash错误");
        reopened.setSetting(key, pendingActive);
        current = reopened.get(pid);
        auto shots = current["shots"].toArray();
        auto changed = shots[1].toObject(); changed["geometry_prompt"] = "修订后的入点冻结图"; shots[1] = changed;
        reopened.save(pid, current["revision"].toInt(), {{"shots", shots}}, "断线后用户修订设计");
        disconnected = false;
        const auto originalResult = next.resumeDirectionReview(reopened, pid);
        need(posts == 2 && gets == 8 && reopened.setting(key).isEmpty() && originalResult["status"] == "unverified" &&
            originalResult["trusted_review_brief"].toObject()["job_id"] == parent["id"], "纯恢复换了父范围或恢复后自动新审查");
        auto billed = reopened.job(parent["id"].toString());
        need(billed["service_usage"].toArray().size() == 1 && billed["payload"] == parent["payload"] &&
            billed["result"] == parent["result"] && billed["status"] == parent["status"] && billed["model_label"] == parent["model_label"] &&
            billed["service_usage"].toArray().first().toObject()["billing"].toObject()["actual_charge"].isNull(),
            "纯恢复未将实际费用回填原父任务或改写了原历史");
        const auto frozenRequest = reopened.setting("protected-turn-poll-" + originalRequest)["request"].toObject();
        const auto repeated = ProtectedDirector::review(reopened, originalRun, "direction_review", frozenRequest["input"].toObject(), {}, transport);
        auto repeatedReview = originalResult; repeatedReview["service_usage"] = repeated["service_usage"];
        ProtectedDirector::mergeRecoveredReview(reopened, pid, parent["id"].toString(), repeatedReview);
        need(reopened.job(parent["id"].toString()) == billed && posts == 2 && gets == 9,
            "重复原GET新增费用或改写父任务历史");
        const auto updated = next.inspectDirection(reopened, pid, Array{"S1"});
        bool superseded = false, running = false;
        for (const auto &entry : reopened.get(pid)["reviews"].toArray()) {
            const auto value = entry.toObject();
            running |= value["phase"] == "running";
            if (value["id"] == "legacy-running-placeholder") superseded = value["phase"] == "superseded";
        }
        need(updated["status"] == "passed" && posts == 3 && gets == 10 && reopened.setting(key).isEmpty() &&
            superseded && !running && requests.size() == 13 && requests[9].toObject()["method"] == "GET" &&
            requests[9].toObject()["request_id"] == requests[5].toObject()["request_id"] &&
            requests[11].toObject()["method"] == "POST" && requests[11].toObject()["request_id"] != requests[5].toObject()["request_id"],
            "设计变化丢弃旧key、误用旧通过、遗留running或无法继续当前审查 · " +
            QString::fromUtf8(json(Object{{"status", updated["status"]}, {"posts", posts}, {"gets", gets},
                {"active_empty", reopened.setting(key).isEmpty()}, {"superseded", superseded}, {"running", running},
                {"evidence", updated["evidence"]}, {"requests", requests}})));
    });
#endif
    return checks;
}
