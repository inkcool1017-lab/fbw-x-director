#include "engine.h"
#include "access.h"
#include "canvas.h"
#include "canvas-providers.h"
#include "documents.h"
#include "image-production.h"
#include "direction-review.h"
#include "production-input-review.h"
#include "production-overview.h"
#include "direction-trial.h"
#include "video-submission.h"
#include "audio-inspection.h"
#include "model-selection.h"
#include "native-protected-director.h"
#include "local-director-turn.h"
#include "native-protected-media.h"
#include "native-protected-generation.h"
#include "asset-inspection.h"
#include "native-audio-transcription.h"
#include "film-review.h"
#include "direction-design.h"
#include "direction-contract.h"
#include "billing.h"
#include "workspace-permissions.h"
#include <QtGui>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace {
void check(bool condition, const QString &message) {
    if (!condition) throw Failure(message);
}
Object obj(const Array &items, const QString &id) {
    for (const auto &value : items)
        if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
Object generationSchema() {
    const Object ratios{{"type", "string"}, {"enum", Array{"1:1", "16:9", "9:16", "4:3", "3:4", "3:2", "2:3"}}};
    const Object ids{{"type", "array"}, {"maxItems", 10}, {"items", Object{{"type", "string"}}}};
    const Object pixels{{"type", "integer"}, {"minimum", 64}, {"maximum", 4096}, {"multipleOf", 2}};
    return {{"type", "object"}, {"additionalProperties", false}, {"properties", Object{
        {"aspect_ratio", ratios}, {"content_ratio", ratios}, {"width", pixels}, {"height", pixels},
        {"letterbox", Object{{"type", "boolean"}}}, {"reference_asset_ids", ids}, {"reference_media_ids", ids},
        {"provider_model", Object{{"type", "string"}, {"minLength", 1}, {"description", "read_canvas当前已配置image目录route，显式选择本资产图像线路"}}}}}};
}
Object publicJob(const Object &job) {
    Object out;
    const auto delivery = Access::publicJob(job).value("delivery");
    if (delivery.isObject()) out["delivery"] = delivery;
    for (const auto key : {"id", "kind", "status", "submitted", "created"}) out[key] = job[key];
    const auto plan = job["payload"].toObject()["plan"].toObject();
    if (job["payload"].toObject()["protected_media"].isObject()) {
        const auto receiptStatus = job["protected_media_receipt"].toObject()["status"].toString();
        QString phase;
        if (!receiptStatus.isEmpty()) phase = receiptStatus;
        else if (job["protected_media_attempted"].toBool()) phase = "waiting_for_service_receipt";
        else if (job["media_retry_at"].toDouble() > nowSeconds()) phase = "retrying_before_submission";
        else phase = job["status"] == "running" ? "preparing_locally" : "not_submitted";
        out["media_service"] = Object{{"state", phase}, {"receipt_confirmed", !receiptStatus.isEmpty()}};
    }
    Object safePlan;
    for (const auto key : {"target_id", "purpose", "model_label", "estimated_cost_cny", "generation", "project_spec",
                           "media_type", "canvas", "duration", "generation_seconds", "preset"})
        if (plan.contains(key)) safePlan[key] = plan[key];
    if (plan["provider_plan"].isObject()) {
        const auto requested = plan["provider_plan"].toObject();
        safePlan["requested_size"] = requested["size"];
        safePlan["requested_aspect_ratio"] = requested["aspect_ratio"];
        safePlan["provider_request"] = Object{{"size", requested["size"]}, {"aspect_ratio", requested["aspect_ratio"]}};
    }
    if (plan.contains("generation")) safePlan["delivery_frame"] = plan["generation"];
    out["plan"] = safePlan;
    Array media;
    for (const auto &value : job["result"].toObject()["media"].toArray()) {
        Object safe;
        const auto source = value.toObject();
        for (const auto key : {"id", "kind", "name", "width", "height", "source_width", "source_height", "processing"})
            if (source.contains(key)) safe[key] = source[key];
        media.append(safe);
    }
    out["media"] = media;
    for (const auto key : {"model_label", "billing", "service_usage"})
        if (job.contains(key)) out[key] = Access::publicValue(job[key]);
    if (job["kind"] == "storyboard-review") out["storyboard_review"] = Access::publicValue(job["result"]);
    if (job["kind"] == "inspect" && job["result"].toObject().contains("semantic"))
        out["film_review"] = Access::publicValue(job["result"].toObject()["semantic"]);
    if (!job["error"].toString().isEmpty()) out["error"] = Access::publicText(job["error"].toString());
    return out;
}
Object draftReceipt(const Store &store, const Object &draft, const Object &project) {
    Object receipt, counts;
    for (const auto key : {"draft_id", "base_revision", "draft_revision", "status", "expected_counts",
                           "expected_duration", "committed_revision"})
        if (draft.contains(key)) receipt[key] = draft[key];
    const auto patch = draft["patch"].toObject();
    for (auto it = patch.begin(); it != patch.end(); ++it)
        if (it.value().isArray()) counts[it.key()] = it.value().toArray().size();
    receipt["counts"] = counts;
    receipt["fields"] = QJsonArray::fromStringList(patch.keys());
    auto projected = project;
    for (auto field = patch.begin(); field != patch.end(); ++field) {
        if (field.key() == "analysis" || field.key() == "bible") {
            auto merged = projected[field.key()].toObject();
            const auto incoming = field.value().toObject();
            for (auto item = incoming.begin(); item != incoming.end(); ++item) merged[item.key()] = item.value();
            projected[field.key()] = merged;
        } else projected[field.key()] = field.value();
    }
    double shotDuration = 0, editDuration = 0, editTotal = 0, placeholderDuration = 0;
    int placeholders = 0;
    auto issues = DirectionDesign::productionIssues(projected);
    for (const auto &value : projected["shots"].toArray()) {
        const auto shot = value.toObject();
        const auto duration = shot["duration"].toDouble();
        if (shot["duration"].isDouble() && std::isfinite(duration) && duration > 0) shotDuration += duration;
        else issues.append("摄影镜 " + shot["id"].toString() + " 缺少有效duration");
    }
    const auto edit = projected["bible"].toObject()["edit_plan"].toObject();
    if (!edit.isEmpty() && edit["schema"] != "direction-edit-plan/1")
        issues.append("edit_plan.schema需为direction-edit-plan/1");
    if (!edit.isEmpty() && !edit["clips"].isArray()) issues.append("edit_plan.clips需为实际剪辑条目数组");
    for (const auto &value : edit["clips"].toArray()) {
        const auto clip = value.toObject();
        const auto duration = clip["duration"].toDouble();
        const bool validDuration = clip["duration"].isDouble() && std::isfinite(duration) && duration > 0;
        if (validDuration) editTotal += duration;
        if (clip["kind"] == "scene") {
            ++placeholders;
            if (validDuration) placeholderDuration += duration;
        } else if (validDuration) editDuration += duration;
        if (!QStringList{"scene", "shot", "title", "black"}.contains(clip["kind"].toString()))
            issues.append("剪辑计划 " + clip["id"].toString() + " 缺少有效kind");
    }
    const auto actualDuration = edit["clips"].isArray() ? editDuration : shotDuration;
    const auto expectedDuration = draft["expected_duration"].toDouble();
    if (expectedDuration > 0 && std::abs(actualDuration - expectedDuration) > .001)
        issues.append(QString("暂存声画总长 %1 秒，预期 %2 秒").arg(actualDuration).arg(expectedDuration));
    const auto expectedCounts = draft["expected_counts"].toObject();
    for (auto field = expectedCounts.begin(); field != expectedCounts.end(); ++field)
        if (counts[field.key()].toInt() != field.value().toInt())
            issues.append(QString("%1 暂存数量 %2 / %3").arg(field.key()).arg(counts[field.key()].toInt()).arg(field.value().toInt()));
    issues.removeDuplicates();
    const auto diagnosticPurpose = store.storyboardInputState(projected).value("mode") == "prompt_only" ? QString("video_prompt_only") : QString{};
    const auto nativeIssues = DirectionContract::issues(projected, diagnosticPurpose);
    receipt["diagnostic_scope"] = "projected_draft";
    receipt["shot_total_duration"] = shotDuration;
    receipt["edit_plan_duration"] = editDuration;
    receipt["edit_plan_total_duration"] = editTotal;
    receipt["scene_placeholder_count"] = placeholders;
    receipt["scene_placeholder_duration"] = placeholderDuration;
    receipt["production_issues"] = QJsonArray::fromStringList(issues);
    receipt["native_contract_issues"] = nativeIssues;
    receipt["structure_ready"] = !projected["shots"].toArray().isEmpty() && issues.isEmpty() && nativeIssues.isEmpty();
    receipt["saved"] = true;
    receipt["persistence_scope"] = draft["status"] == "committed" ? "project" : "draft";
    receipt["production_ready"] = false;
    receipt["readiness_scope"] = "structure_only_not_production_authorization";
    receipt["next_actions"] = DirectionContract::nextActions(projected, diagnosticPurpose);
    receipt["contract"] = Object{
        {"shots", "新镜头填写id、scene_id、duration、intent、action、camera、geometry_prompt、sound、continuity及asset_ids。scene_id使用实际scenes.id；geometry_prompt写本镜入点冻结空间；asset_ids为实际资产编号数组。已有id可只提交改动字段，其他字段沿当前同id保留。"},
        {"edit_plan", "bible.edit_plan按完整对象替换，schema为direction-edit-plan/1，clips每项填写唯一id、kind、duration。摄影kind=shot同时填写实际shot_id与scene_id，duration对应该镜；场次kind=scene仅作待展开占位，图文kind=title还需text，黑场kind=black独立计时。total_duration说明以实际clips求和为准。"},
        {"quote", "facts.quote使用对应原稿、source_media_id文档或source_job_id用户原话中连续逐字的实际片段，保留原标点与换行。多个分散片段分别记录，省略号只在源文确实含有时引用。"},
        {"diagnostics", "以上按当前项目叠加草稿计算，部分草稿继续保存。按production_issues及native_contract_issues一次补齐当前缺项，commit前核真实镜头总长、已展开剪辑钟与场次归属。"}};
    return receipt;
}
void preserveCanvasProof(const Object &before, const Object &after) {
    for (const auto &value : after["nodes"].toArray()) {
        const auto node = value.toObject();
        const auto old = obj(before["nodes"].toArray(), node["id"].toString())["data"].toObject();
        const auto data = node["data"].toObject();
        for (const auto &key : data.keys())
            if (key.startsWith("wan_") || key.startsWith("video_prompt"))
                check(data[key] == old[key], "模型正文与规则凭据请通过 save_video_prompt 保存");
    }
}
bool recordRuleCoverage(Object &records, const Object &page, const QString &name) {
    Object document;
    for (const auto &value : page["documents"].toArray())
        if (value.toObject()["name"] == name) document = value.toObject();
    if (document.isEmpty()) return records[name].toObject()["complete"].toBool();
    auto record = records[name].toObject();
    if (record["sha256"] != document["sha256"]) record = {{"sha256", document["sha256"]}};
    const auto documentStart = document["start_offset"].toInt();
    const auto documentEnd = document["end_offset"].toInt();
    const auto pageStart = page["offset"].toInt();
    const auto pageEnd = pageStart + page["content"].toString().size();
    QList<QPair<int, int>> ranges;
    for (const auto &value : record["ranges"].toArray()) {
        const auto range = value.toArray();
        ranges.append({range[0].toInt(), range[1].toInt()});
    }
    if (qMax(pageStart, documentStart) < qMin(pageEnd, documentEnd))
        ranges.append({qMax(pageStart, documentStart) - documentStart, qMin(pageEnd, documentEnd) - documentStart});
    std::sort(ranges.begin(), ranges.end());
    QList<QPair<int, int>> merged;
    for (const auto &range : ranges) {
        if (merged.isEmpty() || range.first > merged.last().second) merged.append(range);
        else merged.last().second = qMax(merged.last().second, range.second);
    }
    Array saved;
    for (const auto &range : merged) saved.append(Array{range.first, range.second});
    const bool complete = !merged.isEmpty() && merged.first().first == 0 && merged.first().second == documentEnd - documentStart;
    record["ranges"] = saved;
    record["complete"] = complete;
    records[name] = record;
    return complete;
}
Object modelRuleSources(const Rules &rules, const QString &family) {
    const QMap<QString, QString> documents{{"wan3", "references/wan3-execution.md"},
        {"sd2.5", "references/seedance25-auto-production.md"}, {"h3", "references/h3-execution.md"}};
    Object hashes;
    for (const auto &value : rules.read("P1", 0, {}, family)["documents"].toArray()) {
        const auto item = value.toObject();
        if (item["name"] == documents.value(family) || item["name"] == "references/wan3-official.md")
            hashes[item["name"].toString()] = item["sha256"];
    }
    return hashes;
}
#if FBWX_DEVELOPER_BUILD
QString modelRulesBasis(const Rules &rules, const QString &family) { return digest(modelRuleSources(rules, family)); }
#endif
}

