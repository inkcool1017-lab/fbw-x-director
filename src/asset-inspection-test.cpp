#include "asset-inspection.h"
#include "engine.h"
#include "native-protected-director.h"
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
template<typename Function> void rejected(Function run) {
    bool blocked = false; try { run(); } catch (const Failure &) { blocked = true; }
    need(blocked, "未满足资产像素审查的采用操作被接受");
}
Object verdict(const QString &state = "passed") {
    Object checks;
    for (const auto &key : {"identity", "state", "geometry", "material", "framing", "requirements"})
        checks[key] = Object{{"status", state}, {"observed", "左红右蓝的64像素测试资产"}, {"expected", "同一明确设定的图像资产"},
            {"evidence", "原图左右两区域和完整画幅可见"}, {"repair", state == "failed" ? "修正当前资产与设定不符处" : ""}};
    return {{"checks", checks}, {"evidence", "实际像素与当前资产要求逐项核对"}};
}
}
Array assetInspectionTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    test("资产逐项证据完整时缺总体摘要仍保留真实失败与返修", [&] {
        auto response = verdict(); response.remove("evidence");
        auto entries = response["checks"].toObject(); auto geometry = entries["geometry"].toObject();
        geometry["status"] = "failed"; geometry["repair"] = "修正右手与伞柄接触"; entries["geometry"] = geometry; response["checks"] = entries;
        const auto parsed = AssetReview::parseObservation({{"observations", QString::fromUtf8(json(response))}});
        need(parsed["status"] == "failed" && parsed["checks"].toObject()["geometry"] == geometry &&
            parsed["evidence"].toString().contains(geometry["evidence"].toString()), "缺总体摘要丢失真实逐项失败");
    });
    test("资产不适用分项有明确观察依据可通过而未知仍保留待核", [&] {
        auto response = verdict(); response.remove("evidence");
        auto entries = response["checks"].toObject(); auto identity = entries["identity"].toObject();
        identity["observed"] = "单件纸箱，无人物"; identity["expected"] = "道具母板";
        identity["evidence"] = "画面完整展示纸箱，无需核对人物容貌"; entries["identity"] = identity; response["checks"] = entries;
        need(AssetReview::parseObservation({{"observations", QString::fromUtf8(json(response))}})["status"] == "passed", "有依据的不适用项被丢弃");
        identity["status"] = "unverified"; entries["identity"] = identity; response["checks"] = entries;
        need(AssetReview::parseObservation({{"observations", QString::fromUtf8(json(response))}})["status"] == "unverified", "未知项被推断为通过");
        entries.remove("framing"); response["checks"] = entries;
        rejected([&] { AssetReview::parseObservation({{"observations", QString::fromUtf8(json(response))}}); });
    });
    QTemporaryDir temporary;
    Store store(temporary.path() + "/production");
    store.setSetting("canvas-session", {{"identity_epoch", "asset-fixture"}, {"account_id", "asset-owner"}});
    auto project = store.create("资产实际像素审查隔离"); const auto pid = project["id"].toString();
    const auto file = temporary.path() + "/asset.png";
    QImage pixels(64, 64, QImage::Format_RGB32); pixels.fill(Qt::red);
    for (int y = 0; y < 64; ++y) for (int x = 32; x < 64; ++x) pixels.setPixelColor(x, y, Qt::blue);
    need(pixels.save(file), "资产检查夹具保存失败");
    const auto medium = store.ingest(pid, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
    Object asset{{"id", "character"}, {"kind", "character"}, {"title", "测试资产"}, {"description", "左红右蓝的方形参考板"},
        {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}}}, {"adopted", ""}};
    project = store.save(pid, project["revision"].toInt(), {{"assets", Array{asset}}}, "资产候选入档");
    Engine engine(store.root(), appRoot, skillRoot); engine.timer_.stop();
    Object job = store.enqueue(pid, "agent", {{"text", "检查并采用测试资产"}});
    const Object inspection{{"asset_id", "character"}, {"media_id", medium["id"]}, {"criteria", "核对当前参考板完整和左右色块"}};
    auto select = [&] { return engine.callTool(store, pid, "select_asset_version", {{"revision", store.get(pid)["revision"]},
        {"asset_id", "character"}, {"version_id", "v1"}, {"note", "实际参考板形体和画幅符合用途"}}, job); };
    int calls = 0; QString state = "passed";
    auto observe = [&](const Array &content) {
        ++calls; need(content.size() >= 2, "资产QC未发送实际图片");
        const auto data = content[1].toObject()["image_url"].toObject()["url"].toString();
        const auto image = QImage::fromData(QByteArray::fromBase64(data.mid(data.indexOf(',') + 1).toLatin1()));
        need(!image.isNull() && image.width() == 64 && image.pixelColor(10, 20).red() > 200 && image.pixelColor(50, 20).blue() > 200,
             "资产QC缺少当前原图的实际可见像素");
        return QString::fromUtf8(json(verdict(state)));
    };
