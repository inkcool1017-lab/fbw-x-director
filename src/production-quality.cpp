#include "production-quality.h"

#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace ProductionQuality {
namespace {

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

QString formatSrtTimestamp(double seconds) {
    const qint64 totalMs = qMax<qint64>(0, qRound64(seconds * 1000.0));
    const qint64 ms = totalMs % 1000;
    const qint64 totalSec = totalMs / 1000;
    const qint64 sec = totalSec % 60;
    const qint64 totalMin = totalSec / 60;
    const qint64 min = totalMin % 60;
    const qint64 hr = totalMin / 60;
    return QString("%1:%2:%3,%4")
        .arg(hr, 2, 10, QChar('0'))
        .arg(min, 2, 10, QChar('0'))
        .arg(sec, 2, 10, QChar('0'))
        .arg(ms, 3, 10, QChar('0'));
}

QString adoptedMediaIdForAsset(const Object &asset) {
    const QString adopted = asset["adopted"].toString().trimmed();
    for (const auto &v : asset["versions"].toArray()) {
        const auto ver = v.toObject();
        if (!adopted.isEmpty() && ver["id"].toString() == adopted && !ver["media_id"].toString().isEmpty()) {
            return ver["media_id"].toString();
        }
    }
    if (!asset["anchor_media_id"].toString().isEmpty()) return asset["anchor_media_id"].toString();
    if (!asset["media_id"].toString().isEmpty()) return asset["media_id"].toString();
    return {};
}

} // namespace

Object resolveShotAnchors(const Object &project, const QString &shotId) {
    Object targetShot;
    for (const auto &entry : project["shots"].toArray()) {
        const auto s = entry.toObject();
        if (s["id"].toString() == shotId) {
            targetShot = s;
            break;
        }
    }
    need(!targetShot.isEmpty(), "未找到指定镜头：" + shotId);

    QSet<QString> linkedAssetIds;
    for (const auto &idVal : targetShot["asset_ids"].toArray()) linkedAssetIds.insert(idVal.toString());
    for (const auto &idVal : targetShot["characters"].toArray()) linkedAssetIds.insert(idVal.toString());
    if (!targetShot["location_id"].toString().isEmpty()) linkedAssetIds.insert(targetShot["location_id"].toString());

    const QString shotText = targetShot["title"].toString() + " " + targetShot["visual"].toString() + " " +
                             targetShot["prompt"].toString();

    Array matchedAssets;
    Array referenceMedia;
    QStringList promptAnchors;
    qint64 lockedSeed = targetShot["seed"].toInteger(0);

    for (const auto &entry : project["assets"].toArray()) {
        const auto asset = entry.toObject();
        const QString aid = asset["id"].toString();
        const QString name = asset["name"].toString();
        const bool explicitLink = linkedAssetIds.contains(aid) || (!name.isEmpty() && linkedAssetIds.contains(name));
        const bool textMention = !name.isEmpty() && shotText.contains(name);
        if (!explicitLink && !textMention) continue;

        const QString mediaId = adoptedMediaIdForAsset(asset);
        if (!mediaId.isEmpty() && !referenceMedia.contains(mediaId)) referenceMedia.append(mediaId);
        if (lockedSeed == 0 && asset["locked_seed"].toInteger(0) > 0) lockedSeed = asset["locked_seed"].toInteger(0);

        const QString desc = asset["description"].toString().trimmed();
        if (!desc.isEmpty()) promptAnchors.append(QString("[%1:%2] %3").arg(asset["kind"].toString("asset"), name, desc));
        matchedAssets.append(Object{{"id", aid},
                                    {"name", name},
                                    {"kind", asset["kind"]},
                                    {"anchor_media_id", mediaId},
                                    {"locked_seed", double(asset["locked_seed"].toInteger(0))}});
    }

    const QString styleDna = project["bible"].toObject()["style_notes"].toString().trimmed();
    if (!styleDna.isEmpty()) promptAnchors.append("[StyleDNA] " + styleDna);

    const Object fingerprintBasis{{"shot_id", shotId},
                                  {"reference_media", referenceMedia},
                                  {"style_dna", styleDna},
                                  {"seed", double(lockedSeed)},
                                  {"anchors", promptAnchors.join("|")}};

    return Object{{"schema", "fbwx-shot-anchors/1"},
                  {"shot_id", shotId},
                  {"matched_assets", matchedAssets},
                  {"reference_media", referenceMedia},
                  {"locked_seed", double(lockedSeed)},
                  {"style_dna", styleDna},
                  {"prompt_suffix", promptAnchors.join(" ; ")},
                  {"anchor_fingerprint", digest(fingerprintBasis)}};
}