Object Engine::toolDefinitions(bool workspaceDocuments) const {
    auto string = [](QString description = {}) {
        Object o{{"type", "string"}};
        if (!description.isEmpty())
            o["description"] = description;
        return o;
    };
    Array tools;
    auto add = [&](const QString &name, const QString &description, const Object &properties,
                   const QStringList &required) {
        Object parameters{{"type", "object"},
                          {"properties", properties},
                          {"required", QJsonArray::fromStringList(required)},
                          {"additionalProperties", false}};
        Object function{{"name", name}, {"description", description}, {"parameters", parameters}};
        tools.append(Object{{"type", "function"}, {"function", function}});
    };
    add("read_director_rules", "按当前阶段和模型优先读取专项，返回文档范围与分页覆盖。按 next_offset 续读，可指定 available_documents 中的文件",
        {{"stage", Object{{"type", "string"}, {"enum", Array{"P0", "P0A", "P1", "P2", "P3", "P4", "P5", "P6"}}}},
         {"offset", Object{{"type", "integer"}, {"minimum", 0}}}, {"document", string()},
         {"model", string("用户或项目当前所选入口，如 wan3、sd2.5、h3")}}, {"stage"});
    add("read_project", "读取当前项目及真实媒体", {}, {});
    add("propose_video_submission", "只读查询当前真实视频目标的费用预估。用户要求生成时直接排产，实际费用按订单回执记录",
        {{"target_ids", Object{{"type", "array"}, {"minItems", 1}, {"maxItems", 80}, {"items", string()}}},
         {"description", string("简洁说明本批视频内容与拟交付结果，价格由原生可信目录计算")},
         {"new_batch", Object{{"type", "boolean"}, {"default", false}, {"description", "仅原批已确定完成/失败且确需另生成时设true，创建仍未批准的新提案；未终态先找回原任务，不能凭此自行提交或复用旧批准"}}}}, 
        {"target_ids", "description"});
    add("select_video_model", "记录用户明确选择或委托使用的技术模型。只比较时先读取可用模型和规格。用户委托选型时按已有项目要求从read_canvas选择实际可用线路，保留用户指定的模型和规格",
        {{"revision", Object{{"type", "integer"}}}, {"family", Object{{"type", "string"}, {"enum", Array{"wan3", "sd2.5", "h3"}}}},
         {"mode", Object{{"type", "string"}, {"enum", Array{"explicit_user", "director_proposal"}}, {"default", "explicit_user"}}},
         {"route", string("read_canvas返回的已配置视频线路，director_proposal必须提供")},
         {"source_job_id", string("explicit_user引用真实本项目用户消息；director_proposal由原生绑定当前job")},
         {"quote", string("explicit_user所需真实原话，不得伪造；director_proposal不需要用户模型口令")}},
        {"revision", "family"});
    add("plan_direction", "按账号原币账本调用独立高推理导演设计。先scope=global确定全局声画场次计划，再scope=scene引用foundation_plan_id逐场设计。返回待采用plan_id，stage_direction引用该id精确暂存，主调度无需抄写提案。完整制作complete=true，局部讨论可false。只将已有明确交付钟传target_duration，不指定镜数配额。plan_id可恢复原提案，repair_notes引用实际问题进行返修",
        {{"scope", Object{{"type", "string"}, {"enum", Array{"global", "scene"}}}}, {"scene_id", string()},
         {"foundation_plan_id", string()}, {"draft_id", string("完整逐场设计引用同一已暂存全局方案的活动草稿")}, {"plan_id", string()}, {"complete", Object{{"type", "boolean"}, {"default", true}}},
         {"target_duration", Object{{"type", "number"}, {"exclusiveMinimum", 0}}}, {"repair_notes", string("当前实际问题与返修定位")}}, {"scope"});
    add("inspect_direction", "默认scope=design按shot_ids独立审查文字导演设计。scope=prepared_input并提供target_id，独立审查目标实际完整正文、有序参考像素和职责、分组边界及复用原片真实出点，结论绑定request_basis。needs_revision或unverified按具体问题在已有授权内修正正文与关联后重审。prepare的input_ready只表示结构可准备，内容通过以此独立回执为据",
        {{"shot_ids", Object{{"type", "array"}, {"maxItems", 80}, {"items", string()}}},
         {"scope", Object{{"type", "string"}, {"enum", Array{"design", "prepared_input"}}}}, {"target_id", string("实际视频画布节点或摄影镜头编号")}}, {});
    add("inspect_audio", "读取实际音视频，解码所选音轨区间并测量RMS、峰值、低电平和瞬态。transcribe可选实际对白转写，原币费用和原请求可追踪。测量及转写提供定位与核字证据，实际听检和采用分别记录",
        {{"media_id", string()}, {"start", Object{{"type", "number"}, {"minimum", 0}}},
         {"end", Object{{"type", "number"}, {"exclusiveMinimum", 0}}},
         {"window_ms", Object{{"type", "number"}}}, {"silence_dbfs", Object{{"type", "number"}}},
         {"transcribe", Object{{"type", "boolean"}}}}, {"media_id"});
    add("read_chat", "按时间顺序读取本项目历史用户指令、导演回复与失败回执，用于恢复已确认方案和阶段成果",
        {{"offset", Object{{"type", "integer"}, {"minimum", 0}}},
         {"limit", Object{{"type", "integer"}, {"minimum", 1}, {"maximum", 8}}}}, {});
    add("update_project_settings",
        "按用户要求修改项目制作规格，只传需改字段，其余现有规格保留。保存后返回真实项目与新 revision",
        {{"revision", Object{{"type", "integer"}, {"minimum", 1}}},
         {"changes", Object{{"type", "object"}, {"additionalProperties", false},
             {"properties", Object{
                 {"kind", Object{{"type", "string"}}},
                 {"width", Object{{"type", "integer"}, {"minimum", 64}, {"maximum", 4096}, {"multipleOf", 2}}},
                 {"height", Object{{"type", "integer"}, {"minimum", 64}, {"maximum", 4096}, {"multipleOf", 2}}},
                 {"fps", Object{{"type", "integer"}, {"enum", Array{24, 25, 30, 50, 60}}}},
                 {"targetDuration", Object{{"type", "number"}, {"exclusiveMinimum", 0}}}}}}}},
        {"revision", "changes"});
    add("read_document", "读取项目内文档附件的实际正文，按 next_offset 继续读取长文档",
        {{"media_id", string()}, {"offset", Object{{"type", "integer"}}}}, {"media_id"});
    add("select_script_source", "从项目原始文档中按起止标记选取剧本原文写入当前项目，原附件完整保留。用于只制作某一集",
        {{"revision", Object{{"type", "integer"}}}, {"media_id", string()}, {"start_marker", string()}, {"end_marker", string()}},
        {"revision", "media_id", "start_marker", "end_marker"});
    add("import_director_plan", "原生完整解析项目文档中的 fbwx-director-plan/1 JSON 执行稿，按字段原样写入并保留素材版本。直接调用，无需 read_document 分页或抄写。可含 analysis/bible/facts/scenes/shots/timeline/assets",
        {{"revision", Object{{"type", "integer"}}}, {"media_id", string()}}, {"revision", "media_id"});
    add("read_canvas","读取当前项目的本机镜头画布、节点、参考关系及素材映射",{},{});
    add("attach_canvas_media", "将项目已有图片或视频作为参考素材加入画布，原生代码管理媒体映射。稳定 node_id 可重复调用",
        {{"canvas_revision", Object{{"type", "integer"}}}, {"node_id", string()}, {"media_id", string()}, {"name", string()}},
        {"canvas_revision", "node_id", "media_id"});
    add("upsert_canvas_node", "新增或修改画布节点。原生代码负责结构与默认坐标。重试复用 node_id，data 合并保留未修改字段。图像和视频的 data 使用 text/provider_model/preset/output_format/generation_mode",
        {{"canvas_revision", Object{{"type", "integer"}, {"description", "使用 read_canvas 返回的 canvas_revision"}}}, {"node_id", string("稳定节点编号，字母数字下划线或连字符")},
         {"type", Object{{"type", "string"}, {"enum", Array{"asset", "prompt", "image", "video", "layout"}}}},
         {"data", Object{{"type", "object"}}}, {"x", Object{{"type", "number"}}}, {"y", Object{{"type", "number"}}}},
        {"canvas_revision", "node_id", "type", "data"});
    add("connect_canvas_nodes", "连接已有画布节点，参考源可为 prompt 或 asset，重复连接保持原结果",
        {{"canvas_revision", Object{{"type", "integer"}}}, {"source", string()}, {"target", string()},
         {"role", Object{{"type", "string"}, {"enum", Array{"general", "subject", "brand", "composition", "style", "color", "material", "lighting", "first_frame", "last_frame"}}}}},
        {"canvas_revision", "source", "target"});
    add("create_contact_sheet", "用本机画布已有图片建立有序参考拼版，使用与手动画布相同的版式代码，保持全部图片比例",
        {{"canvas_revision", Object{{"type", "integer"}}}, {"node_id", string()},
         {"node_ids", Object{{"type", "array"}, {"minItems", 2}, {"maxItems", 16}, {"items", string()}}},
         {"width", Object{{"type", "integer"}}}, {"height", Object{{"type", "integer"}}},
         {"columns", Object{{"type", "integer"}, {"minimum", 1}, {"maximum", 4}}}},
        {"canvas_revision", "node_id", "node_ids", "width", "height", "columns"});
    add("render_canvas_layout", "原生渲染画布版式并存为项目图片，可用于几何参考拼版和后期字幕卡，不调用付费图像服务",
        {{"node_id", string()}, {"name", string()}}, {"node_id"});
    add("select_storyboard", "保存实际核对后的镜头分镜图及导演核对依据，保留镜头其余设计。采用候选后再调用",
        {{"revision", Object{{"type", "integer"}}}, {"shot_id", string()}, {"media_id", string()}, {"note", string()}},
        {"revision", "shot_id", "media_id", "note"});
    add("save_canvas","保存本机镜头画布；保留用户节点，必须使用读取时的 revision 防止覆盖并发修改",{{"revision",Object{{"type","integer"}}},{"document",Object{{"type","object"}}}},{"revision","document"});
    add("prepare_canvas_generation", "返回实际准备正文、有序参考的版本与职责、模式和参数供导演核对。结构准备与内容审查分别记录", {{"node_id", string()}}, {"node_id"});
    add("enqueue_canvas_generation","将本地画布节点交给与手动界面共用的制作队列。只在用户授权生成时调用",{{"node_id",string()}},{"node_id"});
    add("enqueue_canvas_batch", "将用户已授权的多个视频节点按给定顺序加入共用视频队列，返回逐项任务号、复用状态及未入队原因",
        {{"node_ids", Object{{"type", "array"}, {"minItems", 1}, {"maxItems", 100}, {"items", string()}}}}, {"node_ids"});
    const Object factProperties{
        {"id", string()}, {"kind", Object{{"type", "string"}, {"enum", Array{"source_fact", "confirmed_decision", "proposal", "unknown"}}}},
        {"text", string()}, {"quote", string()}, {"source_media_id", string()}, {"source_job_id", string()}};
    const Object factSchema{{"type", "object"}, {"required", Array{"id", "kind", "text"}}, {"properties", factProperties}};
    Object patchProperties{{"analysis", Object{{"type", "object"}}}, {"bible", Object{{"type", "object"}}},
                           {"facts", Object{{"type", "array"}, {"items", factSchema}}}};
    for (const auto field : {"scenes", "timeline"})
        patchProperties[field] = Object{{"type", "array"}, {"items", Object{{"type", "object"}}}};
    const Object assetIds{{"type", "array"}, {"items", string("实际项目资产id")}};
    const Object continuityStates{{"type", "object"}, {"additionalProperties", false},
        {"properties", Object{{"entry", string()}, {"exit", string()}}}, {"minProperties", 1}};
    // Properties are optional: existing-id patches and unfinished drafts are valid.
    // Extensions remain supported, but native fields have one advertised type.
    patchProperties["shots"] = Object{{"type", "array"}, {"items", Object{{"type", "object"},
        {"properties", Object{{"id", string()}, {"scene_id", string()}, {"duration", Object{{"type", "number"}, {"exclusiveMinimum", 0}}},
            {"intent", string()}, {"action", string()}, {"camera", string()}, {"geometry_prompt", string()},
            {"sound", string()}, {"continuity", Object{{"oneOf", Array{string(), continuityStates}}}},
            {"asset_ids", assetIds}, {"reference_asset_ids", assetIds},
            {"direction", string("导演设计文字；不会作为已整理的实际生成正文，正文须通过save_video_prompt保存")}}}}}};
    const Object patchSchema{{"type", "object"}, {"additionalProperties", false}, {"properties", patchProperties}};
    add("save_direction",
        "保存阶段产物。analysis/bible按字段合并，facts始终按id合并并保留用户决定。少量已有条目修改设置merge_arrays=true，scenes/shots/timeline按id合并字段、保留现顺序及未修改项，新id追加。默认false时这三个数组完整替换，可明确重排或删除。长镜表仍可stage分批暂存。P4共同时间和剪辑计划存shots/scenes/bible.edit_plan，总长按shots.duration核对。timeline用于真实media_id的采用剪辑，字幕按字幕轨保存，生成前无需虚构时间轴。analysis用structure/theme/characters/relationships/scenes/world/spacetime/visual/sound/emotion，bible用visual/space/sound。原文事实附quote，文档事实附source_media_id，用户决定附真实source_job_id和原话quote",
        {{"revision", Object{{"type", "integer"}}},
         {"patch", patchSchema},
         {"note", string()}, {"merge_arrays", Object{{"type", "boolean"}, {"default", false}}}},
        {"revision", "patch", "note"});
    add("stage_direction",
          "分批暂存导演阶段内容。patch与plan_id二选一，plan_id从独立提案精确取值，先全局后同草稿逐场展开，无需主Agent抄表。稳定draft_id跨轮复用，首次draft_revision=0。手写长表每批1至3镜。现有同id首次继承当前字段后覆盖本批字段，仅暂存id进入最终替换数组。项目在commit前保持实际版本。expected_counts只登记已确定完整性目标，镜数不作审美配额。P4计划写bible.edit_plan，图文/黑场独立计时，timeline仅真实媒体剪辑",
        {{"draft_id", string()}, {"revision", Object{{"type", "integer"}}},
           {"draft_revision", Object{{"type", "integer"}, {"minimum", 0}}}, {"patch", patchSchema}, {"plan_id", string()},
         {"expected_counts", Object{{"type", "object"}, {"additionalProperties", false},
             {"properties", Object{{"shots", Object{{"type", "integer"}, {"minimum", 0}}},
                 {"scenes", Object{{"type", "integer"}, {"minimum", 0}}},
                 {"facts", Object{{"type", "integer"}, {"minimum", 0}}},
                 {"timeline", Object{{"type", "integer"}, {"minimum", 0}}}}}}},
         {"expected_duration", Object{{"type", "number"}, {"exclusiveMinimum", 0}}}, {"note", string()}},
          {"draft_id", "revision", "draft_revision"});
    add("read_direction_draft", "读取暂存进度和版本。需要核对具体条目时指定 field、offset、limit，按页恢复后续工作",
        {{"draft_id", string()}, {"field", Object{{"type", "string"}, {"enum", Array{"shots", "scenes", "facts", "timeline", "analysis", "bible"}}}},
         {"offset", Object{{"type", "integer"}, {"minimum", 0}}},
         {"limit", Object{{"type", "integer"}, {"minimum", 1}, {"maximum", 8}}}}, {"draft_id"});
    add("commit_direction", "原生校验完整暂存稿的数量、时长及引用，再一次性提交镜表、时间轴和关联内容。失败保留暂存稿与当前项目，按错误继续暂存修复。成功回执包含真实数量、总长和新revision，重复提交复用结果",
        {{"draft_id", string()}, {"draft_revision", Object{{"type", "integer"}, {"minimum", 1}}}},
        {"draft_id", "draft_revision"});
    add("define_asset", "建立或更新资产设定，保留所有版本。asset_id可指定新资产稳定编号，更新和重试复用原编号。generation逐字段合并，省略字段保留原值；清空旧reference_asset_ids或reference_media_ids需对相应字段显式传入[]，新增一种参考不会自动清除另一种。generation独立控制参考板实际画幅和黑边，reference_asset_ids关联已采用基础图，reference_media_ids可明确使用同项目未通过历史候选作局部修复参考。provider_model可在已有授权与实际报价范围内显式选择read_canvas已配置image路线，默认继续独立用途路由；无效路线真实拒绝，尚有活动或未知请求时保持原key",
        {{"asset_id", string()}, {"title", string()}, {"kind", Object{{"type", "string"}, {"enum", Array{"character", "prop", "location", "sound"}}}},
         {"description", string()}, {"generation", generationSchema()}},
        {"title", "kind", "description"});
    add("select_asset_version", "选用项目已有资产候选。图像候选先以asset_id调用inspect_image并通过当前设定的实际像素审查，再记录选择依据。真实用户界面选用保留其确认，全部候选与历史继续保留",
        {{"revision", Object{{"type", "integer"}}}, {"asset_id", string()}, {"version_id", string()}, {"note", string()}},
        {"revision", "asset_id", "version_id", "note"});
    add("compile_shot", "编译并返回镜头的实际缺项、顺序参考和当前设计", {{"shot_id", string()}}, {"shot_id"});
    add("save_video_prompt", "按设计阶段已选模型专项保存当前镜头或视频节点的实际生成正文。先完整读取对应模型规则。切换模型后重新编译并核对参考",
        {{"target_id", string()}, {"prompt", string()}}, {"target_id", "prompt"});
    add("save_wan3_prompt", "按官方模板保存请求。target_id 接受摄影镜头S编号、画布视频node_id及项目generation_groups的G编号。shot_id兼容旧调用。核心任务和情节概要必需。保存回执标明目标类型及当前生成入口",
        {{"target_id", string()}, {"shot_id", string()}, {"prompt", string()}}, {"prompt"});
    add("enqueue_generation", "按设计阶段所选视频模型或当前图像用途服务真实排产，返回原生制作任务号。先核当前资产、分镜和设计准备状态",
        {{"target_id", string()}, {"purpose", string("asset / storyboard / video")}},
        {"target_id", "purpose"});
    add("enqueue_asset_batch", "将用户已确认的多项资产提交实际制作队列，返回逐项任务号与未提交原因。重复调用复用本轮原任务",
        {{"asset_ids", Object{{"type", "array"}, {"minItems", 1}, {"maxItems", 30},
                               {"uniqueItems", true}, {"items", string()}}}}, {"asset_ids"});
    add("inspect_image", "读取项目图片真实像素。资产检查传 asset_id，分镜检查传 shot_id，分别保存当前设定和媒体哈希绑定的逐项审查。采用资产前需当前通过，用户界面明确指定版本沿其选择执行",
        {{"media_id", string()}, {"criteria", string("具体检查布局、身份、造型、风格与缺项")},
         {"shot_id", string("分镜对应的摄影镜头编号")},
         {"asset_id", string("资产对应的角色、道具或场景编号，与shot_id分别使用")},
         {"reference_media_ids", Object{{"type", "array"}, {"maxItems", 3}, {"items", string()}}}},
        {"media_id", "criteria"});
    add("sample_media", "原生抽取图片或视频真实像素，返回显示时点、有序拼图与疑似黑边线索。可对拼图调用 inspect_image，原速和听检分别记录",
        {{"media_id", string()}, {"start", Object{{"type", "number"}, {"minimum", 0}}},
         {"end", Object{{"type", "number"}, {"exclusiveMinimum", 0}}},
         {"samples", Object{{"type", "integer"}, {"minimum", 2}, {"maximum", 24}}},
         {"times", Object{{"type", "array"}, {"minItems", 1}, {"maxItems", 24},
                           {"items", Object{{"type", "number"}, {"minimum", 0}}}}}}, {"media_id"});
    add("list_jobs", "读取真实任务进度、结果和失败原因", {}, {});
    add("resume_generation_job", "沿原任务号恢复结果待核对的已提交任务；明确未尝试提交的失败任务按原计划重新入队。已排队、执行或完成时直接返回现状",
        {{"job_id", string()}}, {"job_id"});
    add("inspect_media", "默认提交完整解码及原生抽帧技术检查。semantic=true使用账号独立成片语义审查并按账号原币账本计费，两版此新动作均固定走账号服务。按实际采样时点、原稿、场次和剪辑证据返回问题与repair，长段分窗。transcribe=true可核对实际转写。可指定reference_media_id及参考区间进行实际原片对照。采样、PCM、ASR及比较均不代签原速、实际听感或采用。未知任务保留原请求，可重复本工具沿原任务恢复；结果从list_jobs和read_project的film_review_states查看",
        {{"media_id", string()}, {"semantic", Object{{"type", "boolean"}, {"default", false}}},
         {"transcribe", Object{{"type", "boolean"}, {"default", false}}}, {"start", Object{{"type", "number"}, {"minimum", 0}}},
         {"end", Object{{"type", "number"}, {"exclusiveMinimum", 0}}}, {"reference_media_id", string()},
         {"reference_start", Object{{"type", "number"}, {"minimum", 0}}}, {"reference_end", Object{{"type", "number"}, {"exclusiveMinimum", 0}}}}, {"media_id"});
    add("assemble_rough_cut", "按已采用的原片版本组接粗剪，保留声音与字幕轨道", {}, {});
    add("export_review", "按当前时间轴导出真实审看版视频与交付包", {}, {});
    add("wait_for_jobs", "本地等待本项目已受理的非导演对话任务，默认30秒，任一任务完成、失败、取消或结果待核对即返回真实状态，截止仍返回当前状态。生成已排队或执行中时用此等待，避免频繁调用模型轮询resume_generation_job。本工具不提交、不恢复、不重新生成，等待可取消",
        {{"job_ids", Object{{"type", "array"}, {"minItems", 1}, {"items", string()}}},
         {"timeout_seconds", Object{{"type", "integer"}, {"minimum", 1}, {"maximum", 60}, {"default", 30}}}}, {"job_ids"});
    if (workspaceDocuments) {
        add(WorkspacePermissions::saveTool, "将用户要求的文档成果保存为当前项目中的 Markdown 或纯文本文件，返回可查看和另存的附件。相同内容重试复用已保存文件，修改稿保留旧版。",
            {{"filename", string("文件名，扩展名为 .md 或 .txt，不填路径")},
             {"content", string("要交付的完整文档正文")}}, {"filename", "content"});
        add(WorkspacePermissions::exportTool, "用户明确要求保存到选定工作区文件夹时，把本项目已生成的文档成果存为副本。按本机权限决定是否请求批准。拒绝后保持原件并继续其他工作。不要传目录或系统路径。",
            {{"media_id", string("已保存成果的 media_id")},
             {"filename", string("可选的新文件名，只改名称，保留原格式")}}, {"media_id"});
    }
    return {{"tools", tools}};
}
bool Engine::failedGenerationCandidate(Store &store, const QString &pid, const Object &job,
                                        const QString &target, const QString &purpose) {
    if (job["status"] != "succeeded" || !QStringList{"asset", "storyboard", "video"}.contains(purpose)) return false;
    const auto files = job["result"].toObject()["media"].toArray();
    if (files.isEmpty()) return false;
    const auto project = store.get(pid);
    const auto item = obj(project[purpose == "asset" ? "assets" : "shots"].toArray(), target);
    if (item.isEmpty() && purpose != "video") return false;
    const auto filmReviews = purpose == "video" ? FilmReview::states(project, store.media(pid)) : Array{};
    for (const auto &value : files) {
        const auto media = store.medium(value.toObject()["id"].toString(), pid);
        if (purpose == "video") {
            if (media["kind"] != "video") return false;
            Object latest;
            for (int index = filmReviews.size() - 1; index >= 0; --index)
                if (filmReviews[index].toObject()["media_id"] == media["id"]) { latest = filmReviews[index].toObject(); break; }
            if (latest["status"] != "needs_repair") return false;
            bool failureObserved = false;
            for (const auto &entry : latest["windows"].toArray()) {
                const auto window = entry.toObject(), binding = window["binding"].toObject();
                if (binding["media_id"] != media["id"] || binding["source_sha256"] != media["sha256"] ||
                    binding["design_basis"] != Store::contextHash(project)) continue;
                for (const auto &value : window["checks"].toArray()) {
                    const auto check = value.toObject();
                    failureObserved |= check["status"] == "failed" && !check["evidence"].toArray().isEmpty() &&
                        !check["repair"].toString().trimmed().isEmpty();
                }
            }
            if (!failureObserved) return false;
        } else {
            if (media["kind"] != "image") return false;
            const auto review = purpose == "asset" ? AssetReview::state(project, item, media)
                                                   : Store::storyboardReview(project, item, media);
            if (review["status"] != "failed") return false;
        }
        const auto actual = QString::fromLatin1(QCryptographicHash::hash(
            readBytes(store.mediaPath(media["id"].toString(), pid)), QCryptographicHash::Sha256).toHex());
        if (actual != media["sha256"].toString()) return false;
    }
    return true;
}
Object Engine::callTool(Store &store, const QString &pid, const QString &name, const Object &args,
                        Object &job, const Cancel &cancel) {
    if (job.value("delivery_media_resume").isObject() && QStringList{"enqueue_generation", "enqueue_asset_batch",
        "enqueue_canvas_generation", "enqueue_canvas_batch", "resume_generation_job", "propose_video_submission"}.contains(name))
        throw Failure("正在用已回片的原视频完成剪辑与导出。如需新生成，请先说明具体缺口和费用。");
    auto p = store.get(pid);
    auto requireDesignRules = [&](Object patch, bool force = false) {
        if (patch.contains("bible")) {
            auto merged = p["bible"].toObject();
            const auto changes = patch["bible"].toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) merged[it.key()] = it.value();
            patch["bible"] = merged;
        }
        if ((!force && !ModelSelection::needsDesign(p, patch)) || job["payload"].toObject()["actor"] == "codex") return;
        const auto selection = ModelSelection::state(p);
        check(selection["status"] == "selected", "请先完成设计阶段模型选择，再读取对应导演规则");
#if FBWX_DEVELOPER_BUILD
        if (!managedDirector(store, job)) check(job["model_rules_family"] == selection["family"] &&
            job["model_rules_selection_id"] == selection["selection_id"] &&
            job["model_rules_basis_hash"] == modelRulesBasis(Rules(skillRoot_), selection["family"].toString()),
            "模型相关设计开始前，请通过 read_director_rules 完整读取当前模型专项规则");
        else
#endif
        check(ProtectedDirector::rulesReady(job, selection), "当前模型规则尚未由导演服务核验，请继续原会话读取规则");
    };
    if (name == "plan_direction") {
        if (!job["id"].toString().isEmpty()) {
            const auto parent = store.job(job["id"].toString());
            check(parent["kind"] == "agent" && parent["project"] == pid && parent["payload"] == job["payload"], "独立设计的真实父任务范围不匹配");
        }
        requireDesignRules({}, args["complete"].toBool(true));
        const bool startingNew = args["plan_id"].toString().isEmpty() &&
                                 store.setting("active-direction-design-" + pid).isEmpty();
        if (startingNew && args["complete"].toBool(true) && p["source"].toString().trimmed().isEmpty()) {
            QSet<QString> sourceDocuments;
            for (const auto &value : p["facts"].toArray()) {
                const auto fact = value.toObject();
                const auto id = fact["source_media_id"].toString();
                if (fact["kind"] == "source_fact" && !id.isEmpty()) sourceDocuments.insert(id);
            }
            if (!sourceDocuments.isEmpty()) {
                auto ids = sourceDocuments.values();
                ids.sort();
                return {{"status", "needs_script_source"}, {"code", "DIRECTION_SCRIPT_SOURCE_NOT_SELECTED"},
                    {"source_document_ids", QJsonArray::fromStringList(ids)}, {"dispatch_state", "not_dispatched"},
                    {"instruction", "已定位原剧本文档。先 read_document 核对本集实际起止标记，再调用 select_script_source 选取本轮原文后继续独立设计。当前正式剧本为空，摘要与返修说明不能代替原文。已有草稿保留。"}};
            }
        }
        auto result = planDirection(store, pid, args, cancel, job["id"].toString());
        ProtectedDirector::mergeUsage(job, result["service_usage"].toArray());
        if (!job["id"].toString().isEmpty()) store.putJob(job);
        if (result["status"] == "unverified") {
            result["production_ready"] = false;
            if (!result["instruction"].isString())
                result["instruction"] = "先核对实际错误与原始回执。能局部完成的设计由主导演沿原草稿继续；只有原结构确需重新设计时，才对具体范围再次委派。";
            const auto diagnostic = store.setting("direction-design-plan-" + result["plan_id"].toString())["service_diagnostic"].toObject();
            if (diagnostic["code"] == "API_BUDGET_EXCEEDED" && diagnostic["error_status"] == 402 &&
                (!diagnostic.contains("billing") || diagnostic.value("billing").isNull()) && diagnostic["usage"].toObject().isEmpty()) {
                result["code"] = "API_BUDGET_EXCEEDED";
                result["error_status"] = 402;
                result["dispatch_state"] = "not_dispatched";
                result["recovery_instruction"] = "本次独立设计在模型派发前收到历史费用限制，原plan_id与请求键已保留。无需设置项目上限，核对服务状态与真实报价后从原任务恢复；该回执尚无可采用的逐场proposal。";
            }
        }
        return result;
    }
    if (name == "inspect_direction") {
        const auto parentId = job["id"].toString();
        if (!parentId.isEmpty()) {
            const auto parent = store.job(parentId);
            check(parent["kind"] == "agent" && parent["project"] == pid && parent["payload"] == job["payload"],
                  "设计审查的真实父导演任务与当前消息不匹配");
        }
        const auto scope = args["scope"].toString("design");
        check(scope == "design" || scope == "prepared_input", "导演审查scope无效");
        check(scope != "prepared_input" || !args["target_id"].toString().isEmpty(), "实际输入审查需target_id");
        Object result;
        try {
            result = scope == "prepared_input"
                ? inspectProductionInput(store, pid, args["target_id"].toString(), cancel, parentId)
                : inspectDirection(store, pid, args["shot_ids"].toArray(), cancel, parentId);
        } catch (const ServiceFailure &failure) {
            ProtectedDirector::mergeUsage(job, failure.diagnostic["service_usage"].toArray());
            if (!parentId.isEmpty()) store.putJob(job);
            throw;
        }
        ProtectedDirector::mergeUsage(job, result["service_usage"].toArray());
        if (!job["id"].toString().isEmpty()) store.putJob(job);
        return result;
    }
    if (name == "inspect_audio") {
        const auto medium = store.medium(args["media_id"].toString(), pid);
        check(QStringList{"video", "audio"}.contains(medium["kind"].toString()), "音轨检查需要本项目音频或视频");
        const auto file = store.mediaPath(medium["id"].toString(), pid);
        auto result = inspectAudio(file, ffmpeg(), args, cancel);
        check(result["source_sha256"] == medium["sha256"], "音轨检查期间媒体文件发生变化");
        result["media_id"] = medium["id"];
        result["project_context"] = Store::contextHash(p);
        auto observations = job["audio_observations"].toArray();
        observations.append(result);
        job["audio_observations"] = observations;
        if (!job["id"].toString().isEmpty()) store.putJob(job);
        check(!args.contains("transcribe") || args["transcribe"].isBool(), "transcribe需为布尔值");
        if (args["transcribe"].toBool()) {
            try {
                const auto start = result["start"].toDouble(), end = qMin(result["requested_end"].toDouble(), result["actual_end"].toDouble());
                check(result["status"] != "no_audio_track" && end > start, "当前区间没有可转写的实际音轨");
                QString channel = "mix";
                for (const auto &value : result["windows"].toArray()) {
                    const auto window = value.toObject();
                    if (window["mono_cancellation_candidate"].toBool()) {
                        channel = window["left_rms_dbfs"].toDouble(-100) >= window["right_rms_dbfs"].toDouble(-100) ? "left" : "right";
                        break;
                    }
                }
                const auto transcription = AudioTranscription::run(store, job, medium["id"].toString(), ffmpeg(),
                    {{"start", start}, {"end", end}, {"normalized_media_duration", result["normalized_media_duration"]}, {"channel_policy", channel}}, cancel);
                check(transcription["source_sha256"] == result["source_sha256"], "对白转写与PCM检查的实际原件不一致");
                result["transcription"] = transcription;
            } catch (const std::exception &error) {
                result["transcription"] = Object{{"status", "unverified"}, {"error", Access::publicText(QString::fromUtf8(error.what()))},
                    {"source_sha256", result["source_sha256"]}, {"listening", "NOT_LISTENED_NOT_ADOPTED"}};
            }
            observations[observations.size() - 1] = result;
            job["audio_observations"] = observations;
            if (!job["id"].toString().isEmpty()) store.putJob(job);
        }
        return result;
    }
    if (name == "sample_media") {
        auto observation = sampleMedium(store, pid, args["media_id"].toString(), args, cancel);
        auto observations = job["media_observations"].toArray();
        observations.append(observation);
        job["media_observations"] = observations;
        if (!job["id"].toString().isEmpty()) store.putJob(job);
        return observation;
    }
    if (name == "wait_for_jobs") {
        check(args["job_ids"].isArray() && !args["job_ids"].toArray().isEmpty(), "job_ids需为本项目非导演任务编号列表");
        check(!args.contains("timeout_seconds") || args["timeout_seconds"].isDouble(), "timeout_seconds需为1至60的整数");
        const auto seconds = args.contains("timeout_seconds") ? args["timeout_seconds"].toInt(-1) : 30;
        check(seconds >= 1 && seconds <= 60, "timeout_seconds需为1至60的整数");
        QStringList ids;
        for (const auto &value : args["job_ids"].toArray()) {
            check(value.isString() && !value.toString().trimmed().isEmpty(), "job_ids每项需有真实任务编号");
            const auto target = store.job(value.toString());
            check(target["project"] == pid && target["kind"] != "agent", "等待仅接受本项目非导演对话任务 · " + value.toString());
            if (!ids.contains(value.toString())) ids.append(value.toString());
        }
        QElapsedTimer timer; timer.start();
        for (;;) {
            check(!cancel || !cancel->load(), "本地等待已停止，原任务状态保持");
            Array jobs; bool settled = false;
            for (const auto &id : ids) {
                const auto target = store.job(id);
                check(target["project"] == pid && target["kind"] != "agent", "等待任务归属已改变，请重新核对");
                jobs.append(publicJob(target));
                settled = settled || QStringList{"succeeded", "failed", "cancelled", "unknown"}.contains(target["status"].toString());
            }
            const auto expired = timer.elapsed() >= seconds * 1000;
            if (settled || expired) {
                job["direction_stage_wait_jobs"] = QJsonArray::fromStringList(ids);
                return {{"jobs", jobs}, {"timed_out", expired && !settled}, {"elapsed_seconds", timer.elapsed() / 1000.}};
            }
            const auto delay = int(qMin<qint64>(100, seconds * 1000 - timer.elapsed()));
            if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
                QEventLoop events; QTimer::singleShot(qMax(1, delay), &events, &QEventLoop::quit); events.exec();
            } else QThread::msleep(qMax(1, delay));
        }
    }
    if (name == "resume_generation_job") {
        auto original = store.job(args["job_id"].toString());
        check(!original.isEmpty(), "找不到该生成任务，请用 list_jobs 核对任务号");
        check(original["project"] == pid && original["kind"] == "generation",
              "生成任务不属于当前项目（该任务属于 " + original["project"].toString() + "）");
        if (QStringList{"queued", "running", "succeeded"}.contains(original["status"].toString())) return publicJob(original);
        // Engine::resume decides whether the original job is safe to requeue.
        resume(original["id"].toString());
        return publicJob(store.job(original["id"].toString()));
    }
    if (name == "select_storyboard") {
        // 分镜图资产已暂停生产：不要求图片、不报错，文字分镜与后续制作继续。
        if (store.storyboardImagesPaused())
            return Object{{"status", "paused"}, {"shot_id", args["shot_id"]},
                          {"note", "当前应用暂停分镜图资产生产；文字分镜、资产与视频制作继续，无需选择分镜图"}};
        check(args["revision"].toInt(-1) == p["revision"].toInt(), "项目已更新，请核对最新版本");
        check(store.medium(args["media_id"].toString(), pid)["kind"] == "image", "分镜需为本项目实际图片");
        check(!args["note"].toString().trimmed().isEmpty(), "请填写实际图文核对依据");
        const bool manual = job["payload"].toObject()["actor"] == "codex";
        const auto medium = store.medium(args["media_id"].toString(), pid);
        auto shots = p["shots"].toArray();
        auto reviews = p["reviews"].toArray();
        bool found = false;
        for (int i = 0; i < shots.size(); ++i) {
            auto shot = shots[i].toObject();
            if (shot["id"] != args["shot_id"]) continue;
            const auto audit = Store::storyboardReview(p, shot, medium);
            check(manual || audit["status"] == "passed", "请传 shot_id 调用 inspect_image，完成当前分镜逐项审查和返修后采用");
            if (shot["storyboard"] == args["media_id"] && shot["imageReview"] == args["note"])
                return {{"revision", p["revision"]}, {"shot_id", shot["id"]}};
            shot["storyboard"] = args["media_id"];
            shot["imageReview"] = args["note"];
            shot["storyboard_review"] = Object{{"actor", "director"}, {"media_id", args["media_id"]}, {"note", args["note"]}};
            if (manual) reviews.append(Object{{"id", uid("review")}, {"kind", "storyboard"}, {"target", shot["id"]},
                {"media_id", medium["id"]}, {"media_sha256", medium["sha256"]},
                {"design_basis", Store::storyboardBasis(p, shot)}, {"status", "passed"},
                {"actor", "codex"}, {"method", "direct_pixel_review"}, {"evidence", args["note"]}});
            shots[i] = shot;
            found = true;
        }
        check(found, "镜头不存在");
        const auto saved = store.save(pid, p["revision"].toInt(), {{"shots", shots}, {"reviews", reviews}}, "保存实际分镜与导演核对记录");
        return {{"revision", saved["revision"]}, {"shot_id", args["shot_id"]}, {"media_id", args["media_id"]}};
    }
    if (name == "create_contact_sheet") {
        auto state = store.canvas(pid);
        check(args["canvas_revision"].toInt(-1) == state["revision"].toInt(0), "请使用最新 canvas_revision");
        const auto nodeId = args["node_id"].toString();
        check(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(nodeId).hasMatch(), "版式节点编号无效");
        auto document = state["document"].toObject();
        const Object options{{"nodes", args["node_ids"]}, {"node_id", nodeId}, {"width", args["width"]},
            {"height", args["height"]}, {"columns", args["columns"]}, {"margin", 24}, {"gap", 16}, {"labels", true}, {"fit", "contain"}};
        auto requests = state["sheet_requests"].toObject();
        if (!CanvasCore::node(document, nodeId).isEmpty()) {
            check(requests[nodeId] == digest(options), "此版式编号已有其他内容，请在画布编辑或使用新编号");
            return {{"node_id", nodeId}, {"canvas_revision", state["revision"]}};
        }
        state["document"] = CanvasCore::operation(document, "contact_sheet", options)["doc"];
        requests[nodeId] = digest(options);
        state["sheet_requests"] = requests;
        state = store.saveCanvas(pid, args["canvas_revision"].toInt(), state);
        return {{"node_id", nodeId}, {"canvas_revision", state["revision"]}};
    }
    if (name == "render_canvas_layout") {
        const auto state = store.canvas(pid);
        const auto bytes = CanvasCore::renderLayout(store, pid, state, args["node_id"].toString());
        const auto hash = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        for (const auto &value : store.media(pid)) {
            const auto existing = value.toObject();
            if (existing["sha256"] == hash)
                return {{"media_id", existing["id"]}, {"width", existing["width"]}, {"height", existing["height"]}, {"node_id", args["node_id"]}};
        }
        const auto path = store.root() + "/work/" + uid("layout") + ".png";
        writeBytes(path, bytes);
        auto metadata = probeMedia(path, ffmpeg());
        metadata["name"] = args["name"].toString("本地版式") + ".png";
        const auto medium = store.ingest(pid, path, metadata);
        QFile::remove(path);
        return {{"media_id", medium["id"]}, {"width", medium["width"]}, {"height", medium["height"]}, {"node_id", args["node_id"]}};
    }
    if (name == "inspect_image") {
        check(args["shot_id"].toString().isEmpty() || args["asset_id"].toString().isEmpty(), "请分别检查资产和摄影分镜");
        if (!args["asset_id"].toString().isEmpty()) {
            ProtectedDirector::requireAssetWorkCandidate(store, job, args["asset_id"].toString(), args["media_id"].toString());
            const auto result = inspectAsset(store, pid, args, job, cancel);
            ProtectedDirector::trackAssetReview(job, store.get(pid), result);
            return result;
        }
        if (args["shot_id"].toString().isEmpty()) return inspectImage(store, pid, args, job, cancel);
        const auto shot = obj(p["shots"].toArray(), args["shot_id"].toString());
        check(!shot.isEmpty(), "镜头不存在");
        const auto medium = store.medium(args["media_id"].toString(), pid);
        auto auditJob = enqueueStoryboardReview(store, pid, shot["id"].toString(), medium["id"].toString(), {}, args["criteria"].toString(), job);
        auto pendingResult = [&] {
            return Object{{"status", "unverified"}, {"pending", true}, {"job_id", auditJob["id"]}, {"job_status", auditJob["status"]},
                {"shot_id", shot["id"]}, {"media_id", medium["id"]}, {"audit_protocol", auditJob["payload"].toObject().value("audit_protocol").toInt(3)},
                {"evidence", "原图审任务正在执行或等待原请求核对，请使用该任务号等待或恢复，费用以该任务实际回执为准"}};
        };
        auto finish = [&](Object result) {
            ProtectedDirector::mergeUsage(job, auditJob["service_usage"].toArray());
            auto observations = job["image_observations"].toArray(); const auto observation = auditJob["storyboard_observation"].toObject();
            if (!observation.isEmpty() && !observations.contains(observation)) observations.append(observation);
            job["image_observations"] = observations;
            if (!job["id"].toString().isEmpty()) store.putJob(job);
            result["job_id"] = auditJob["id"]; result["job_status"] = auditJob["status"]; return result;
        };
        if (auditJob["status"] == "succeeded") return finish(auditJob["result"].toObject());
        if (auditJob["status"] == "running") return finish(pendingResult());
        if (auditJob["status"] == "unknown" || (auditJob["status"] == "cancelled" && !auditJob.value("storyboard_review_pending").toObject().isEmpty())) {
            if (!managedDirector(store, auditJob)) return finish(pendingResult());
            const auto pending = auditJob.value("storyboard_review_pending").toObject();
            const auto binding = store.setting("protected-review-identity-" + pending["run_id"].toString());
            if (pending["request_id"].toString().isEmpty() || binding["input_hash"].toString().isEmpty() ||
                binding["account_id"] != store.setting("canvas-session")["account_id"]) return finish(pendingResult());
        }
        auto running = auditJob;
        if (!job["id"].toString().isEmpty()) running["inline_parent_job"] = job["id"];
        running["status"] = "running"; running["started"] = nowSeconds(); running.remove("finished");
        if (!store.compareSetJob(auditJob, running)) { auditJob = store.job(auditJob["id"].toString()); return finish(pendingResult()); }
        auditJob = running;
        Object result;
        try { result = reviewStoryboard(store, auditJob, cancel); }
        catch (const std::exception &error) {
            auditJob["status"] = auditJob.value("storyboard_review_pending").toObject().isEmpty() ? "failed" : "unknown";
            auditJob["error"] = Access::publicText(QString::fromUtf8(error.what())); auditJob["finished"] = nowSeconds(); store.putJob(auditJob); throw;
        }
        auditJob["result"] = result;
        auditJob["status"] = !auditJob.value("storyboard_review_pending").toObject().isEmpty() ? "unknown"
            : cancel && cancel->load() ? "cancelled" : "succeeded";
        auditJob["finished"] = nowSeconds(); store.putJob(auditJob);
        if (auditJob["status"] == "unknown" || (auditJob["status"] == "cancelled" && !auditJob.value("storyboard_review_pending").toObject().isEmpty())) { auto output = pendingResult(); output["result"] = result; return finish(output); }
        return finish(result);
    }
    if (name == "read_document")
        return Documents::excerpt(store, pid, args["media_id"].toString(), args["offset"].toInt());
    if (name == WorkspacePermissions::saveTool) {
        const auto run = job["id"].toString();
        check(job["project"] == pid && job["kind"] == "agent" &&
              WorkspacePermissions::enabledForJob(job) && !run.isEmpty(),
              "当前导演线路未开放文档交付工具");
        check(args.size() == 2 && args["filename"].isString() && args["content"].isString(), "文档需要文件名和正文");
        const auto filename = args["filename"].toString();
        static const QRegularExpression validName(
            R"(\A[\p{L}\p{N}][\p{L}\p{N} _-]{0,89}\.(?:md|txt)\z)",
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        static const QRegularExpression deviceName(R"(\A(?:CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])\.)",
            QRegularExpression::CaseInsensitiveOption);
        check(validName.match(filename).hasMatch() && !deviceName.match(filename).hasMatch(), "请使用普通的 Markdown 或 TXT 文件名");
        const auto content = args["content"].toString();
        const auto bytes = content.toUtf8();
        check(!content.trimmed().isEmpty() && !content.contains(QChar::Null) && bytes.size() <= 256 * 1024,
              "文档正文需为 256 KB 以内的非空文本");
        const auto sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const auto receipt = [](const Object &media, bool reused) {
            return Object{{"status", "saved"}, {"media_id", media["id"]}, {"filename", media["name"]},
                {"sha256", media["sha256"]}, {"bytes", media["bytes"]}, {"reused", reused}};
        };
        for (const auto &value : store.media(pid)) {
            const auto existing = value.toObject();
            if (existing["workspace_run"] == run && existing["name"] == filename && existing["sha256"] == sha) {
                check(readBytes(store.mediaPath(existing["id"].toString(), pid)) == bytes, "原文档内容与保存回执不一致");
                return receipt(existing, true);
            }
        }
        QTemporaryDir scratch;
        check(scratch.isValid(), "无法准备文档保存");
        const auto path = scratch.filePath("document." + QFileInfo(filename).suffix().toLower());
        writeBytes(path, bytes);
        return receipt(store.ingest(pid, path, {{"kind", "document"}, {"name", filename}, {"workspace_run", run}}), false);
    }
    if (name == "select_script_source") {
        const auto media = store.medium(args["media_id"].toString(), pid);
        check(media["kind"] == "document", "剧本来源需为本项目文档");
        const auto text = Documents::read(store.mediaPath(media["id"].toString(), pid))["text"].toString();
        const auto startMarker = args["start_marker"].toString(), endMarker = args["end_marker"].toString();
        check(!startMarker.isEmpty(), "请指定剧本起始标记");
        const auto start = text.indexOf(startMarker);
        const auto end = endMarker.isEmpty() ? text.size() : text.indexOf(endMarker, start + startMarker.size());
        check(start >= 0 && end > start, "文档中没有找到所需的剧本起止标记");
        const auto selected = text.mid(start, end - start).trimmed();
        Object patch{{"source", selected}};
        auto facts = p["facts"].toArray(); bool linked = false;
        for (int index = 0; index < facts.size(); ++index) {
            auto fact = facts[index].toObject();
            const auto quote = fact["quote"].toString();
            if (fact["kind"] == "source_fact" && fact["source_media_id"].toString().isEmpty() &&
                !quote.isEmpty() && !selected.contains(quote) && text.contains(quote)) {
                fact["source_media_id"] = media["id"]; facts[index] = fact; linked = true;
            }
        }
        if (linked) patch["facts"] = facts;
        return store.save(pid, args["revision"].toInt(), patch,
                          "从原始文档选取本集剧本", true);
    }
    if (name == "propose_video_submission")
        return VideoSubmission::estimate(store, pid, args.value("target_ids").toArray());
    if (name == "allow_bounded_trial") {
        // Never trust args for actor, human quote, identity, or the authorization job.
        const QSet<QString> allowed{"revision", "review_id", "target_id", "hypothesis", "action_id"};
        for (auto it = args.begin(); it != args.end(); ++it) check(allowed.contains(it.key()), "自主试片不接受来源原话、actor或额外授权参数");
        const auto target = args["target_id"].toString();
        const auto document = store.canvas(pid)["document"].toObject();
        const auto prepared = CanvasCore::node(document, target)["type"] == "video"
            ? prepareCanvas(store, pid, target) : store.compile(pid, target);
        check(!prepared["prompt"].toString().trimmed().isEmpty(), "请先保存真实模型正文");
        const auto saved = store.recordDirectionTrial(pid, args["revision"].toInt(-1), args["review_id"].toString(), Array{target},
            args["hypothesis"].toString(), args["action_id"].toString(), DirectionTrial::Actor::DelegatedAutonomy, {}, {}, {}, job["id"].toString());
        Object decision;
        for (const auto &value : saved["reviews"].toArray())
            if (value.toObject()["kind"] == "direction_trial" && value.toObject()["action_id"] == args["action_id"]) decision = value.toObject();
        return {{"status", "trial_allowed"}, {"decision", decision}, {"not_video_submission_authorization", true},
            {"continuation", "normal_authorized_generation_and_inspection_only"}};
    }
    if (name == "request_direction_trial_confirmation")
        return store.requestDirectionTrialConfirmation(pid, args["revision"].toInt(-1), args["review_id"].toString(),
            args["target_ids"].toArray(), job["id"].toString());
    if (name == "select_video_model") {
        check(!args.contains("mode") || args.value("mode").isString(), "模型选择mode需为explicit_user或director_proposal");
        const auto mode = args.value("mode").toString("explicit_user");
        check(QStringList{"explicit_user", "director_proposal"}.contains(mode), "未知模型选择mode");
        const auto currentSelection = ModelSelection::state(p);
        const auto selectedFamily = ModelSelection::family(args["family"].toString());
        const auto route = args.contains("route") ? args["route"].toString() :
            currentSelection["family"] == selectedFamily ? currentSelection["route"].toString() : QString();
        const auto models = canvasModels(store);
        if (!route.isEmpty()) {
            auto candidate = p;
            auto bible = candidate["bible"].toObject();
            bible["video_model_selection"] = Object{{"family", selectedFamily}, {"route", route}, {"selection_id", "pending"}};
            candidate["bible"] = bible;
            ModelSelection::requireRoute(candidate, route, models);
        }
        auto sourceId = args.value("source_job_id").toString().trimmed();
        if (sourceId.isEmpty()) sourceId = job.value("id").toString();
        const Object evidence = mode == "director_proposal"
            ? Object{{"actor", "director_proposal"}, {"source_job_id", job.value("id")}}
            : Object{{"source_job_id", sourceId}, {"quote", args.value("quote")}};
        const auto saved = ModelSelection::choose(store, pid, args["revision"].toInt(-1), selectedFamily, route, evidence);
        return {{"revision", saved["revision"]}, {"video_model_selection", ModelSelection::state(saved)}};
    }
    if (name == "import_director_plan") {
        check(args["revision"].toInt(-1) == p["revision"].toInt(), "项目已更新，请读取最新 revision 后导入");
        const auto media = store.medium(args["media_id"].toString(), pid);
        check(media["kind"] == "document", "导演执行稿需为项目文档");
        const auto text = Documents::read(store.mediaPath(media["id"].toString(), pid))["text"].toString();
        QJsonParseError error;
        const auto plan = QJsonDocument::fromJson(text.toUtf8(), &error).object();
        check(error.error == QJsonParseError::NoError && plan["schema"] == "fbwx-director-plan/1" && plan["patch"].isObject(),
              "导演执行稿格式需为 fbwx-director-plan/1 JSON");
        auto patch = plan["patch"].toObject();
        for (auto it = patch.begin(); it != patch.end(); ++it)
            check(QStringList{"analysis", "bible", "facts", "scenes", "shots", "timeline", "assets"}.contains(it.key()),
                  "导演执行稿字段不支持 " + it.key());
        for (const auto key : {"analysis", "bible"}) if (patch.contains(key)) {
            check(patch[key].isObject(), QString(key) + " 需为对象");
            auto merged = p[key].toObject();
            const auto changes = patch[key].toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) merged[it.key()] = it.value();
            patch[key] = merged;
        }
        if (patch.contains("assets")) {
            check(patch["assets"].isArray(), "执行稿 assets 需为列表");
            auto assets = p["assets"].toArray();
            for (const auto &value : patch["assets"].toArray()) {
                const auto incoming = value.toObject();
                check(!incoming["id"].toString().isEmpty(), "执行稿资产缺少稳定编号");
                auto merged = obj(assets, incoming["id"].toString());
                if (merged.isEmpty()) merged = {{"id", incoming["id"]}, {"versions", Array{}}, {"adopted", ""}};
                for (auto it = incoming.begin(); it != incoming.end(); ++it)
                    if (it.key() != "versions" && it.key() != "adopted") merged[it.key()] = it.value();
                bool replaced = false;
                for (int i = 0; i < assets.size(); ++i) if (assets[i].toObject()["id"] == incoming["id"]) { assets[i] = merged; replaced = true; }
                if (!replaced) assets.append(merged);
            }
            patch["assets"] = assets;
        }
        requireDesignRules(patch);
        const auto saved = store.save(pid, args["revision"].toInt(), patch, "导入导演执行稿", true);
        Object counts;
        for (const auto key : {"assets", "shots", "scenes", "facts", "timeline"})
            counts[key] = saved[key].toArray().size();
        double duration = 0;
        for (const auto &shot : saved["shots"].toArray()) duration += shot.toObject()["duration"].toDouble();
        return {{"project_id", pid}, {"revision", saved["revision"]}, {"spec", saved["spec"]},
                {"counts", counts}, {"shot_duration", duration}, {"source_length", saved["source"].toString().size()},
                {"imported_patch_sha256", digest(plan["patch"].toObject())},
                {"analysis_fields", QJsonArray::fromStringList(saved["analysis"].toObject().keys())},
                {"bible_fields", QJsonArray::fromStringList(saved["bible"].toObject().keys())}};
    }
    if (name == "select_asset_version") {
        check(args["revision"].toInt(-1) == p["revision"].toInt(), "项目已更新，请读取最新 revision 后选择候选");
        const auto aid = args["asset_id"].toString(), vid = args["version_id"].toString();
        const bool manual = Access::developmentBuild() && job["payload"].toObject()["actor"] == "codex";
        check(!args["note"].toString().trimmed().isEmpty(), "请记录实际图片选择依据");
        auto assets = p["assets"].toArray();
        bool found = false;
        for (int i = 0; i < assets.size(); ++i) {
            auto asset = assets[i].toObject();
            if (asset["id"] != aid) continue;
            const auto version = obj(asset["versions"].toArray(), vid);
            check(!version.isEmpty(), "资产候选版本不存在");
            ProtectedDirector::requireUnchangedAssetChoice(job, asset, vid);
            const auto medium = store.medium(version["media_id"].toString(), pid);
            ProtectedDirector::requireAssetWorkCandidate(store, job, aid, medium["id"].toString(), true);
            const auto tracked = job.value("asset_selection_candidates").toObject().value(aid).toObject();
            const bool trackedCompletion = tracked["version_id"] == vid || tracked["reviewed_versions"].toObject().contains(vid);
            if (!manual || trackedCompletion || !job.value("asset_work_scope").toObject().isEmpty()) AssetReview::requirePassed(store, p, asset, medium);
            if (asset["adopted"] == vid) {
                ProtectedDirector::trackAssetChoice(job, aid, vid);
                return {{"revision", p["revision"]}, {"asset_id", aid}, {"version_id", vid}};
            }
            asset["adopted"] = vid;
            asset["selection"] = Object{{"actor", manual ? "codex" : "director"}, {"note", args["note"]},
                {"design_basis", AssetReview::basis(p, asset)},
                {"source_job_id", job["id"]}, {"media_id", version["media_id"]}, {"at", nowSeconds()}};
            assets[i] = asset;
            found = true;
        }
        check(found, "资产不存在");
        const auto saved = store.save(pid, p["revision"].toInt(), {{"assets", assets}}, "导演选择制作候选", !manual);
        ProtectedDirector::trackAssetChoice(job, aid, vid);
        return {{"revision", saved["revision"]}, {"asset_id", aid}, {"version_id", vid}};
    }
    if (name == "read_director_rules") {
        const bool local = job["director_orchestration"] == "harness-local-v1" ||
                           job["director_orchestration"] == "harness-shared-v1";
        check(local || (Access::developmentBuild() && !managedDirector(store, job)), "当前导演路径不允许外部读取规则");
        const auto selection = ModelSelection::state(p);
        auto model = args["model"].toString().trimmed();
        if (model.isEmpty()) model = selection["family"].toString();
        const auto rules = local ? LocalDirectorTurn::openRules(store) : Rules(skillRoot_);
        auto result = rules.read(args["stage"].toString(), args["offset"].toInt(), args["document"].toString(), model);
        const bool matching = selection["status"] == "selected" && ModelSelection::family(model) == selection["family"];
        result["model_selection"] = selection;
        result["model_matches_selection"] = matching;
        if (matching) {
            const QMap<QString, QString> documents{{"wan3", "references/wan3-execution.md"},
                {"sd2.5", "references/seedance25-auto-production.md"}, {"h3", "references/h3-execution.md"}};
            const auto sources = modelRuleSources(rules, selection["family"].toString());
            const auto rulesBasis = digest(sources);
            if (job["model_rules_current_selection_id"] != selection["selection_id"] || job["model_rules_basis_hash"] != rulesBasis) {
                job["director_rule_reads"] = Object{};
                job.remove("model_rules_family");
                job.remove("model_rules_selection_id");
                job.remove("wan_skill_read");
                job.remove("wan_skill_hash");
                job.remove("wan_rules_selection_id");
                if (local) job.remove("protected_rule_proof");
            }
            job["model_rules_current_selection_id"] = selection["selection_id"];
            job["model_rules_basis_hash"] = rulesBasis;
            auto records = job["director_rule_reads"].toObject();
            const bool modelComplete = recordRuleCoverage(records, result, documents.value(selection["family"].toString()));
            bool complete = modelComplete;
            if (selection["family"] == "wan3") {
                complete = recordRuleCoverage(records, result, "references/wan3-official.md") && modelComplete;
                if (complete) {
                    job["wan_skill_read"] = true;
                    job["wan_skill_hash"] = records["references/wan3-official.md"].toObject()["sha256"];
                    job["wan_rules_selection_id"] = selection["selection_id"];
                }
            }
            job["director_rule_reads"] = records;
            if (complete) {
                job["model_rules_family"] = selection["family"];
                job["model_rules_selection_id"] = selection["selection_id"];
                if (local) {
                    Object proof{{"scope", "model_rules"}, {"coverage", true}, {"role", "main"}, {"run_id", job["id"]},
                        {"selection_id", selection["selection_id"]}, {"family", selection["family"]}, {"rules_basis", rulesBasis},
                        {"source_hashes", sources}, {"source", "local_bundle"}};
                    if (job["wan_skill_read"].toBool()) proof["wan_skill_hash"] = job["wan_skill_hash"];
                    job["protected_rule_proof"] = proof;
                }
            }
            result["model_rules_complete"] = complete;
            if (!job["id"].toString().isEmpty()) store.putJob(job);
        }
        return result;
    }
    if (name == "read_project") {
        const auto media = store.media(pid);
        Array reviewStates;
        for (const auto &value : media) {
            const auto item = value.toObject();
            if (item["kind"] != "document") reviewStates.append(Store::reviewState(p, item));
        }
        Array storyboardStates;
        for (const auto &value : p["shots"].toArray()) {
            const auto shot = value.toObject();
            if (shot["storyboard"].toString().isEmpty()) continue;
            auto review = Store::storyboardReview(p, shot, store.medium(shot["storyboard"].toString(), pid));
            review["shot_id"] = shot["id"];
            storyboardStates.append(review);
        }
        Array assetCandidateStates;
        for (const auto &value : p["assets"].toArray()) {
            const auto asset = value.toObject();
            const auto designBasis = AssetReview::basis(p, asset);
            for (const auto &entry : asset["versions"].toArray()) {
                const auto version = entry.toObject();
                const auto medium = store.medium(version["media_id"].toString(), pid);
                const auto review = AssetReview::state(p, asset, medium);
                Object state{{"asset_id", asset["id"]}, {"version_id", version["id"]}, {"media_id", medium["id"]},
                    {"media_sha256", medium["sha256"]}, {"media_kind", medium["kind"]}, {"design_basis", designBasis},
                    {"status", review.contains("id") ? review["status"] : QJsonValue("not_reviewed")}};
                if (review.contains("id")) {
                    state["review_id"] = review["id"];
                    state["review_design_basis"] = review["design_basis"];
                    state["review_media_sha256"] = review["media_sha256"];
                }
                if (review.contains("recorded_status")) state["recorded_status"] = review["recorded_status"];
                assetCandidateStates.append(state);
            }
        }
        Object result{{"project", p}, {"media", media}, {"media_review_states", reviewStates},
            {"asset_candidate_review_states", assetCandidateStates},
            {"storyboard_review_states", storyboardStates}, {"direction_review_states", DirectionReview::states(p)},
            {"film_review_states", FilmReview::states(p, media)},
            {"storyboard_input_mode", store.storyboardInputState(p)},
            {"video_model_selection", ModelSelection::state(p)}, {"canvas",store.canvas(pid)}};
        const auto billing = Billing::summarize(p, store.jobs(pid));
        const auto billingTotals = billing["totals"].toObject();
        Object totals;
        for (auto currency = billingTotals.begin(); currency != billingTotals.end(); ++currency) {
            const auto values = currency.value().toObject();
            Object amounts;
            for (const auto &field : {"metered", "reserved", "charged", "refunded"}) {
                const auto value = values[field].isDouble() ? values[field] : QJsonValue(QJsonValue::Null);
                amounts[field] = Object{{"micros", value}, {"amount", Billing::amount(value, currency.key())}};
            }
            totals[currency.key()] = amounts;
        }
        result["billing_summary"] = Object{{"schema", "project-billing-summary/1"}, {"totals", totals},
            {"pending", billing["pending"]}, {"legacy", billing["legacy"]},
            {"deduplicated_receipts", billing["rows"].toArray().size()},
            {"instruction", "金额直接引用各币种amount。按用量计费、预留、已确认扣款与退款分别报告。null及待回执保留未核验。"}};
        ProtectedDirector::trackAssetReadback(job, p);
        result["asset_work_scope_registration"] = ProtectedDirector::assetWorkScopeGuide();
        const auto work = ProtectedDirector::assetWorkScopeState(store, job);
        if (!work.isEmpty()) result["run_asset_work_scope"] = work;
        return result;
    }
    if (name == "read_chat") {
        Array history;
        const auto jobs = store.jobs(pid);
        QList<Object> chronological;
        for (const auto &value : jobs) chronological.append(value.toObject());
        std::stable_sort(chronological.begin(), chronological.end(), [](const Object &left, const Object &right) {
            return left["created"].toDouble() < right["created"].toDouble();
        });
        for (const auto &prior : chronological) {
            if (prior["kind"] != "agent" || prior["id"] == job["id"]) continue;
            Array failures;
            for (const auto &action : prior["result"].toObject().value("actions").toArray(prior["actions"].toArray()))
                if (action.toObject()["status"] == "failed") failures.append(action);
            history.append(Object{{"job_id", prior["id"]}, {"status", prior["status"]},
                {"actor", prior["payload"].toObject()["actor"].toString("user")},
                {"user", prior["payload"].toObject()["text"]},
                {"assistant", prior["payload"].toObject()["local_answer"].toBool() ? QString{} :
                    Access::publicText(ProductionOverview::directorSummary(prior))}, {"failures", failures}});
        }
        const auto offset = args["offset"].toInt(0), limit = args["limit"].toInt(4);
        check(offset >= 0 && offset <= history.size() && limit > 0 && limit <= 8, "聊天读取 offset/limit 无效");
        Array page;
        for (int i = offset; i < qMin(int(history.size()), offset + limit); ++i) page.append(history[i]);
        return {{"messages", page}, {"total", history.size()},
                {"next_offset", offset + limit < history.size() ? QJsonValue(offset + limit) : QJsonValue()}};
    }
    if (name == "update_project_settings") {
        check(args["changes"].isObject() && !args["changes"].toObject().isEmpty(), "请提供要修改的制作规格");
        check(args["revision"].isDouble() && args["revision"].toInt(-1) == p["revision"].toInt(),
              "项目已更新，请重新读取当前版本后保存规格");
        auto spec = p["spec"].toObject();
        const auto changes = args["changes"].toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            check(QStringList{"kind", "width", "height", "fps", "targetDuration"}.contains(it.key()),
                  "不支持的制作规格字段 " + it.key());
            spec[it.key()] = it.value();
        }
        if (spec == p["spec"].toObject())
            return p;
        return store.save(pid, args["revision"].toInt(), {{"spec", spec}}, "导演 Agent 更新制作规格", true);
    }
    if(name=="read_canvas") {
#if !FBWX_DEVELOPER_BUILD
        if (ProtectedMedia::cachedCatalog(store).isEmpty() && QThread::currentThread() != QCoreApplication::instance()->thread())
            ProtectedMedia::catalog(store, cancel, protectedMediaTransport_);
#endif
        auto state=store.canvas(pid);
        if(state.isEmpty()) state={{"revision",0},{"document",CanvasCore::fresh(p["title"].toString())},{"local_media",Object{}}};
        state["canvas_revision"]=state.value("revision");
        state["project_revision"]=p["revision"];
        state["models"]=canvasModels(store);
        return state;
    }
    if (name == "attach_canvas_media") {
        auto state = store.canvas(pid);
        check(args["canvas_revision"].toInt(-1) == state.value("revision").toInt(0), "请使用最新 canvas_revision");
        const auto nodeId = args["node_id"].toString();
        check(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(nodeId).hasMatch(), "node_id 格式无效");
        auto document = state.isEmpty() ? CanvasCore::fresh(p["title"].toString()) : state["document"].toObject();
        auto media = store.medium(args["media_id"].toString(), pid);
        check(QStringList{"image", "video", "audio"}.contains(media["kind"].toString()), "请选择图片、视频或声音素材");
        const auto existing = CanvasCore::node(document, nodeId);
        check(existing.isEmpty() || existing["type"] == "asset", "此 node_id 已用于其他类型节点");
        auto alias = existing["data"].toObject()["media"].toObject()["id"].toString();
        if (alias.isEmpty()) alias = QUuid::createUuid().toString(QUuid::Id128);
        auto mapping = state["local_media"].toObject();
        mapping[alias] = media["id"];
        media["id"] = alias;
        media.remove("file");
        media.remove("source_url");
        auto data = existing["data"].toObject();
        data["media"] = media;
        data["name"] = args["name"].toString(media["name"].toString());
        auto nodes = document["nodes"].toArray();
        Object node{{"id", nodeId}, {"type", "asset"}, {"data", data},
                    {"x", existing["x"].toDouble((nodes.size() % 4) * 360)},
                    {"y", existing["y"].toDouble((nodes.size() / 4) * 280)}};
        bool replaced = false;
        for (int i = 0; i < nodes.size(); ++i) if (nodes[i].toObject()["id"] == nodeId) { nodes[i] = node; replaced = true; }
        if (!replaced) nodes.append(node);
        document["nodes"] = nodes;
        CanvasCore::validate(document);
        if (state["document"] != document || state["local_media"] != mapping) {
            state["document"] = document;
            state["local_media"] = mapping;
            state = store.saveCanvas(pid, args["canvas_revision"].toInt(), state);
        }
        state["node_id"] = nodeId;
        state["canvas_revision"] = state.value("revision");
        return state;
    }
    if (name == "upsert_canvas_node" || name == "connect_canvas_nodes") {
        auto state = store.canvas(pid);
        auto document = state.isEmpty() ? CanvasCore::fresh(p["title"].toString()) : state["document"].toObject();
        const auto revision = args.contains("canvas_revision") ? args["canvas_revision"].toInt(-1) : args["revision"].toInt(-1);
        check(revision == state["revision"].toInt(0), "画布已更新，请 read_canvas 后使用 canvas_revision");
        QString nodeId;
        if (name == "upsert_canvas_node") {
            nodeId = args["node_id"].toString();
            check(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(nodeId).hasMatch(), "node_id 需为 1–80 位字母数字下划线或连字符");
            check(args["data"].isObject(), "data 需为对象");
            auto nodes = document["nodes"].toArray();
            const auto existing = CanvasCore::node(document, nodeId);
            auto data = existing["data"].toObject();
            auto incoming = args["data"].toObject();
            if (args["type"] == "video") {
                QJsonValue seconds(QJsonValue::Undefined);
                for (const auto key : {"seconds", "duration", "duration_seconds"}) {
                    if (!incoming.contains(key)) continue;
                    const auto value = incoming[key];
                    check(value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() > 0,
                          QString("视频时长 %1 需为有效正数秒数").arg(key));
                    check(seconds.isUndefined() || seconds.toDouble() == value.toDouble(),
                          "本次视频时长字段冲突，请统一 seconds、duration 与 duration_seconds");
                    seconds = value;
                }
                if (!seconds.isUndefined()) incoming["seconds"] = seconds;
            }
            for (auto it = incoming.begin(); it != incoming.end(); ++it) {
                if (it.key().startsWith("wan_") || it.key().startsWith("video_prompt"))
                    check(it.value() == data[it.key()], "模型正文与规则凭据请通过 save_video_prompt 保存");
                data[it.key()] = it.value();
            }
            if (!data.contains("name")) data["name"] = nodeId;
            if (args["type"] == "layout" && !data.contains("layout"))
                data["layout"] = Object{{"width", 1920}, {"height", 1080}, {"background", "#f7f6ef"}, {"objects", Array{}}};
            Object node{{"id", nodeId}, {"type", args["type"]}, {"data", data},
                        {"x", existing["x"].toDouble((nodes.size() % 4) * 360)},
                        {"y", existing["y"].toDouble((nodes.size() / 4) * 280)}};
            for (const auto key : {"x", "y"}) if (args.contains(key)) node[key] = args[key];
            bool found = false;
            for (int i = 0; i < nodes.size(); ++i) if (nodes[i].toObject()["id"] == nodeId) { nodes[i] = node; found = true; }
            if (!found) nodes.append(node);
            document["nodes"] = nodes;
        } else {
            bool exists = false;
            for (auto value : document["edges"].toArray()) {
                const auto edge = value.toObject();
                if (edge["source"] == args["source"] && edge["target"] == args["target"]) exists = true;
            }
            if (!exists) document = CanvasCore::connect(document, args["source"].toString(), args["target"].toString(), args["role"].toString("general"));
        }
        CanvasCore::validate(document);
        if (state["document"] != document) {
            state["document"] = document;
            state = store.saveCanvas(pid, revision, state);
        }
        state["node_id"] = nodeId;
        state["canvas_revision"] = state.value("revision");
        return state;
    }
    if(name=="save_canvas") {
        auto state=store.canvas(pid);
        CanvasCore::validate(args["document"].toObject());
        preserveCanvasProof(state["document"].toObject(), args["document"].toObject());
        state["document"]=args["document"];
        return store.saveCanvas(pid,args["revision"].toInt(),state);
    }
    if (name == "prepare_canvas_generation") {
        auto plan = prepareCanvas(store, pid, args["node_id"].toString());
        plan["review_model_catalog"] = canvasModels(store);
        const auto input = plan["media_type"] == "video" ? ProductionInputReview::input(store, plan, ffmpeg(), cancel) : Object{};
        const auto contentReview = input.isEmpty() ? Object{{"status", "unverified"}} : ProductionInputReview::state(store, input);
        Array references;
        for (const auto &value : plan["references"].toArray()) {
            const auto reference = value.toObject();
            const auto media = reference["media"].toObject();
            references.append(Object{{"slot", references.size() + 1}, {"media_id", media["id"]},
                {"sha256", media["sha256"]}, {"name", media["name"]}, {"kind", media["kind"]},
                {"role", reference["role"]}, {"width", media["width"]}, {"height", media["height"]}});
        }
        Object receipt{{"node_id", args["node_id"]}, {"model_label", plan["model_label"]},
            {"reference_count", plan["references"].toArray().size()}, {"duration", plan["duration"]},
            {"prompt", plan["prompt"]}, {"ordered_references", references}, {"mode", plan["mode"]},
            {"prompt_characters", plan["prompt"].toString().toUcs4().size()}, {"preset", plan["preset"]},
            {"canvas_revision", plan["canvas_revision"]}, {"canvas_basis", plan["canvas_basis"]},
            {"ready", true}, {"input_ready", true}, {"content_review", contentReview["status"]}, {"scope", "prepared_input"},
            {"request_basis", input["request_basis"]}, {"production_input_review", contentReview},
            {"content_review_next", "inspect_direction(scope=prepared_input,target_id=当前node_id)，按具体问题修复后重审"}};
        if (plan["media_type"] == "video") {
            try {
                prepareCanvasForQueue(store, pid, args["node_id"].toString(), false);
                receipt["automatic_video_prerequisites"] = Object{{"ready", true}};
            } catch (const Failure &error) {
                receipt["automatic_video_prerequisites"] = Object{{"ready", false},
                    {"reason", QString::fromUtf8(error.what())}};
            }
        }
        receipt["input_hash"] = digest(receipt);
        return receipt;
    }
    if (name == "enqueue_canvas_generation")
        return publicJob(enqueueCanvas(store, pid, args["node_id"].toString(), false, job.value("id").toString()));
    if (name == "enqueue_canvas_batch") {
        QStringList ids;
        for (const auto &value : args["node_ids"].toArray()) {
            check(value.isString(), "node_ids 需为视频节点编号列表");
            ids.append(value.toString());
        }
        return enqueueCanvasBatch(store, pid, ids, false, job.value("id").toString());
    }
    if (name == "read_wan3_skill") {
#if FBWX_DEVELOPER_BUILD
        check(!managedDirector(store, job), "Wan3 规则由通用导演服务统一加载");
        const auto content = Rules(skillRoot_).wanSkill();
        check(!content.trimmed().isEmpty(), "官方请求整理资料尚未载入");
        job["wan_skill_read"] = true;
        job["wan_rules_selection_id"] = ModelSelection::state(p)["selection_id"];
        job["model_rules_basis_hash"] = modelRulesBasis(Rules(skillRoot_), "wan3");
        job["wan_skill_hash"] = QString::fromLatin1(QCryptographicHash::hash(content.toUtf8(), QCryptographicHash::Sha256).toHex());
        store.putJob(job);
        const auto version = QRegularExpression("skill_version:\\s*([^\\s]+)").match(content).captured(1);
        return {{"version", version}, {"content", content}, {"sha256", job["wan_skill_hash"]}};
#else
        throw Failure("Wan3 规则由通用导演服务统一加载");
#endif
    }
    if (name == "stage_direction") {
        const auto planId = args["plan_id"].toString();
        check(planId.isEmpty() ? args["patch"].isObject() : !args.contains("patch"), "patch与plan_id需二选一");
        check(args["revision"].isDouble() && args["revision"].toInt() >= 1,
              "stage_direction 缺少项目 revision，请读取当前项目后重试");
        const auto patch = planId.isEmpty() ? args["patch"].toObject() : DirectionDesign::stagePatch(store, pid, planId,
            store.directionDraft(pid, args["draft_id"].toString()), args);
        requireDesignRules(patch);
        const auto draft = store.stageDirection(pid, args["draft_id"].toString(), args["revision"].toInt(-1),
            args["draft_revision"].toInt(-1), patch, args["expected_counts"].toObject(),
            args["expected_duration"].toDouble(), args["note"].toString());
        ProtectedDirector::trackDirectionStage(job, draft);
        return draftReceipt(store, draft, store.get(pid));
    }
    if (name == "read_direction_draft") {
        const auto draft = store.directionDraft(pid, args["draft_id"].toString());
        check(!draft.isEmpty(), "暂存稿不存在");
        auto receipt = draftReceipt(store, draft, store.get(pid));
        const auto field = args["field"].toString();
        if (!field.isEmpty()) {
            check(QStringList{"shots", "scenes", "facts", "timeline", "analysis", "bible"}.contains(field), "暂存字段无效");
            const QJsonValue value = draft["patch"].toObject().value(field);
            if (value.isArray()) {
                const auto items = value.toArray();
                const auto offset = args["offset"].toInt(), limit = args["limit"].toInt(3);
                check(offset >= 0 && offset <= items.size() && limit >= 1 && limit <= 8, "暂存分页范围无效");
                Array page;
                for (int i = offset; i < qMin(int(items.size()), offset + limit); ++i) page.append(items[i]);
                receipt[field] = page;
                receipt["next_offset"] = offset + limit < items.size() ? QJsonValue(offset + limit) : QJsonValue();
            } else receipt[field] = value;
        }
        return receipt;
    }
    if (name == "commit_direction") {
        requireDesignRules(store.directionDraft(pid, args["draft_id"].toString())["patch"].toObject());
        const auto saved = store.commitDirection(pid, args["draft_id"].toString(), args["draft_revision"].toInt(-1));
        auto receipt = draftReceipt(store, store.directionDraft(pid, args["draft_id"].toString()), saved);
        receipt["revision"] = saved["revision"];
        receipt["shot_count"] = saved["shots"].toArray().size();
        double duration = 0;
        for (const auto &shot : saved["shots"].toArray()) duration += shot.toObject()["duration"].toDouble();
        receipt["shot_duration"] = duration;
        return receipt;
    }
    if (name == "save_direction") {
        auto patch = args["patch"].toObject();
        if (patch.value("bible").toObject().contains("asset_work_scope")) {
            check(args["revision"].toInt(-1) == p["revision"].toInt(), "项目已更新，请使用当前revision登记资产范围");
            check(patch.size() == 1 && patch["bible"].toObject().size() == 1 && patch["bible"].toObject()["asset_work_scope"].isObject(),
                  "资产工作范围是本run操作登记，请单独提交bible.asset_work_scope，设计内容按原保存入口提交");
            return ProtectedDirector::registerAssetWorkScope(store, job, patch["bible"].toObject()["asset_work_scope"].toObject());
        }
        check(!args.contains("merge_arrays") || args["merge_arrays"].isBool(), "merge_arrays需为布尔值");
        for (auto it = patch.begin(); it != patch.end(); ++it)
            check(QStringList{"analysis", "facts", "bible", "scenes", "shots", "timeline"}.contains(it.key()),
                  "该工具只能保存导演阶段产物");
        for (const auto key : {"analysis", "bible"}) if (patch.contains(key)) {
            check(patch[key].isObject(), QString(key) + " 需为对象");
            auto merged = p[key].toObject();
            const auto changes = patch[key].toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) merged[it.key()] = it.value();
            patch[key] = merged;
        }
        QStringList mergedArrays{"facts"};
        if (args["merge_arrays"].toBool()) mergedArrays.append({"scenes", "shots", "timeline"});
        for (const auto &field : mergedArrays) if (patch.contains(field)) {
            check(patch[field].isArray(), field + "需为按id合并的列表");
            auto items = p[field].toArray();
            QHash<QString, int> positions;
            for (int i = 0; i < items.size(); ++i) positions.insert(items[i].toObject()["id"].toString(), i);
            QSet<QString> incomingIds;
            for (const auto &value : patch[field].toArray()) {
                const auto incoming = value.toObject();
                const auto factId = incoming["id"].toString();
                check(value.isObject() && !factId.trimmed().isEmpty(), field + "每项需有明确的id");
                check(!incomingIds.contains(factId), field + "本批重复id，请合并为一项后保存 · " + factId);
                incomingIds.insert(factId);
                const auto index = positions.value(factId, -1);
                auto merged = index < 0 ? Object{} : items[index].toObject();
                if (field == "shots") merged = DirectionContract::mergeShot(merged, incoming);
                else for (auto field = incoming.begin(); field != incoming.end(); ++field) merged[field.key()] = field.value();
                if (index < 0) { positions.insert(factId, items.size()); items.append(merged); }
                else items[index] = merged;
            }
            patch[field] = items;
        }
        requireDesignRules(patch);
        auto saved = store.save(pid, args["revision"].toInt(), patch, args["note"].toString(), true);
        // Keep the historical project-shaped result for callers, while making persistence
        // and structural diagnostics explicit. Neither is a production/review pass.
        const auto diagnosticPurpose = store.storyboardInputState(saved).value("mode") == "prompt_only" ? QString("video_prompt_only") : QString{};
        const auto nativeIssues = DirectionContract::issues(saved, diagnosticPurpose);
        const auto productionIssues = DirectionDesign::productionIssues(saved);
        saved["saved"] = true;
        saved["persistence_scope"] = "project";
        saved["diagnostic_scope"] = "saved_project";
        saved["native_contract_issues"] = nativeIssues;
        saved["production_issues"] = QJsonArray::fromStringList(productionIssues);
        saved["structure_ready"] = !saved["shots"].toArray().isEmpty() && nativeIssues.isEmpty() && productionIssues.isEmpty();
        saved["production_ready"] = false;
        saved["readiness_scope"] = "structure_only_not_production_authorization";
        saved["next_actions"] = DirectionContract::nextActions(saved, diagnosticPurpose);
        return saved;
    }
    if (name == "define_asset") {
        auto assets = p["assets"].toArray();
        auto aid = args["asset_id"].toString();
        if (aid.startsWith('@')) aid.remove(0, 1);
        auto a = obj(assets, aid);
        if (a.isEmpty()) {
            check(aid.isEmpty() || QRegularExpression("^[\\p{L}\\p{N}_-]{1,100}$").match(aid).hasMatch(), "资产编号格式无效");
            a = {{"id", aid.isEmpty() ? uid("asset") : aid}, {"versions", Array{}}, {"adopted", ""}};
        }
        check(QStringList{"character", "prop", "location", "sound"}.contains(args["kind"].toString()),
              "资产类型不正确");
        for (const auto &key : {"title", "kind", "description"})
            a[key] = args[key];
        if (args.contains("generation")) {
            check(args["generation"].isObject(), "generation 需为对象");
            const auto requested = args["generation"].toObject().value("provider_model");
            if (!requested.isUndefined()) {
                check(requested.isString() && !requested.toString().trimmed().isEmpty(), "provider_model需为已配置图像路线编号");
#if FBWX_DEVELOPER_BUILD
                CanvasProviders::imageModel(store, appRoot_, "asset", requested.toString());
#else
                bool available = false;
                const auto catalog = ProtectedMedia::cachedCatalog(store);
                for (const auto &value : catalog) {
                    const auto model = value.toObject();
                    if (model["id"] != requested) continue;
                    check(!retiredImageRoute(model), "该图像线路已停用，请改用当前可用图像线路");
                    available |= model["output"] == "image" && model["configured"].toBool();
                }
                check(available, "所选路线不是当前已配置image目录项，请read_canvas核对实际图像路线");
#endif
            }
            auto generation = a["generation"].toObject();
            const auto changes = args["generation"].toObject();
            for (auto it = changes.begin(); it != changes.end(); ++it) generation[it.key()] = it.value();
            ImageProduction::validate(generation);
            a["generation"] = generation;
            const auto attachments = job.value("payload").toObject().value("attachments").toArray();
            const auto discussion = job.value("payload").toObject().value("director_reference").toObject();
            for (const auto &entry : changes.value("reference_media_ids").toArray()) {
                if (!attachments.contains(entry) && !(discussion.value("kind") == "media" && discussion.value("id") == entry)) continue;
                if (store.medium(entry.toString(), pid).value("kind") == "image")
                    store.addImageCandidate(pid, a, entry.toString());
            }
        }
        Array next;
        bool replaced = false;
        for (const auto &v : assets)
            if (v.toObject()["id"] == a["id"]) {
                next.append(a);
                replaced = true;
            } else
                next.append(v);
        if (!replaced) next.append(a);
        return store.save(pid, p["revision"].toInt(), {{"assets", next}}, "导演 Agent 更新资产设定", true);
    }
    if (name == "compile_shot")
        return store.compile(pid, args["shot_id"].toString());
    if (name == "save_video_prompt") {
        const auto selected = ModelSelection::state(p);
        check(selected["status"] == "selected", "请先完成设计阶段模型选择");
        check(job["model_rules_family"] == selected["family"] && job["model_rules_selection_id"] == selected["selection_id"],
              "请先完整读取当前所选模型的导演规则");
#if FBWX_DEVELOPER_BUILD
        if (!managedDirector(store, job)) check(job["model_rules_basis_hash"] == modelRulesBasis(Rules(skillRoot_), selected["family"].toString()),
              "模型规则已更新，请通过 read_director_rules 重新完整读取当前模型规则");
        else
#endif
        check(ProtectedDirector::rulesReady(job, selected), "导演服务规则凭据需按当前模型重新核验");
        if (selected["family"] == "wan3")
            return callTool(store, pid, "save_wan3_prompt", args, job, cancel);
        const auto prompt = args["prompt"].toString().trimmed();
        auto target = args["target_id"].toString();
        check(!prompt.isEmpty(), "请保存当前模型的完整生成正文");
        const auto shot = obj(p["shots"].toArray(), target);
        if (!shot.isEmpty()) {
            const auto compiled = store.compile(pid, target);
            const auto basis = compiled["basis"];
            Array shots;
            for (const auto &value : p["shots"].toArray()) {
                auto current = value.toObject();
                if (current["id"] == target) {
                    current["video_prompt"] = prompt;
                    current["video_prompt_basis"] = basis;
                    current["video_prompt_family"] = selected["family"];
                    current["video_prompt_selection_id"] = selected["selection_id"];
                    if (job["protected_rule_proof"].isObject()) current["video_prompt_rule_proof"] = job["protected_rule_proof"];
                }
                shots.append(current);
            }
            const auto saved = store.save(pid, p["revision"].toInt(), {{"shots", shots}}, "按所选模型保存生成正文", true);
            return {{"revision", saved["revision"]}, {"shot_id", target}, {"prompt_format", selected["family"]}, {"prompt_saved", true}};
        }
        auto canvas = store.canvas(pid);
        auto document = canvas["document"].toObject();
        if (CanvasCore::node(document, target).isEmpty()) {
            const auto group = obj(p["bible"].toObject()["generation_groups"].toArray(), target);
            target = group["video_canvas_node"].toString(target);
        }
        auto nodes = document["nodes"].toArray();
        bool found = false;
        for (int i = 0; i < nodes.size(); ++i) {
            auto current = nodes[i].toObject();
            if (current["id"] != target) continue;
            check(current["type"] == "video", "生成正文目标需为摄影镜头或视频节点");
            auto data = current["data"].toObject();
            ModelSelection::requireRoute(p, data["provider_model"].toString(), canvasModels(store));
            data["text"] = prompt;
            data["video_prompt_selection_id"] = selected["selection_id"];
            if (job["protected_rule_proof"].isObject()) data["video_prompt_rule_proof"] = job["protected_rule_proof"];
            current["data"] = data;
            nodes[i] = current;
            found = true;
        }
        check(found, "生成正文目标不存在，请读取当前项目和画布");
        document["nodes"] = nodes;
        nodes = document["nodes"].toArray();
        for (int i = 0; i < nodes.size(); ++i) {
            auto current = nodes[i].toObject();
            if (current["id"] != target) continue;
            auto data = current["data"].toObject();
            data["video_prompt_basis"] = digest(CanvasCore::snapshot(document, target));
            current["data"] = data;
            nodes[i] = current;
        }
        document["nodes"] = nodes;
        canvas["document"] = document;
        canvas = store.saveCanvas(pid, canvas["revision"].toInt(), canvas);
        return {{"node_id", target}, {"canvas_revision", canvas["revision"]}, {"prompt_format", selected["family"]}, {"prompt_saved", true}};
    }
    if (name == "save_wan3_prompt") {
        check(ModelSelection::state(p)["family"] == "wan3", "当前选择的制作模型与 Wan3 请求格式不一致，请按当前模型保存正文");
        check(job["wan_skill_read"].toBool() && job["wan_rules_selection_id"] == ModelSelection::state(p)["selection_id"],
              "请通过 read_director_rules 完整读取当前 Wan3 规则");
        auto prompt = args["prompt"].toString();
        check(prompt.startsWith("【核心任务】") && prompt.contains("【情节概要】"),
              "Wan3 正文缺少官方要求的核心结构");
        auto sid = args["target_id"].toString(args["shot_id"].toString());
        check(!sid.isEmpty(), "请填写 target_id，可使用摄影镜头编号或画布视频节点编号");
        check(!args.contains("target_id") || !args.contains("shot_id") || args["target_id"] == args["shot_id"], "target_id 与兼容字段 shot_id 指向不同目标");
        QString skillHash;
#if FBWX_DEVELOPER_BUILD
        if (!managedDirector(store, job)) {
            skillHash = QString::fromLatin1(QCryptographicHash::hash(Rules(skillRoot_).wanSkill().toUtf8(), QCryptographicHash::Sha256).toHex());
            check(job["wan_skill_hash"] == skillHash && job["model_rules_basis_hash"] == modelRulesBasis(Rules(skillRoot_), "wan3"),
                  "Wan3 规则已更新，请通过 read_director_rules 重新完整读取");
        } else
#endif
        {
            check(ProtectedDirector::rulesReady(job, ModelSelection::state(p)), "导演服务规则凭据需按当前模型重新核验");
            skillHash = job["wan_skill_hash"].toString();
            check(QRegularExpression("^[a-fA-F0-9]{64}$").match(skillHash).hasMatch(), "Wan3 规则摘要无效");
        }
        if (obj(p["shots"].toArray(), sid).isEmpty()) {
            auto state = store.canvas(pid);
            auto document = state["document"].toObject();
            auto node = CanvasCore::node(document, sid);
            if (node.isEmpty()) {
                const auto group = obj(p["bible"].toObject()["generation_groups"].toArray(), sid);
                sid = group["video_canvas_node"].toString(sid);
                node = CanvasCore::node(document, sid);
            }
            check(!node.isEmpty(), "目标不存在，请用 read_project 或 read_canvas 核对实际摄影镜头与画布视频节点");
            document = CanvasCore::saveWanPrompt(document, sid, prompt, skillHash);
            auto nodes = document["nodes"].toArray();
            for (int i = 0; i < nodes.size(); ++i) {
                auto current = nodes[i].toObject();
                if (current["id"] != sid) continue;
                auto data = current["data"].toObject();
                if (!canvasShotIds(store, pid, sid).isEmpty())
                    ModelSelection::requireRoute(p, data["provider_model"].toString(), canvasModels(store));
                data["video_prompt_selection_id"] = ModelSelection::state(p)["selection_id"];
                if (job["protected_rule_proof"].isObject()) data["video_prompt_rule_proof"] = job["protected_rule_proof"];
                current["data"] = data;
                nodes[i] = current;
            }
            document["nodes"] = nodes;
            document = CanvasCore::saveWanPrompt(document, sid, prompt, skillHash);
            if (state["document"] != document) {
                state["document"] = document;
                state = store.saveCanvas(pid, state["revision"].toInt(), state);
            }
            const auto route = node["data"].toObject()["provider_model"].toString();
            QString label;
            for (const auto &value : canvasModels(store))
                if (value.toObject()["id"] == route) label = value.toObject()["name"].toString();
            return {{"target_type", "canvas_video"}, {"node_id", sid}, {"canvas_revision", state["revision"]},
                {"prompt_saved", true}, {"prompt_format", "wan3"}, {"generation_model", label}};
        }
        auto plan = store.compile(pid, sid);
        Array shots;
        bool found = false;
        for (const auto &v : p["shots"].toArray()) {
            auto s = v.toObject();
            if (s["id"] == sid) {
                found = true;
                s["wan_prompt"] = prompt;
                s["wan_prompt_basis"] = plan["basis"];
                s["wan_skill_sha256"] = skillHash;
                if (job["protected_rule_proof"].isObject()) s["video_prompt_rule_proof"] = job["protected_rule_proof"];
            }
            shots.append(s);
        }
        check(found, "镜头不存在");
        const auto saved = store.save(pid, p["revision"].toInt(), {{"shots", shots}}, "按官方模板整理生成请求", true);
        return {{"target_type", "photographic_shot"}, {"shot_id", sid}, {"revision", saved["revision"]}, {"prompt_saved", true}, {"prompt_format", "wan3"}};
    }
    if (name == "list_jobs") {
        Array jobs;
        for (const auto &value : store.jobs(pid)) jobs.append(publicJob(value.toObject()));
        return {{"jobs", jobs}};
    }
    if (name == "inspect_media") {
        const auto medium = store.medium(args["media_id"].toString(), pid);
        for (const auto &key : {"semantic", "transcribe"}) check(!args.contains(key) || args[key].isBool(), QString(key) + "需为布尔值");
        for (const auto &key : {"start", "end", "reference_start", "reference_end"})
            check(!args.contains(key) || (args[key].isDouble() && std::isfinite(args[key].toDouble())), QString(key) + "需为有限秒数");
        if (!args["semantic"].toBool()) return store.enqueue(pid, "inspect", args);
        if (args["semantic"].toBool()) {
            check(medium["kind"] == "video", "成片语义审查需要当前项目视频");
            const auto owner = store.setting("canvas-session")["account_id"].toString();
            for (const auto &value : store.jobs(pid)) {
                const auto previous = value.toObject();
                const auto payload = previous["payload"].toObject(), state = previous["film_review_state"].toObject();
                if (previous["kind"] != "inspect" || !payload["semantic"].toBool() || payload["media_id"] != args["media_id"] ||
                    (!state.value("owner").toString().isEmpty() && state["owner"] != owner)) continue;
                const bool inFlight = !previous["film_review_pending"].toObject().isEmpty() &&
                    QStringList{"unknown", "cancelled"}.contains(previous["status"].toString());
                if (inFlight) { resume(previous["id"].toString()); return publicJob(store.job(previous["id"].toString())); }
                if (payload == args && QStringList{"queued", "running"}.contains(previous["status"].toString())) return publicJob(previous);
                if (payload == args && state["design_basis"] == Store::contextHash(p) && state["observation_protocol"] == FilmReview::protocol() &&
                    QStringList{"needs_repair", "observations_recorded"}.contains(previous["result"].toObject()["semantic"].toObject()["status"].toString()))
                    return publicJob(previous);
            }
        }
        auto queued = store.enqueue(pid, "inspect", args);
        queued["origin_agent_job"] = job["id"]; store.putJob(queued);
        return publicJob(queued);
    }
    if (name == "assemble_rough_cut")
        return store.assembleCut(pid);
    if (name == "export_review")
        return store.enqueue(pid, "export", {{"snapshot", p}, {"final", false}});
    auto enqueue = [&](const QString &target, const QString &purpose) {
        const auto origin = job["id"].toString();
        Array authorizedRuns{origin};
        if (purpose == "asset") {
            const auto original = ProtectedDirector::scopedAssetGeneration(store, job, target);
            if (!original.isEmpty()) return publicJob(original);
            const auto task = job["production_task"].toObject();
            if (!origin.isEmpty() && task["kind"] == "asset" && task["project_id"] == pid && task["source_job_id"] == origin) {
                check(task["owner"] == store.setting("canvas-session")["account_id"], "资产制作授权属于原项目账号");
                check(!task["paused"].toBool(), "资产制作已暂停，请先恢复原任务");
                const auto runs = task["authorization_runs"].toArray();
                if (runs.contains(origin)) authorizedRuns = runs;
            }
        }
        Object latest;
        if (!origin.isEmpty()) for (const auto &value : store.jobs(pid)) {
            const auto previous = value.toObject();
            const auto plan = previous["payload"].toObject()["plan"].toObject();
            if (previous["kind"] != "generation" || !authorizedRuns.contains(previous["origin_agent_job"]) ||
                plan["target_id"] != target || plan["purpose"] != purpose)
                continue;
            if (QStringList{"queued", "running", "unknown"}.contains(previous["status"].toString()))
                return publicJob(previous);
            if (latest.isEmpty() || previous["created"].toDouble() > latest["created"].toDouble()) latest = previous;
        }
        if (!latest.isEmpty() && !failedGenerationCandidate(store, pid, latest, target, purpose))
        {
            const auto previous = latest["payload"].toObject()["plan"].toObject();
            bool changed = false;
            if (purpose == "video") {
                const auto fresh = prepareGeneration(store, pid, target, purpose);
                for (const auto &field : {"basis", "prompt", "duration", "references", "project_spec"})
                    changed |= fresh[field] != previous[field];
                changed |= previous["model_route"] != ModelSelection::resolveRoute(p, canvasModels(store));
            }
            if (purpose == "asset" || purpose == "storyboard") {
                auto fresh = prepareGeneration(store, pid, target, purpose);
                auto intent = [&](const Object &plan) {
                    Array references;
                    for (const auto &value : plan["references"].toArray()) {
                        const auto reference = value.toObject(), medium = reference["media"].toObject();
                        references.append(Object{{"role", reference["role"]}, {"id", medium["id"]}, {"sha256", medium["sha256"]}});
                    }
                    Object result{{"creative_basis", plan["creative_basis"]}, {"prompt", plan["prompt"]},
                        {"generation", plan["generation"]}, {"references", references}};
                    if (purpose == "storyboard") {
                        const auto spec = plan["project_spec"].toObject();
                        result["output_frame"] = Object{{"width", spec["width"]}, {"height", spec["height"]}};
                    }
                    return result;
                };
                changed = intent(fresh) != intent(previous);
#if FBWX_DEVELOPER_BUILD
                const auto model = CanvasProviders::imageModel(store, appRoot_, purpose, fresh["generation"].toObject()["provider_model"].toString());
                if (!model.isEmpty()) {
                    const auto spec = fresh["project_spec"].toObject(), generation = fresh["generation"].toObject();
                    const auto ratio = purpose == "asset" ? generation["content_ratio"].toString(generation["aspect_ratio"].toString("1:1")) :
                        QString::number(spec["width"].toInt()) + ":" + QString::number(spec["height"].toInt());
                    const auto divisor = std::gcd(spec["width"].toInt(), spec["height"].toInt());
                    const auto actualRatio = purpose == "asset" ? ratio :
                        QString::number(spec["width"].toInt() / divisor) + ":" + QString::number(spec["height"].toInt() / divisor);
                    changed |= previous["model_route"] != model["id"] ||
                        previous["provider_plan"].toObject() != CanvasProviders::imagePlan(model, fresh, actualRatio);
                }
#else
                const auto route = ProtectedGeneration::imageRoute(ProtectedMedia::cachedCatalog(store), fresh);
                changed |= !route.isEmpty() && (previous["model_route"] != route["model_route"] || previous["preset"] != route["preset"]);
#endif
            }
            if (!changed) return publicJob(latest);
        }
        return publicJob(enqueueGeneration(store, pid, target, purpose, true, origin));
    };
    if (name == "enqueue_generation") {
        const auto target = args["target_id"].toString(), purpose = args["purpose"].toString();
        if (purpose == "video" && CanvasCore::node(store.canvas(pid).value("document").toObject(), target).value("type") == "video")
            return publicJob(enqueueCanvas(store, pid, target, false, job.value("id").toString()));
        return enqueue(target, purpose);
    }
    if (name == "enqueue_asset_batch") {
        const auto targets = args["asset_ids"].toArray();
        check(!targets.isEmpty() && targets.size() <= 30, "请选择 1–30 项资产");
        QSet<QString> seen;
        for (const auto &value : targets) {
            check(value.isString() && !seen.contains(value.toString()), "资产列表有无效或重复编号");
            seen.insert(value.toString());
        }
        Array jobs, failures;
        for (const auto &value : targets) {
            try { jobs.append(enqueue(value.toString(), "asset")); }
            catch (const Failure &error) { failures.append(Object{{"target_id", value}, {"error", Access::publicText(QString::fromUtf8(error.what()))}}); }
        }
        return {{"jobs", jobs}, {"failures", failures}};
    }
    throw Failure("不支持的导演工具 " + name);
}