#if FBWX_DEVELOPER_BUILD
    engine.visionTransport_ = [&](const Object &request) {
        const auto content = request["messages"].toArray().last().toObject()["content"].toArray();
        return json(Object{{"choices", Array{Object{{"finish_reason", "stop"}, {"message", Object{{"content", observe(content)}}}}}}});
    };
#else
    engine.protectedTransport_ = [&](const Object &request) {
        need(request["role"] == "asset_review" && request["input"].toObject()["json_mode"].toBool(), "完整资产被误送为分镜或纯文本审查");
        return Object{{"run_id", request["run_id"]}, {"seq", request["seq"]}, {"status", "completed"}, {"finish_reason", "stop"},
            {"content", observe(request["input"].toObject()["content"].toArray())}, {"tool_calls", Array{}},
            {"usage", Object{{"prompt_tokens", 20}, {"completion_tokens", 10}}}};
    };
#endif
    test("Agent未查看真实资产候选时无法通过选择工具或通用保存采用", [&] {
        rejected(select);
        auto changed = asset; changed["adopted"] = "v1";
        rejected([&] { store.save(pid, project["revision"].toInt(), {{"assets", Array{changed}}}, "伪采用", true); });
        changed["selection"] = Object{{"actor", "user_interface"}};
        rejected([&] { store.save(pid, project["revision"].toInt(), {{"assets", Array{changed}}}, "伪用户选择", true); });
    });
    test("资产QC一次实际像素调用保存六项依据并允许采用", [&] {
        const auto review = engine.callTool(store, pid, "inspect_image", inspection, job);
        need(review["status"] == "passed" && review["checks"].toObject().size() == 6 && calls == 1 && review["revision"] == store.get(pid)["revision"], "资产QC未形成实际逐项结果");
        select(); project = store.get(pid); asset = project["assets"].toArray().first().toObject();
        need(asset["adopted"] == "v1" && asset["selection"].toObject()["actor"] == "director" &&
            AssetReview::state(project, asset, medium)["status"] == "passed", "资产采用没有绑定当前审查");
    });
    test("同图同设定同要求重试复用有效QC且不重复调用模型", [&] {
        const auto review = engine.callTool(store, pid, "inspect_image", inspection, job);
        need(review["reused"].toBool() && calls == 1, "重复资产QC增加了无效模型调用");
    });
    test("当前聊天中关联的已有原图自动进入候选，可以走实际像素检查和选用", [&] {
        const auto beforeCalls = calls;
        auto chat = store.enqueue(pid, "agent", {{"text", "用附件为这个道具做母图"},
            {"attachments", Array{medium["id"]}}});
        const Object definition{{"asset_id", "new-prop"}, {"title", "新的道具"},
            {"kind", "prop"}, {"description", "左红右蓝的方形参考板"},
            {"generation", Object{{"reference_media_ids", Array{medium["id"]}}}}};
        auto result = engine.callTool(store, pid, "define_asset", definition, chat);
        auto created = result.value("assets").toArray().last().toObject();
        auto versions = created.value("versions").toArray();
        need(versions.size() == 1 && versions.first().toObject()["media_id"] == medium["id"] &&
            created["adopted"].toString().isEmpty() && calls == beforeCalls, "附件未进入候选、登记发生费用或提前采用");
        result = engine.callTool(store, pid, "define_asset", definition, chat);
        need(result.value("assets").toArray().last().toObject().value("versions").toArray() == versions, "重复关联附件产生新候选");
        const auto review = engine.callTool(store, pid, "inspect_image", {{"asset_id", "new-prop"},
            {"media_id", medium["id"]}, {"criteria", "核对实际颜色"}}, chat);
        need(review["status"] == "passed" && calls == beforeCalls + 1, "候选未进入实际像素审查");
        const auto chosen = engine.callTool(store, pid, "select_asset_version", {{"revision", store.get(pid)["revision"]},
            {"asset_id", "new-prop"}, {"version_id", versions.first().toObject()["id"]}, {"note", "实际核对通过"}}, chat);
        need(chosen["asset_id"] == "new-prop", "已审候选未选用");
    });
    test("当前资产设定改变使旧QC失效且阻止制作前沿用", [&] {
        project = store.get(pid);
        auto assets = project.value("assets").toArray();
        asset["description"] = "改变后的资产设定";
        assets[0] = asset;
        project = store.save(pid, project["revision"].toInt(), {{"assets", assets}}, "修改设定");
        need(AssetReview::state(project, asset, medium)["status"] == "stale", "旧QC继续覆盖改变的设定");
        rejected(select);
        rejected([&] { AssetReview::requireForProduction(store, project, asset, medium); });
    });
    test("资产QC失败保留原图并禁止便笺冒充通过", [&] {
        state = "failed";
        const auto review = engine.callTool(store, pid, "inspect_image", inspection, job);
        need(review["status"] == "failed" && store.medium(medium["id"].toString(), pid)["sha256"] == medium["sha256"], "返修失败覆盖了原图或误报通过");
        rejected(select);
        const auto before = calls;
        need(engine.callTool(store, pid, "inspect_image", inspection, job)["reused"].toBool() && calls == before, "未修原候选的相同失败检查重复调用模型");
    });
    test("真实用户界面确认保留直接选用路径且图片改动仍被检测", [&] {
        project = store.get(pid); asset = project["assets"].toArray().first().toObject();
        asset["selection"] = Object{{"actor", "user_interface"}, {"media_id", medium["id"]}, {"design_basis", AssetReview::basis(project, asset)}};
        project = store.save(pid, project["revision"].toInt(), {{"assets", Array{asset}}}, "用户明确选用");
        AssetReview::requireForProduction(store, project, asset, medium);
        const auto stored = store.mediaPath(medium["id"].toString(), pid); const auto original = readBytes(stored); writeBytes(stored, "changed pixels");
        rejected([&] { AssetReview::requireForProduction(store, project, asset, medium); });
        writeBytes(stored, original);
    });
    test("旧解析失败从同原图同设计同要求的实际回执离线恢复且不重复审查", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("旧资产回执恢复"); const auto projectId = p["id"].toString();
        const auto image = archive.ingest(projectId, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
        Object item{{"id", "old"}, {"title", "旧母板"}, {"kind", "prop"}, {"description", "左红右蓝"}, {"adopted", ""},
            {"versions", Array{Object{{"id", "original"}, {"media_id", image["id"]}}}}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{item}}}, "旧候选");
        const auto basis = AssetReview::basis(p, item);
        const QString criteria = "核对可见左右色块";
        const Array sources{Object{{"media_id", image["id"]}, {"sha256", image["sha256"]}, {"width", 64}, {"height", 64}}};
        auto response = verdict("failed"); response.remove("evidence");
        auto oldJob = archive.enqueue(projectId, "agent", {{"text", "检查旧资产"}});
        const Object observation{{"media_id", image["id"]}, {"sources", sources}, {"actual_image_input", true},
            {"criteria", "旧资产检查要求\n" + QString::fromUtf8(json(Object{{"asset", item}, {"visual", p["bible"].toObject()["visual"]}, {"additional_checks", criteria}}))},
            {"observations", QString::fromUtf8(json(response))}};
        oldJob["image_observations"] = Array{observation}; archive.putJob(oldJob);
        Object oldReview{{"id", "old-parser"}, {"kind", "asset"}, {"target", "old"}, {"media_id", image["id"]},
            {"media_sha256", image["sha256"]}, {"design_basis", basis}, {"criteria_basis", digest(Object{{"criteria", criteria}, {"references", Array{}}})},
            {"method", "asset_auto"}, {"actor", "vision"}, {"status", "unverified"}, {"coverage", "actual_image"}, {"sources", sources}, {"evidence", "资产实际像素审查响应不完整"}};
        p = archive.save(projectId, p["revision"].toInt(), {{"reviews", Array{oldReview}}}, "旧解析失败");
        const auto before = digest(p); const auto dry = AssetReview::recoverStored(archive, projectId);
        need(dry.size() == 1 && dry.first().toObject()["status"] == "failed" && digest(archive.get(projectId)) == before, "离线预览改动项目或失去真实失败");
        auto changedJob = oldJob; auto changedObservation = observation;
        changedObservation["sources"] = Array{Object{{"media_id", image["id"]}, {"sha256", QString(64, '0')}}};
        changedJob["image_observations"] = Array{changedObservation}; archive.putJob(changedJob);
        need(AssetReview::recoverStored(archive, projectId).isEmpty(), "原件摘要不匹配仍复用检查");
        changedObservation = observation; changedObservation["criteria"] = "另一个要求\n" + QString::fromUtf8(json(Object{{"asset", item}, {"visual", ""}, {"additional_checks", "不同要求"}}));
        changedJob["image_observations"] = Array{changedObservation}; archive.putJob(changedJob);
        need(AssetReview::recoverStored(archive, projectId).isEmpty(), "不同检查要求仍复用检查");
        archive.putJob(oldJob);
        const auto recovered = AssetReview::recoverStored(archive, projectId, true);
        need(recovered.size() == 1 && AssetReview::state(archive.get(projectId), item, image)["status"] == "failed" &&
            AssetReview::recoverStored(archive, projectId, true).isEmpty() && archive.jobs(projectId).size() == 1,
             "离线恢复未幂等或新建了付费任务");
        rejected([&] { AssetReview::requirePassed(archive, archive.get(projectId), item, image); });
    });
    {
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("候选实际审查状态概览"); const auto projectId = p["id"].toString();
        const auto first = archive.ingest(projectId, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
        QImage nextPixels(64, 64, QImage::Format_RGB32); nextPixels.fill(Qt::green);
        const auto nextFile = directory.path() + "/next.png"; need(nextPixels.save(nextFile), "新候选夹具写入失败");
        const auto next = archive.ingest(projectId, nextFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
        Object item{{"id", "A1"}, {"kind", "prop"}, {"title", "伞"}, {"description", "原设定"}, {"adopted", ""},
            {"versions", Array{Object{{"id", "v1"}, {"media_id", first["id"]}}, Object{{"id", "v2"}, {"media_id", next["id"]}},
                Object{{"id", "same-image"}, {"media_id", first["id"]}}}}};
        Object other{{"id", "A2"}, {"kind", "prop"}, {"title", "另一道具"}, {"description", "另一明确设定"}, {"adopted", ""},
            {"versions", Array{Object{{"id", "other-v1"}, {"media_id", first["id"]}}}}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{item, other}}}, "候选");
        Object review{{"id", "first-pass"}, {"kind", "asset"}, {"target", "A1"}, {"media_id", first["id"]},
            {"media_sha256", first["sha256"]}, {"design_basis", AssetReview::basis(p, item)}, {"status", "passed"},
            {"evidence", "已核对第一候选的实际像素"}, {"custom_record", "保留原审查字段"}};
        p = archive.save(projectId, p["revision"].toInt(), {{"reviews", Array{review}}}, "原候选审查");
        Engine reader(archive.root(), appRoot, skillRoot); reader.timer_.stop(); Object job;
        auto read = [&] { return reader.callTool(archive, projectId, "read_project", {}, job); };
        auto state = [](const Object &result, const QString &assetId, const QString &version) {
            for (const auto &entry : result["asset_candidate_review_states"].toArray()) {
                const auto value = entry.toObject();
                if (value["asset_id"] == assetId && value["version_id"] == version) return value;
            }
            return Object{};
        };
        test("正常读取按候选区分已审旧图与未审新图且同图版本复用匹配记录", [&] {
            const auto before = archive.get(projectId); const auto result = read();
            const auto original = state(result, "A1", "v1"), fresh = state(result, "A1", "v2"), same = state(result, "A1", "same-image");
            need(original["status"] == "passed" && original["review_id"] == "first-pass" && original["media_sha256"] == first["sha256"] &&
                fresh["status"] == "not_reviewed" && !fresh.contains("review_id") && fresh["media_sha256"] == next["sha256"] &&
                same["status"] == "passed" && same["review_id"] == "first-pass" && state(result, "A2", "other-v1")["status"] == "not_reviewed",
                "旧审查错误覆盖新图或另一个资产的同图");
            need(archive.get(projectId) == before && result["project"].toObject()["reviews"] == before["reviews"] &&
                result.contains("media_review_states") && result.contains("storyboard_review_states") && result.contains("direction_review_states"),
                "只读候选概览改变项目审查或丢失既有回执字段");
        });
        test("资产设计变化显示候选审查stale并保留原始passed记录", [&] {
            item["description"] = "当前新设定";
            p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{item, other}}}, "改设定");
            const auto before = archive.get(projectId); const auto result = read(); const auto stale = state(result, "A1", "v1");
            need(stale["status"] == "stale" && stale["recorded_status"] == "passed" && stale["review_id"] == "first-pass" &&
                stale["design_basis"] == AssetReview::basis(before, item) && stale["review_design_basis"] == review["design_basis"] &&
                state(result, "A1", "v2")["status"] == "not_reviewed" && archive.get(projectId) == before &&
                before["reviews"].toArray().first().toObject()["status"] == "passed", "过期投影改写原记录或不区分新候选");
        });
        test("候选概览准确保留同图真实failed及unverified且媒体摘要变化仅投影过期", [&] {
            for (const auto &status : {"failed", "unverified"}) {
                auto currentReview = review; currentReview["id"] = QString("current-") + status; currentReview["status"] = status;
                currentReview["design_basis"] = AssetReview::basis(p, item); currentReview["evidence"] = "当前真实逐项结论";
                auto reviews = p["reviews"].toArray(); reviews.append(currentReview);
                p = archive.save(projectId, p["revision"].toInt(), {{"reviews", reviews}}, "当前审查");
                const auto before = p; const auto result = read(); const auto observed = state(result, "A1", "v1");
                need(observed["status"] == status && observed["review_id"] == currentReview["id"] && !observed.contains("recorded_status") &&
                    archive.get(projectId) == before && before["reviews"].toArray().last().toObject()["custom_record"] == "保留原审查字段", "概览改写真实审查状态或丢失原字段");
            }
            auto changedMedium = first; changedMedium["sha256"] = next["sha256"];
            const auto projected = AssetReview::state(p, item, changedMedium);
            need(projected["status"] == "stale" && projected["recorded_status"] == "unverified" &&
                p["reviews"].toArray().last().toObject()["status"] == "unverified", "媒体摘要变化未投影过期或改变原结论");
        });
    }
    return checks;
}