QString generateSrt(const Array &cues) {
    struct Cue {
        double start = 0.0;
        double end = 0.0;
        QString text;
    };
    QList<Cue> list;
    for (const auto &entry : cues) {
        const auto obj = entry.toObject();
        const double start = obj["start"].toDouble(-1.0);
        const double end = obj["end"].toDouble(-1.0);
        QString text = obj["text"].toString().trimmed();
        text.remove(QRegularExpression(R"([\x00-\x08\x0b\x0c\x0e-\x1f])"));
        need(std::isfinite(start) && std::isfinite(end) && start >= 0.0 && end > start,
             "字幕时间区间无效（需要 0 <= start < end）");
        need(!text.isEmpty(), "字幕文本不能为空");
        list.append({start, end, text});
    }
    std::stable_sort(list.begin(), list.end(), [](const Cue &a, const Cue &b) {
        return a.start < b.start;
    });
    for (int i = 1; i < list.size(); ++i) {
        need(list[i].start + 0.001 >= list[i - 1].end, "字幕存在时间重叠，请先修正时间轴");
    }

    QStringList blocks;
    for (int i = 0; i < list.size(); ++i) {
        blocks.append(QString("%1\n%2 --> %3\n%4")
                          .arg(i + 1)
                          .arg(formatSrtTimestamp(list[i].start), formatSrtTimestamp(list[i].end), list[i].text));
    }
    return blocks.join("\n\n") + (blocks.isEmpty() ? QString() : QStringLiteral("\n"));
}

Object buildAudioMixFilter(bool hasDialogue, bool hasBgm, bool hasSfx, double bgmVolume, double sfxVolume) {
    const double bgm = qBound(0.0, bgmVolume, 1.0);
    const double sfx = qBound(0.0, sfxVolume, 1.0);
    QStringList steps;
    QStringList mixInputs;
    int inputIdx = 0;
    QString dialogueTag;

    if (hasDialogue) {
        dialogueTag = QString("[a_dlg]");
        steps.append(QString("[%1:a]aresample=48000,volume=1.0[a_dlg_raw]").arg(inputIdx++));
        if (hasBgm) {
            steps.append("[a_dlg_raw]asplit=2[a_dlg][a_dlg_sc]");
        } else {
            steps.append("[a_dlg_raw]acopy[a_dlg]");
        }
        mixInputs.append(dialogueTag);
    }

    if (hasBgm) {
        const int bgmIdx = inputIdx++;
        if (hasDialogue) {
            steps.append(QString("[%1:a]aresample=48000,volume=%2[a_bgm_pre]").arg(bgmIdx).arg(bgm, 0, 'f', 2));
            steps.append(
                "[a_bgm_pre][a_dlg_sc]sidechaincompress=threshold=0.05:ratio=6:attack=25:release=280[a_bgm_ducked]");
            mixInputs.append("[a_bgm_ducked]");
        } else {
            steps.append(QString("[%1:a]aresample=48000,volume=%2[a_bgm]").arg(bgmIdx).arg(bgm, 0, 'f', 2));
            mixInputs.append("[a_bgm]");
        }
    }

    if (hasSfx) {
        steps.append(QString("[%1:a]aresample=48000,volume=%2[a_sfx]").arg(inputIdx++).arg(sfx, 0, 'f', 2));
        mixInputs.append("[a_sfx]");
    }

    need(!mixInputs.isEmpty(), "至少需要一条有效音轨（对白/BGM/音效）");
    if (mixInputs.size() == 1) {
        steps.append(QString("%1loudnorm=I=-14:TP=-1.5:LRA=11[a_out]").arg(mixInputs.first()));
    } else {
        steps.append(QString("%1amix=inputs=%2:duration=longest:normalize=0,loudnorm=I=-14:TP=-1.5:LRA=11[a_out]")
                         .arg(mixInputs.join(""), QString::number(mixInputs.size())));
    }

    return Object{{"schema", "fbwx-audio-mix/1"},
                  {"ducking_enabled", hasDialogue && hasBgm},
                  {"inputs", inputIdx},
                  {"output_label", "[a_out]"},
                  {"filter_complex", steps.join(";")}};
}

