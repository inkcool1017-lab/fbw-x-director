#include "pack-registry.h"

#include "workflow-engine.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>

namespace PackRegistry {
namespace {

constexpr auto installedSetting = "fbwx-installed-packs";
constexpr auto enabledSetting = "fbwx-enabled-packs";

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

bool validPackId(const QString &id) {
    static const QRegularExpression re("^[a-z0-9][a-z0-9_-]{1,47}$");
    return re.match(id).hasMatch();
}

const QStringList allowedCapabilities{
    "media_generate", "video_generate", "audio_generate", "workflow_run",
    "qc_inspect", "document_export", "workspace_read", "workspace_write",
    "local_engine_bridge", "remote_cluster_dispatch"};

void loadDiskPacks(const QString &dirPath, QMap<QString, Object> &out) {
    QDir root(dirPath);
    if (!root.exists()) return;
    for (const auto &entry : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString manifestPath = QDir(entry.absoluteFilePath()).filePath("pack.json");
        if (!QFileInfo::exists(manifestPath)) continue;
        try {
            auto manifest = readJson(manifestPath);
            validateManifest(manifest);
            manifest["source"] = "disk";
            manifest["path"] = entry.absoluteFilePath();
            out.insert(manifest["id"].toString(), manifest);
        } catch (...) {
        }
    }
}

} // namespace

void validateManifest(const Object &manifest) {
    need(manifest["schema"].toString() == "fbwx-pack/1", "行业 Pack schema 必须为 fbwx-pack/1");
    const QString id = manifest["id"].toString().trimmed();
    need(validPackId(id), "Pack ID 非法：" + id);
    need(!manifest["name"].toString().trimmed().isEmpty(), "Pack 缺少名称：" + id);
    need(!manifest["version"].toString().trimmed().isEmpty(), "Pack 缺少版本号：" + id);

    for (const auto &capVal : manifest["capabilities"].toArray()) {
        const QString cap = capVal.toString().trimmed();
        need(allowedCapabilities.contains(cap), "Pack 声明了未授权能力：" + cap);
    }

    for (const auto &skillVal : manifest["skills"].toArray()) {
        const auto s = skillVal.toObject();
        need(!s["id"].toString().trimmed().isEmpty() && !s["title"].toString().trimmed().isEmpty(),
             "Pack Skill 缺少 id 或 title");
    }

    for (const auto &wfVal : manifest["workflows"].toArray()) {
        WorkflowEngine::validateAndOrder(wfVal.toObject());
    }
}

Array builtinPacks() {
    Array workflows = WorkflowEngine::builtinTemplates();
    auto pickWorkflows = [&](const QString &packId) {
        Array res;
        for (const auto &w : workflows) {
            if (w.toObject()["pack"].toString() == packId) res.append(w);
        }
        return res;
    };

    Object director{
        {"schema", "fbwx-pack/1"},
        {"id", "director"},
        {"name", "Director 影视导演旗舰 Pack"},
        {"version", "0.15.0"},
        {"category", "director"},
        {"builtin", true},
        {"description", "覆盖剧本拆解、资产一致性锁定、分镜首帧、视频生成（Wan3/Seedance/Tela H3）、配音与 EditPlan 成片导出。"},
        {"capabilities", Array{"media_generate", "video_generate", "audio_generate", "workflow_run", "qc_inspect",
                               "document_export", "local_engine_bridge", "remote_cluster_dispatch"}},
        {"qc_defaults", Object{{"min_width", 1024}, {"min_score", 0.78}, {"max_attempts", 3}}},
        {"skills", Array{
            Object{{"id", "director-h3-prompt"}, {"title", "H3 电影级视频提示词与微肌肉演技控场"},
                   {"output_contract", "structured_shot_prompt"}},
            Object{{"id", "director-consistency-lock"}, {"title", "角色四视图与跨镜锚点一致性校验"},
                   {"output_contract", "asset_anchor_bundle"}},
            Object{{"id", "director-edit-export"}, {"title", "EditPlan 音画核验与字幕成片交付"},
                   {"output_contract", "verified_mp4_delivery"}}}},
        {"workflows", pickWorkflows("director")}};

    Object design{
        {"schema", "fbwx-pack/1"},
        {"id", "design"},
        {"name", "Design 视觉与产品批量工厂 Pack"},
        {"version", "0.15.0"},
        {"category", "design"},
        {"builtin", true},
        {"description", "面向设计工作室与电商团队：品牌视觉 DNA 提取、多画幅批量生图、ComfyUI/H3 混合路由与分辨率质检。"},
        {"capabilities", Array{"media_generate", "workflow_run", "qc_inspect", "document_export",
                               "local_engine_bridge", "remote_cluster_dispatch"}},
        {"qc_defaults", Object{{"min_width", 1280}, {"min_score", 0.8}, {"max_attempts", 3}}},
        {"skills", Array{
            Object{{"id", "design-brand-dna"}, {"title", "品牌主视觉 DNA 与布光规范抽取"},
                   {"output_contract", "style_dna_spec"}},
            Object{{"id", "design-multi-ratio"}, {"title", "横竖屏多画幅批量延展与构图保护"},
                   {"output_contract", "batch_kv_pack"}}}},
        {"workflows", pickWorkflows("design")}};

    Object research{
        {"schema", "fbwx-pack/1"},
        {"id", "research-office"},
        {"name", "Research & Office 通用研究办公 Pack"},
        {"version", "0.15.0"},
        {"category", "research"},
        {"builtin", true},
        {"description", "面向个人与公司团队的通用 Agent 工作台：资料调研、结构化报告撰写、信息图配图与标准化交付包。"},
        {"capabilities", Array{"media_generate", "workflow_run", "qc_inspect", "document_export",
                               "workspace_read", "workspace_write"}},
        {"qc_defaults", Object{{"min_score", 0.75}, {"max_attempts", 2}}},
        {"skills", Array{
            Object{{"id", "office-deep-brief"}, {"title", "多源资料归纳与可执行决策简报"},
                   {"output_contract", "executive_brief_md"}},
            Object{{"id", "office-infographic"}, {"title", "数据图表与汇报封面视觉化生成"},
                   {"output_contract", "presentation_visuals"}}}},
        {"workflows", pickWorkflows("research-office")}};

    return {director, design, research};
}

Array listPacks(const Store &store, const QString &appRoot) {
    QMap<QString, Object> packs;
    for (const auto &entry : builtinPacks()) {
        auto obj = entry.toObject();
        obj["source"] = "builtin";
        packs.insert(obj["id"].toString(), obj);
    }
    if (!appRoot.isEmpty()) loadDiskPacks(QDir(appRoot).filePath("packs"), packs);
    loadDiskPacks(QDir(store.root()).filePath("packs"), packs);
    for (const auto &entry : store.setting(installedSetting)["packs"].toArray()) {
        auto obj = entry.toObject();
        const QString id = obj["id"].toString();
        if (!id.isEmpty()) {
            obj["source"] = "installed";
            packs.insert(id, obj);
        }
    }

    Array out;
    for (auto it = packs.begin(); it != packs.end(); ++it) {
        auto p = it.value();
        p["enabled"] = isEnabled(store, p["id"].toString());
        out.append(p);
    }
    return out;
}

Object installManifest(Store &store, const Object &manifest) {
    validateManifest(manifest);
    auto saved = store.setting(installedSetting)["packs"].toArray();
    bool replaced = false;
    for (int i = 0; i < saved.size(); ++i) {
        if (saved[i].toObject()["id"] == manifest["id"]) {
            saved[i] = manifest;
            replaced = true;
            break;
        }
    }
    if (!replaced) saved.append(manifest);
    store.setSetting(installedSetting, Object{{"packs", saved}});
    setEnabled(store, manifest["id"].toString(), true);
    for (const auto &wfVal : manifest["workflows"].toArray()) {
        WorkflowEngine::saveTemplate(store, wfVal.toObject());
    }
    return manifest;
}

Object installFromDirectory(Store &store, const QString &directoryPath) {
    const QString manifestPath = QDir(directoryPath).filePath("pack.json");
    need(QFileInfo::exists(manifestPath), "目录中未找到 pack.json：" + directoryPath);
    const auto manifest = readJson(manifestPath);
    return installManifest(store, manifest);
}

bool setEnabled(Store &store, const QString &packId, bool enabled) {
    if (!validPackId(packId)) return false;
    auto state = store.setting(enabledSetting);
    state[packId] = enabled;
    store.setSetting(enabledSetting, state);
    return true;
}

bool isEnabled(const Store &store, const QString &packId) {
    const auto state = store.setting(enabledSetting);
    if (state.contains(packId)) return state[packId].toBool(true);
    return true; // installed & built-in packs enabled by default for zero-friction onboarding
}

Array activeSkills(const Store &store, const QString &appRoot) {
    Array skills;
    for (const auto &entry : listPacks(store, appRoot)) {
        const auto pack = entry.toObject();
        if (!pack["enabled"].toBool(true)) continue;
        for (const auto &sVal : pack["skills"].toArray()) {
            auto s = sVal.toObject();
            s["pack_id"] = pack["id"];
            s["pack_name"] = pack["name"];
            skills.append(s);
        }
    }
    return skills;
}

Array activeWorkflows(const Store &store, const QString &appRoot) {
    Array result;
    QSet<QString> ids;
    for (const auto &entry : listPacks(store, appRoot)) {
        const auto pack = entry.toObject();
        if (!pack["enabled"].toBool(true)) continue;
        for (const auto &wfVal : pack["workflows"].toArray()) {
            const auto wf = wfVal.toObject();
            const QString id = wf["id"].toString();
            if (!id.isEmpty() && !ids.contains(id)) {
                ids.insert(id);
                result.append(wf);
            }
        }
    }
    return result;
}

Object exportPack(const Store &store, const QString &packId, const QString &appRoot) {
    for (const auto &entry : listPacks(store, appRoot)) {
        auto pack = entry.toObject();
        if (pack["id"].toString() == packId) {
            pack.remove("path");
            pack.remove("source");
            pack["exported_at"] = nowSeconds();
            return pack;
        }
    }
    throw Failure("未找到行业 Pack：" + packId);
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

    test("内置三大官方行业 Pack 通过沙箱能力与内嵌工作流校验", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        const auto packs = listPacks(store);
        needLocal(packs.size() == 3, "内置行业 Pack 数量错误");
        for (const auto &entry : packs) validateManifest(entry.toObject());
        needLocal(activeSkills(store).size() >= 7, "已启用技能聚合数量不足");
        needLocal(activeWorkflows(store).size() >= 4, "已启用工作流聚合数量不足");
    });

