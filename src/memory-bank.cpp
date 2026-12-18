#include "memory-bank.h"

#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>

namespace MemoryBank {
namespace {

constexpr auto settingKey = "studio-memory-bank";

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

QStringList tokenize(const QString &text) {
    QStringList out;
    for (const auto &tok : text.toLower().split(QRegularExpression(R"([\s,，、;；/|]+)"), Qt::SkipEmptyParts)) {
        if (tok.size() >= 1 && !out.contains(tok)) out.append(tok);
    }
    return out;
}

} // namespace

void ensureSeeds(Store &store) {
    if (!store.setting(settingKey)["entries"].toArray().isEmpty()) return;
    const Array seeds{
        Object{{"id", "dna-cyber-noir-239"},
               {"title", "雨夜赛博霓虹 · 2.39:1 变形宽银幕"},
               {"category", "style_dna"},
               {"pack", "director"},
               {"prompt", "2.39:1 anamorphic cinema frame, cold teal rain reflection contrasted with amber neon rim light, natural film grain, restrained cinematic micro-expression"},
               {"style_notes", "冷青与琥珀霓虹对比，避免高饱和糖水色与油腻皮肤，保留雨滴逆光透射"},
               {"recommended_provider", "wan3"},
               {"recommended_deployment", "online"},
               {"qc_score", 0.94},
               {"tags", Array{"科幻", "雨夜", "霓虹", "宽银幕", "电影感"}},
               {"use_count", 3},
               {"created_at", nowSeconds()},
               {"updated_at", nowSeconds()}},
        Object{{"id", "dna-minimal-hardware-kv"},
               {"title", "极简旗舰硬件 · 影棚拉丝金属主视觉"},
               {"category", "prompt_recipe"},
               {"pack", "design"},
               {"prompt", "minimalist studio commercial photography, brushed titanium and matte anodized aluminum texture, 45-degree soft rim key light, subtle floor reflection, 8k industrial catalog aesthetic"},
               {"style_notes", "极简暗调影棚布光，无多余文字水印，突出工业结构倒角与微距材质"},
               {"recommended_provider", "local-comfyui"},
               {"recommended_deployment", "local"},
               {"qc_score", 0.92},
               {"tags", Array{"电商", "主图", "硬件", "工业设计", "极简"}},
               {"use_count", 2},
               {"created_at", nowSeconds()},
               {"updated_at", nowSeconds()}},
        Object{{"id", "dna-character-4view-lock"},
               {"title", "角色四视图与跨镜服装锁定配方"},
               {"category", "character_anchor"},
               {"pack", "director"},
               {"prompt", "character turnaround reference sheet: front view, three-quarter view, side profile, back view, neutral studio lighting, exact consistent face structure, hairstyle, and costume silhouette"},
               {"style_notes", "先锁定主定妆照与四视图锚点，再将参考图与锁定 Seed 注入所有后续分镜与视频节点"},
               {"recommended_provider", "zzdh-h3"},
               {"recommended_deployment", "online"},
               {"qc_score", 0.95},
               {"tags", Array{"角色", "一致性", "四视图", "定妆", "锚点"}},
               {"use_count", 5},
               {"created_at", nowSeconds()},
               {"updated_at", nowSeconds()}}};
    store.setSetting(settingKey, Object{{"schema", "fbwx-memory/1"}, {"entries", seeds}});
}

Array list(const Store &store) {
    return store.setting(settingKey)["entries"].toArray();
}

Object save(Store &store, Object entry) {
    need(!entry["title"].toString().trimmed().isEmpty(), "记忆条目缺少标题");
    if (entry["id"].toString().trimmed().isEmpty()) entry["id"] = uid("dna");
    if (entry["category"].toString().trimmed().isEmpty()) entry["category"] = "style_dna";
    if (!entry.contains("created_at")) entry["created_at"] = nowSeconds();
    entry["updated_at"] = nowSeconds();
    if (!entry.contains("use_count")) entry["use_count"] = 0;

    Array all = list(store);
    bool replaced = false;
    for (int i = 0; i < all.size(); ++i) {
        const auto cur = all[i].toObject();
        const bool sameId = cur["id"].toString() == entry["id"].toString();
        const bool sameDigest = !entry["source_digest"].toString().isEmpty() &&
                                cur["source_digest"].toString() == entry["source_digest"].toString();
        if (sameId || sameDigest) {
            entry["id"] = cur["id"];
            entry["created_at"] = cur["created_at"];
            entry["use_count"] = qMax(cur["use_count"].toInt(), entry["use_count"].toInt());
            all[i] = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) all.append(entry);
    store.setSetting(settingKey, Object{{"schema", "fbwx-memory/1"}, {"entries", all}});
    return entry;
}

bool remove(Store &store, const QString &id) {
    Array all = list(store);
    Array next;
    bool removed = false;
    for (const auto &v : all) {
        if (v.toObject()["id"].toString() == id) {
            removed = true;
        } else {
            next.append(v);
        }
    }
    if (removed) store.setSetting(settingKey, Object{{"schema", "fbwx-memory/1"}, {"entries", next}});
    return removed;
}

void markUsed(Store &store, const QString &id) {
    Array all = list(store);
    for (int i = 0; i < all.size(); ++i) {
        auto obj = all[i].toObject();
        if (obj["id"].toString() == id) {
            obj["use_count"] = obj["use_count"].toInt() + 1;
            obj["updated_at"] = nowSeconds();
            all[i] = obj;
            store.setSetting(settingKey, Object{{"schema", "fbwx-memory/1"}, {"entries", all}});
            return;
        }
    }
}

Array search(const Store &store, const QString &query, const QString &category, int limit) {
    const QStringList tokens = tokenize(query);
    struct Scored {
        double score = 0.0;
        Object item;
    };
    QList<Scored> ranked;
    for (const auto &v : list(store)) {
        const auto item = v.toObject();
        if (!category.trimmed().isEmpty() && item["category"].toString() != category.trimmed()) continue;

        double rel = 0.0;
        if (tokens.isEmpty()) {
            rel = 1.0;
        } else {
            const QString title = item["title"].toString().toLower();
            const QString prompt = item["prompt"].toString().toLower();
            const QString notes = item["style_notes"].toString().toLower();
            QStringList tags;
            for (const auto &t : item["tags"].toArray()) tags.append(t.toString().toLower());
            for (const auto &tok : tokens) {
                if (tags.contains(tok)) rel += 4.0;
                if (title.contains(tok)) rel += 3.0;
                if (notes.contains(tok)) rel += 2.0;
                if (prompt.contains(tok)) rel += 1.5;
            }
            if (rel <= 0.0) continue;
        }
        const double qcBoost = item["qc_score"].toDouble(0.8) * 1.5;
        const double useBoost = qMin(2.0, double(item["use_count"].toInt()) * 0.15);
        ranked.append({rel + qcBoost + useBoost, item});
    }
    std::sort(ranked.begin(), ranked.end(), [](const Scored &a, const Scored &b) {
        if (std::abs(a.score - b.score) > 1e-6) return a.score > b.score;
        return a.item["updated_at"].toDouble() > b.item["updated_at"].toDouble();
    });
    Array out;
    const int cap = qMax(1, limit);
    for (int i = 0; i < ranked.size() && i < cap; ++i) out.append(ranked[i].item);
    return out;
}

int captureFromRun(Store &store, const Object &run) {
    if (run.isEmpty()) return 0;
    const auto wf = run["workflow"].toObject();
    const auto states = run["node_states"].toObject();
    const auto outputs = run["node_outputs"].toObject();
    int captured = 0;

    for (const auto &entry : wf["nodes"].toArray()) {
        const auto n = entry.toObject();
        const QString nid = n["id"].toString();
        const QString type = n["type"].toString();
        if (type == "human_gate" || type == "deliver_pack" || type == "edit_assemble") continue;
        const auto st = states[nid].toObject();
        const QString status = st["status"].toString();
        if (status != "passed") continue;
        const double qc = st["qc_score"].toDouble(0.0);
        if (qc < 0.85) continue;

        const auto out = outputs[nid].toObject();
        const QString prompt = out["prompt"].toString(n["params"].toObject()["prompt"].toString()).trimmed();
        if (prompt.size() < 8) continue;

        const QString srcDigest = st["digest"].toString();
        const QString cat = (type == "image_batch" || type == "comfy_workflow")
                                ? QStringLiteral("style_dna")
                                : (type == "video_batch" || type == "tela_render" ? QStringLiteral("camera_formula")
                                                                                  : QStringLiteral("prompt_recipe"));
        save(store, Object{{"title", QString("%1 · %2").arg(wf["name"].toString("工作流"), n["title"].toString(nid))},
                           {"category", cat},
                           {"pack", wf["pack"].toString("core")},
                           {"prompt", prompt.left(600)},
                           {"style_notes", QString("自动沉淀自高分工作流节点（QC %1 · 线路 %2）")
                                               .arg(qc, 0, 'f', 2)
                                               .arg(st["provider_id"].toString("local"))},
                           {"recommended_provider", st["provider_id"].toString()},
                           {"recommended_deployment", st["deployment"].toString("local")},
                           {"qc_score", qc},
                           {"source_digest", srcDigest},
                           {"tags", Array{wf["pack"].toString("core"), type, st["deployment"].toString("local")}}});
        ++captured;
    }
    return captured;
}

Object recordPreference(Store &store, bool accepted, const QString &title, const QString &prompt,
                        const QString &reason, const QString &pack) {
    const QString cleanTitle = title.trimmed().isEmpty()
                                   ? (accepted ? QStringLiteral("采纳偏好样本") : QStringLiteral("驳回归档避坑规则"))
                                   : title.trimmed();
    return save(store, Object{{"title", (accepted ? "👍 " : "👎 ") + cleanTitle},
                              {"category", accepted ? "style_dna" : "avoidance_rule"},
                              {"preference", accepted ? "chosen" : "rejected"},
                              {"pack", pack.trimmed().isEmpty() ? QStringLiteral("director") : pack.trimmed()},
                              {"prompt", prompt.trimmed()},
                              {"style_notes", reason.trimmed().isEmpty()
                                                  ? (accepted ? QStringLiteral("人工审核采纳的高分偏好样本")
                                                              : QStringLiteral("人工审核驳回的避坑反例，后续生成自动规避"))
                                                  : reason.trimmed()},
                              {"qc_score", accepted ? 0.96 : 0.25},
                              {"tags", Array{pack, accepted ? "chosen" : "rejected"}}});
}

Object compilePromptWithPreferences(const Store &store, const QString &basePrompt, const QString &pack) {
    QStringList positives;
    QStringList negatives;
    for (const auto &v : list(store)) {
        const auto m = v.toObject();
        if (!pack.trimmed().isEmpty() && m["pack"].toString() != pack.trimmed()) continue;
        const QString pref = m["preference"].toString();
        if (pref == "chosen" && positives.size() < 2) {
            const QString cue = m["style_notes"].toString(m["prompt"].toString()).trimmed();
            if (!cue.isEmpty()) positives.append(cue.left(120));
        } else if (pref == "rejected" && negatives.size() < 3) {
            const QString avoid = m["style_notes"].toString(m["prompt"].toString()).trimmed();
            if (!avoid.isEmpty()) negatives.append(avoid.left(120));
        }
    }
    QString compiled = basePrompt.trimmed();
    if (!positives.isEmpty()) compiled += "\n[工作室采纳风格偏好]: " + positives.join("；");
    if (!negatives.isEmpty()) compiled += "\n[工作室历史避坑约束]: 避免 " + negatives.join("；");
    return Object{{"compiled_prompt", compiled},
                  {"positive_applied", QJsonArray::fromStringList(positives)},
                  {"negative_avoidances", QJsonArray::fromStringList(negatives)}};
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

    test("跨项目风格 DNA 记忆库支持种子初始化、语义标签检索、去重沉淀与使用计数", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        ensureSeeds(store);
        needLocal(list(store).size() == 3, "未初始化默认风格 DNA 种子");

        const auto hits = search(store, "霓虹 科幻", "style_dna", 5);
        needLocal(!hits.isEmpty() && hits.first().toObject()["id"].toString() == "dna-cyber-noir-239",
                  "关键词语义检索排序错误");

        markUsed(store, "dna-cyber-noir-239");
        const auto afterUse = search(store, "霓虹", {}, 1).first().toObject();
        needLocal(afterUse["use_count"].toInt() == 4, "记忆复用计数未递增");

        // Auto-capture from a high-QC workflow run (and verify dedup on second capture)
        const Object fakeRun{
            {"workflow", Object{{"name", "旗舰短片流"},
                                {"pack", "director"},
                                {"nodes", Array{
                                    Object{{"id", "n1"}, {"title", "主镜头生图"}, {"type", "image_batch"}},
                                    Object{{"id", "n2"}, {"title", "低分节点"}, {"type", "image_batch"}}}}}},
            {"node_states", Object{
                {"n1", Object{{"status", "passed"}, {"qc_score", 0.93}, {"provider_id", "zzdh-h3"}, {"deployment", "online"}, {"digest", "dg-999"}}},
                {"n2", Object{{"status", "passed"}, {"qc_score", 0.60}, {"provider_id", "local"}, {"deployment", "local"}, {"digest", "dg-low"}}}}},
            {"node_outputs", Object{
                {"n1", Object{{"prompt", "rainy neon rooftop wide shot 2.39:1 cinematic lighting"}}},
                {"n2", Object{{"prompt", "blurry draft output"}}}}}};
        const int c1 = captureFromRun(store, fakeRun);
        needLocal(c1 == 1 && list(store).size() == 4, "高分节点未自动沉淀或误沉淀低分节点");
        captureFromRun(store, fakeRun);
        needLocal(list(store).size() == 4, "相同指纹节点重复沉淀未去重");
        needLocal(remove(store, "dna-minimal-hardware-kv") && list(store).size() == 3, "删除记忆条目失败");

        // Closed-loop preference learning (Chosen vs Rejected)
        recordPreference(store, true, "电影胶片冷青光影", "anamorphic cold teal rim light", "保持克制微表情与胶片颗粒", "director");
        recordPreference(store, false, "塑料油腻高饱和", "oversaturated glossy skin", "油腻塑料皮肤与过曝霓虹", "director");
        const auto compiled = compilePromptWithPreferences(store, "天台雨夜特写", "director");
        const QString pText = compiled["compiled_prompt"].toString();
        needLocal(pText.contains("胶片颗粒") && pText.contains("油腻塑料皮肤"),
                  "偏好闭环 Prompt 编译器未同时注入采纳风格与驳回避坑约束");
    });

    return checks;
}

} // namespace MemoryBank