Object DualQcResult::toJson() const {
    return Object{{"schema", "fbwx-dual-qc/1"},
                  {"passed", passed},
                  {"hard_passed", hardPassed},
                  {"semantic_passed", semanticPassed},
                  {"score", score},
                  {"hard_score", hardScore},
                  {"semantic_score", semanticScore},
                  {"hard_issues", QJsonArray::fromStringList(hardIssues)},
                  {"semantic_issues", QJsonArray::fromStringList(semanticIssues)},
                  {"repair_prompt_hint", repairPromptHint},
                  {"critique", critique}};
}

DualQcResult evaluateDualLayerQc(const Object &node, const Object &output, const Object &qcSpec,
                                 const Object &anchorContext, const SemanticQcHook &vlmHook) {
    DualQcResult r;
    if (qcSpec.isEmpty() && !vlmHook) return r;

    // ---- Layer 1: Hard Technical QC ----
    double hardPenalty = 0.0;
    QStringList repairHints;

    if (qcSpec["require_non_empty"].toBool(false)) {
        const bool hasContent = !output.isEmpty() &&
                                (!output["text"].toString().trimmed().isEmpty() || !output["media_id"].toString().isEmpty() ||
                                 !output["file_path"].toString().isEmpty() || !output["items"].toArray().isEmpty() ||
                                 output["bytes"].toInt(0) > 0);
        if (!hasContent) {
            r.hardIssues.append("节点输出为空");
            repairHints.append("必须返回完整非空内容或媒体文件");
            hardPenalty += 0.65;
        }
    }

    for (const auto &reqKey : qcSpec["required_keys"].toArray()) {
        const QString k = reqKey.toString();
        if (!output.contains(k) || output[k].isNull() || (output[k].isString() && output[k].toString().trimmed().isEmpty())) {
            r.hardIssues.append("缺少必填字段：" + k);
            repairHints.append("补充必填字段 " + k);
            hardPenalty += 0.35;
        }
    }

    int actualWidth = output["width"].toInt(0);
    int actualHeight = output["height"].toInt(0);
    const QString filePath = output["file_path"].toString().trimmed();
    if (!filePath.isEmpty()) {
        const QFileInfo fi(filePath);
        if (!fi.exists() || fi.size() <= 0) {
            r.hardIssues.append("产出媒体文件不存在或为空：" + fi.fileName());
            repairHints.append("确保媒体生成并完整写入磁盘");
            hardPenalty += 0.70;
        } else if (actualWidth <= 0 || actualHeight <= 0) {
            QImageReader reader(filePath);
            const QSize imgSize = reader.size();
            if (imgSize.isValid()) {
                actualWidth = imgSize.width();
                actualHeight = imgSize.height();
            }
        }
    }

    const int minWidth = qcSpec["min_width"].toInt(0);
    const int minHeight = qcSpec["min_height"].toInt(0);
    if (minWidth > 0 && actualWidth < minWidth) {
        r.hardIssues.append(QString("画面宽度不足（%1 < %2）").arg(actualWidth).arg(minWidth));
        repairHints.append(QString("提升输出分辨率，宽度不低于 %1px").arg(minWidth));
        hardPenalty += 0.45;
    }
    if (minHeight > 0 && actualHeight < minHeight) {
        r.hardIssues.append(QString("画面高度不足（%1 < %2）").arg(actualHeight).arg(minHeight));
        repairHints.append(QString("提升输出分辨率，高度不低于 %1px").arg(minHeight));
        hardPenalty += 0.45;
    }

    const double minDuration = qcSpec["min_duration"].toDouble(0.0);
    if (minDuration > 0.0 && output["duration"].toDouble(0.0) < minDuration) {
        r.hardIssues.append(QString("媒体时长不足（%1s < %2s）").arg(output["duration"].toDouble(0.0)).arg(minDuration));
        repairHints.append(QString("保证视频/音频有效时长不低于 %1 秒").arg(minDuration));
        hardPenalty += 0.45;
    }

    if (output["black_frame_ratio"].toDouble(0.0) > 0.25) {
        r.hardIssues.append("检测到高比例黑帧/闪烁异常");
        repairHints.append("避免黑场闪烁，保持镜头曝光与主体可见");
        hardPenalty += 0.50;
    }
    if (output["silent_audio"].toBool(false)) {
        r.hardIssues.append("检测到静音音轨");
        repairHints.append("确保对白或配乐轨包含有效音频电平");
        hardPenalty += 0.40;
    }

    r.hardScore = qBound(0.0, 1.0 - hardPenalty, 1.0);
    r.hardPassed = r.hardIssues.isEmpty();

    // ---- Layer 2: Semantic / VLM Visual Consistency QC ----
    double semScore = 1.0;
    if (vlmHook) {
        const Object vlm = vlmHook(node, output, anchorContext);
        if (vlm.contains("score") && vlm["score"].isDouble()) {
            semScore = qBound(0.0, vlm["score"].toDouble(), 1.0);
        }
        for (const auto &iss : vlm["issues"].toArray()) {
            const QString s = iss.toString().trimmed();
            if (!s.isEmpty()) r.semanticIssues.append(s);
        }
        const QString hint = vlm["repair_hint"].toString().trimmed();
        if (!hint.isEmpty()) repairHints.append(hint);
    } else if (output.contains("vlm_review") && output["vlm_review"].isObject()) {
        const auto vlm = output["vlm_review"].toObject();
        if (vlm.contains("score") && vlm["score"].isDouble()) semScore = qBound(0.0, vlm["score"].toDouble(), 1.0);
        for (const auto &iss : vlm["issues"].toArray()) {
            const QString s = iss.toString().trimmed();
            if (!s.isEmpty()) r.semanticIssues.append(s);
        }
        const QString hint = vlm["repair_hint"].toString().trimmed();
        if (!hint.isEmpty()) repairHints.append(hint);
    } else if (output.contains("quality_score") && output["quality_score"].isDouble()) {
        semScore = qBound(0.0, output["quality_score"].toDouble(), 1.0);
    }

    // Consistency anchor compliance check if project anchors are required
    if (qcSpec["require_anchors"].toBool(false) && !anchorContext.isEmpty()) {
        const QString expectedFp = anchorContext["anchor_fingerprint"].toString();
        const QString actualFp = output["anchor_fingerprint"].toString();
        if (!expectedFp.isEmpty() && actualFp != expectedFp) {
            r.semanticIssues.append("未注入跨镜角色/场景一致性锚点指纹");
            repairHints.append("注入已锁定角色与场景参考锚点，确保跨镜外貌与服装一致");
            semScore = qMin(semScore, 0.55);
        }
    }

    const double minScore = qcSpec["min_score"].toDouble(0.75);
    r.semanticScore = qBound(0.0, semScore, 1.0);
    r.semanticPassed = r.semanticIssues.isEmpty() && r.semanticScore >= minScore;

    // Combine hard + semantic scores cleanly (respecting explicit quality_score if hard passed)
    if (output.contains("quality_score") && output["quality_score"].isDouble() && !vlmHook && r.hardPassed) {
        r.score = r.semanticScore;
    } else {
        r.score = qBound(0.0, 0.55 * r.hardScore + 0.45 * r.semanticScore, 1.0);
        if (!r.hardPassed) r.score = qMin(r.score, r.hardScore);
    }

    r.passed = r.hardPassed && r.semanticPassed && r.score >= minScore;
    r.repairPromptHint = repairHints.join("；");

    QStringList allIssues = r.hardIssues + r.semanticIssues;
    if (!r.passed && allIssues.isEmpty()) {
        allIssues.append(QString("综合质检分不足（%1 < %2）").arg(r.score, 0, 'f', 2).arg(minScore, 0, 'f', 2));
    }
    r.critique = allIssues.join("；");
    if (!r.repairPromptHint.isEmpty() && !r.critique.contains(r.repairPromptHint)) {
        r.critique = r.critique.isEmpty() ? r.repairPromptHint : (r.critique + " | 修复建议：" + r.repairPromptHint);
    }
    return r;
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

    test("跨镜资产一致性锚点自动解析角色参考图、锁定 Seed 与 StyleDNA 指纹", [&] {
        Object project{
            {"bible", Object{{"style_notes", "2.39:1 变形镜头，冷青琥珀霓虹"}}},
            {"assets", Array{
                Object{{"id", "char_lin"},
                       {"kind", "character"},
                       {"name", "林岚"},
                       {"description", "黑短发机能风衣"},
                       {"locked_seed", 20261218},
                       {"adopted", "v2"},
                       {"versions", Array{
                           Object{{"id", "v1"}, {"media_id", "med_old"}},
                           Object{{"id", "v2"}, {"media_id", "med_lin_fourview"}}}}},
                Object{{"id", "loc_roof"},
                       {"kind", "location"},
                       {"name", "雨夜天台"},
                       {"anchor_media_id", "med_roof_ref"},
                       {"description", "湿润混凝土天台"}}}},
            {"shots", Array{
                Object{{"id", "shot_02"},
                       {"title", "林岚在雨夜天台解码"},
                       {"visual", "手持特写，林岚凝视终端"},
                       {"asset_ids", Array{"char_lin"}}}}}};

        const auto anchors = resolveShotAnchors(project, "shot_02");
        const auto refs = anchors["reference_media"].toArray();
        needLocal(refs.size() == 2 && refs.contains("med_lin_fourview") && refs.contains("med_roof_ref"),
                  "未自动汇集角色采用图与场景参考图");
        needLocal(anchors["locked_seed"].toInteger() == 20261218, "未继承角色锁定 Seed");
        needLocal(anchors["prompt_suffix"].toString().contains("StyleDNA"), "未注入 StyleDNA");
        needLocal(!anchors["anchor_fingerprint"].toString().isEmpty(), "未生成一致性指纹");
    });

    test("SRT 字幕生成器输出规范时间码并拦截重叠字幕", [&] {
        const auto srt = generateSrt(Array{
            Object{{"start", 0.5}, {"end", 3.25}, {"text", "暴雨中的信号已经接通。"}},
            Object{{"start", 3.5}, {"end", 6.0}, {"text", "准备撤离天台。"}}});
        needLocal(srt.contains("00:00:00,500 --> 00:00:03,250"), "首条 SRT 时间码格式错误");
        needLocal(srt.contains("2\n00:00:03,500 --> 00:00:06,000"), "第二条 SRT 时间码格式错误");

        bool overlapRejected = false;
        try {
            generateSrt(Array{
                Object{{"start", 0.0}, {"end", 4.0}, {"text", "A"}},
                Object{{"start", 3.0}, {"end", 5.0}, {"text", "B"}}});
        } catch (const Failure &) {
            overlapRejected = true;
        }
        needLocal(overlapRejected, "重叠字幕未被拒绝");
    });

    test("多轨混音滤镜自动开启人声优先 BGM 闪避与 -14 LUFS 响度规范", [&] {
        const auto mix = buildAudioMixFilter(true, true, true, 0.30, 0.80);
        needLocal(mix["ducking_enabled"].toBool(), "对白+BGM 未启用 sidechain 闪避");
        const QString graph = mix["filter_complex"].toString();
        needLocal(graph.contains("sidechaincompress") && graph.contains("amix=inputs=3") && graph.contains("loudnorm=I=-14"),
                  "多轨混音滤镜图缺失核心处理节点");
    });

    test("双层自动质检（硬技术指标 + VLM 语义一致性）识别异常并生成可执行的修复提示词", [&] {
        const Object node{{"id", "shot_img"}, {"type", "image_batch"}};
        const Object qcSpec{{"min_width", 1024}, {"min_score", 0.80}, {"require_anchors", true}};
        const Object anchors{{"anchor_fingerprint", "fp-hero-v2"}};
        const Object badOutput{{"width", 512}, {"height", 512}, {"black_frame_ratio", 0.35}, {"anchor_fingerprint", ""}};

        SemanticQcHook vlm = [](const Object &, const Object &, const Object &) {
            return Object{{"score", 0.48},
                          {"issues", Array{"人物面部轻微畸变", "服装颜色偏离定妆锚点"}},
                          {"repair_hint", "严格保持深炭色机能风衣与自然五官比例"}};
        };
        const auto badVerdict = evaluateDualLayerQc(node, badOutput, qcSpec, anchors, vlm);
        needLocal(!badVerdict.passed && !badVerdict.hardPassed && !badVerdict.semanticPassed,
                  "双层质检未拦截低分辨率/黑帧/脸崩产出");
        needLocal(badVerdict.repairPromptHint.contains("1024") && badVerdict.repairPromptHint.contains("机能风衣"),
                  "未生成可执行修复提示词");

        const Object goodOutput{{"width", 1920}, {"height", 1080}, {"black_frame_ratio", 0.0}, {"anchor_fingerprint", "fp-hero-v2"}};
        SemanticQcHook goodVlm = [](const Object &, const Object &, const Object &) {
            return Object{{"score", 0.94}, {"issues", Array{}}};
        };
        const auto goodVerdict = evaluateDualLayerQc(node, goodOutput, qcSpec, anchors, goodVlm);
        needLocal(goodVerdict.passed && goodVerdict.hardPassed && goodVerdict.semanticPassed && goodVerdict.score >= 0.90,
                  "高质量达标产出被误判");
    });

    return checks;
}

} // namespace ProductionQuality