    test("支持自定义行业 Pack 目录安装、启停隔离与非法能力拦截", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        QTemporaryDir packDir;
        Object customPack{
            {"schema", "fbwx-pack/1"},
            {"id", "industrial-cad"},
            {"name", "工业外观与装配审查 Pack"},
            {"version", "1.0.0"},
            {"category", "industrial"},
            {"capabilities", Array{"media_generate", "workflow_run", "qc_inspect"}},
            {"skills", Array{Object{{"id", "cad-render-qc"}, {"title", "工业级渲染质感核验"}}}},
            {"workflows", Array{Object{
                {"schema", "fbwx-workflow/1"},
                {"id", "sop-industrial-review"},
                {"pack", "industrial-cad"},
                {"name", "工业外观方案批量评审"},
                {"nodes", Array{Object{{"id", "step1"}, {"title", "参数拆解"}, {"type", "llm_step"}}}}}}}};
        writeBytes(QDir(packDir.path()).filePath("pack.json"), json(customPack, true));

        const auto installed = installFromDirectory(store, packDir.path());
        needLocal(installed["id"].toString() == "industrial-cad", "目录安装 Pack 失败");
        needLocal(!WorkflowEngine::loadTemplate(store, "sop-industrial-review").isEmpty(),
                  "安装 Pack 时未自动注册内嵌工作流");

        setEnabled(store, "industrial-cad", false);
        bool stillActive = false;
        for (const auto &s : activeSkills(store)) {
            if (s.toObject()["pack_id"].toString() == "industrial-cad") stillActive = true;
        }
        needLocal(!stillActive, "停用 Pack 后其技能仍被激活");

        // Unauthorized capability must be rejected
        bool rejected = false;
        try {
            auto evil = customPack;
            evil["id"] = "evil-pack";
            evil["capabilities"] = Array{"kernel_root_bypass"};
            validateManifest(evil);
        } catch (const Failure &) {
            rejected = true;
        }
        needLocal(rejected, "未授权能力声明未被能力沙箱拦截");
    });

    return checks;
}

} // namespace PackRegistry