#if FBWX_DEVELOPER_BUILD
Object Engine::executeDirectorActions(const Object &request) {
    timer_.stop();
    check(request["schema"] == "fbwx-director-actions/1", "导演操作文件格式无效");
    Store store(dataRoot_);
    const auto pid = request["project_id"].toString();
    auto project = store.get(pid);
    check(request["expected_revision"].toInt(-1) == project["revision"].toInt(), "项目版本已改变，请先核对当前项目");
    const auto commands = request["actions"].toArray();
    check(!commands.isEmpty() && commands.size() <= 100, "一次支持 1–100 项原生导演操作");
    const bool waitMedia = request["wait_media"].toBool();
    const auto timeout = request.value("timeout_seconds").toDouble(1800);
    check(!waitMedia || (std::isfinite(timeout) && timeout >= 1 && timeout <= 7200 && timeout == std::floor(timeout)), "媒体等待时限需为1–7200整数秒");
    Array attachments;
    check(request["attachments"].toArray().size() <= 20, "一次支持最多 20 个附件");
    for (const auto &file : request["attachments"].toArray()) {
        check(file.isString() && QFileInfo(file.toString()).isFile(), "导演操作附件不存在");
        attachments.append(store.ingest(pid, file.toString(), probeMedia(file.toString(), ffmpeg()))["id"]);
    }
    auto job = store.enqueue(pid, "agent", {{"text", request["text"]}, {"actor", "codex"}, {"model", "Codex"}, {"attachments", attachments}});
    job["status"] = "running";
    store.putJob(job);
    Array actions;
    QString error;
    for (const auto &value : commands) {
        const auto command = value.toObject();
        const auto name = command["tool"].toString();
        auto args = command["args"].toObject();
        try {
        for (auto it = args.begin(); it != args.end(); ++it) if (it.value().isString() && it.value().toString().startsWith("$attachment:")) {
            bool valid = false;
            const auto index = it.value().toString().mid(12).toInt(&valid);
            check(valid && index >= 0 && index < attachments.size(), "导演操作引用的附件序号无效");
            it.value() = attachments[index];
        }
        if (args["revision"] == "$current") args["revision"] = store.get(pid)["revision"];
        if (args["canvas_revision"] == "$current") args["canvas_revision"] = store.canvas(pid)["revision"].toInt(0);
            QStringList manualNodes;
            if (name == "manual_enqueue_canvas_batch") {
                check(args["node_ids"].isArray(), "node_ids需为视频节点编号列表");
                for (const auto &node : args["node_ids"].toArray()) {
                    check(node.isString(), "node_ids需为视频节点编号列表");
                    manualNodes.append(node.toString());
                }
            }
            const auto result = name == "set_storyboard_mode"
                ? store.setStoryboardMode(pid, args["revision"].toInt(-1), args["mode"].toString(), args["reason"].toString(), StoryboardModeActor::DelegatedTestOperator)
                : name == "authorize_direction_trial"
                ? store.recordDirectionTrial(pid, args["revision"].toInt(-1), args["review_id"].toString(), args["target_ids"].toArray(),
                    args["reason"].toString(), args["action_id"].toString(), DirectionTrial::Actor::DelegatedTestOperator,
                    args["expected_scope_basis"].toString(), store.setting("canvas-session").value("account_id").toString())
                : name == "manual_enqueue_canvas_generation"
                ? publicJob(enqueueCanvas(store, pid, args["node_id"].toString(), true))
                : name == "manual_enqueue_canvas_batch"
                ? enqueueCanvasBatch(store, pid, manualNodes, true)
                : callTool(store, pid, name, args, job, std::make_shared<std::atomic_bool>(false));
            Object receipt{{"tool", name}, {"status", "executed"}};
            if (name == "plan_direction") {
                receipt["plan_status"] = result["status"];
                for (const auto key : {"plan_id", "error", "production_ready", "code", "error_status", "dispatch_state", "instruction", "recovery_instruction"})
                    if (result.contains(key)) receipt[key] = Access::publicValue(result[key]);
                if (result["status"] != "completed") receipt["status"] = result["status"];
            }
            if (result.contains("revision")) receipt["revision"] = result["revision"];
            if (result.contains("counts")) receipt["counts"] = result["counts"];
            for (const auto key : {"media_id", "node_id", "canvas_revision", "width", "height", "reference_count", "duration", "prompt_characters", "preset", "ready", "target_type", "shot_id", "prompt_saved", "prompt_format", "generation_model", "items", "queued", "reused", "rejected"})
                if (result.contains(key)) receipt[key] = result[key];
            if (result.contains("kind")) receipt["job_id"] = result["id"];
            if (name == "inspect_direction") receipt["direction_review"] = Access::publicValue(result);
            if (name == "inspect_audio") receipt["audio_observation"] = Access::publicValue(result);
            actions.append(receipt);
            if (name == "plan_direction" && result["status"] == "unverified")
                throw Failure(result["error"].toString("独立提案尚未完成，请按原回执处理后继续"));
            for (const auto &item : result["jobs"].toArray()) {
                const auto queued = item.toObject();
                actions.append(Object{{"tool", name}, {"status", "executed"}, {"job_id", queued["id"]}});
            }
            if (!result["failures"].toArray().isEmpty()) throw Failure(QString::fromUtf8(json(result["failures"])));
        } catch (const std::exception &failure) {
            error = Access::publicText(QString::fromUtf8(failure.what()));
            actions.append(Object{{"tool", name}, {"status", "failed"}, {"error", error}});
        }
        job["actions"] = actions;
        store.putJob(job);
        if (!error.isEmpty()) break;
    }
    Object mediaWait;
    if (waitMedia && error.isEmpty()) {
        QSet<QString> targets;
        bool rejectedTargets = false;
        for (const auto &value : actions) {
            const auto action = value.toObject();
            Array ids{action["job_id"]};
            for (const auto &item : action["items"].toArray()) {
                ids.append(item.toObject()["job_id"]);
                rejectedTargets |= item.toObject()["status"] == "rejected";
            }
            for (const auto &entry : ids) {
                const auto id = entry.toString();
                if (id.isEmpty()) continue;
                const auto child = store.job(id);
                if (child["project"] == pid && child["kind"] == "generation") targets.insert(id);
            }
        }
        const auto previousProject = schedulingProject_;
        schedulingProject_ = pid; schedulingJobs_ = targets;
        QElapsedTimer deadline; deadline.start();
        bool timedOut = false;
        if (!targets.isEmpty()) timer_.start();
        for (;;) {
            bool pending = false;
            for (const auto &id : targets)
                pending |= QStringList{"queued", "running"}.contains(store.job(id)["status"].toString());
            if (!pending) break;
            if (deadline.elapsed() >= timeout * 1000) {
                timedOut = true;
                timer_.stop();
                for (const auto &id : targets) if (active_.contains(id)) active_[id]->store(true);
                QElapsedTimer stopping; stopping.start();
                while (stopping.elapsed() < 5000) {
                    bool active = false;
                    for (const auto &id : targets) active |= active_.contains(id);
                    if (!active) break;
                    QEventLoop events; QTimer::singleShot(25, &events, &QEventLoop::quit); events.exec();
                }
                break;
            }
            QEventLoop events; QTimer::singleShot(250, &events, &QEventLoop::quit); events.exec();
        }
        timer_.stop(); schedulingJobs_.clear(); schedulingProject_ = previousProject;
        Array outcomes;
        int completed = 0, submitted = 0, queued = 0; bool attention = rejectedTargets;
        QStringList ordered = targets.values(); std::sort(ordered.begin(), ordered.end());
        for (const auto &id : ordered) {
            const auto child = store.job(id);
            auto visible = Access::publicJob(child);
            const auto receipt = child["protected_media_receipt"].toObject()["job"].toObject();
            visible["provider_accepted"] = child["payload"].toObject().contains("wan_api")
                ? !child["external_id"].toString().isEmpty() : !receipt["remote_id"].toString().isEmpty();
            outcomes.append(visible);
            completed += child["status"] == "succeeded" ? 1 : 0;
            submitted += child["submitted"].toBool() ? 1 : 0;
            queued += child["status"] == "queued" ? 1 : 0;
            attention |= QStringList{"failed", "unknown", "cancelled"}.contains(child["status"].toString());
        }
        mediaWait = {{"status", timedOut ? "timeout" : attention ? "needs_attention" : "completed"}, {"jobs", outcomes},
            {"completed_count", completed}, {"submitted_count", submitted}, {"queued_count", queued}, {"elapsed_ms", deadline.elapsed()}};
        job["media_wait"] = mediaWait;
    }
    project = store.get(pid);
    Object counts;
    for (const auto key : {"assets", "shots", "scenes", "facts", "timeline"}) counts[key] = project[key].toArray().size();
    QString summary = request["summary"].toString("Codex 原生导演操作已执行");
    if (!mediaWait.isEmpty()) summary = QString("本轮原生操作已执行，媒体归档完成%1项、已提交%2项、仍排队%3项。%4")
        .arg(mediaWait["completed_count"].toInt()).arg(mediaWait["submitted_count"].toInt()).arg(mediaWait["queued_count"].toInt())
        .arg(mediaWait["status"] == "completed" ? "仅等待本轮明确的媒体任务，原始素材与任务记录已保留。" :
             mediaWait["status"] == "timeout" ? "本轮等待到时，原任务与服务编号保留，请按原任务恢复。" : "原媒体任务仍需核对，请按实际状态处理并保留原请求。");
    if (!error.isEmpty()) {
        int completed = 0;
        QStringList queued;
        for (const auto &value : actions) {
            const auto action = value.toObject();
            if (action["status"] == "executed" && !action.contains("job_id")) ++completed;
            if (!action["job_id"].toString().isEmpty()) queued.append(action["job_id"].toString());
        }
        summary = QString("执行中断，已保存 %1 项已完成操作。\n%2").arg(completed).arg(error);
        if (!queued.isEmpty()) summary += "\n已提交的真实任务号 " + queued.join("、");
    }
    job["status"] = error.isEmpty() ? "succeeded" : "failed";
    job["error"] = error;
    job["result"] = Object{{"summary", summary}, {"actions", actions}, {"revision", project["revision"]}, {"counts", counts}};
    if (!mediaWait.isEmpty()) { auto result = job["result"].toObject(); result["media_wait"] = mediaWait; job["result"] = result; }
    store.putJob(job);
    Object response{{"job_id", job["id"]}, {"status", job["status"]}, {"actions", actions},
            {"revision", project["revision"]}, {"counts", counts}, {"error", error}};
    if (!mediaWait.isEmpty()) {
        response["media_wait"] = mediaWait;
        if (mediaWait["status"] != "completed") response["status"] = mediaWait["status"];
    }
    return response;
}
#endif
