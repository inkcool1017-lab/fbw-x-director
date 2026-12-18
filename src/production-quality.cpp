#include "production-quality.h"

#include "access.h"
#include "engine.h"
#include "local-provider.h"
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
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
        } else {
            const Object pxStats = analyzeImagePixels(filePath);
            if (pxStats["valid"].toBool()) {
                if (actualWidth <= 0) actualWidth = pxStats["width"].toInt(0);
                if (actualHeight <= 0) actualHeight = pxStats["height"].toInt(0);
                if (pxStats["black_ratio"].toDouble(0.0) > 0.88) {
                    r.hardIssues.append("像素检测发现全黑画面");
                    repairHints.append("避免纯黑输出，增强主体光照与画面层次");
                    hardPenalty += 0.65;
                } else if (pxStats["luma_stddev"].toDouble(99.0) < 1.5) {
                    r.hardIssues.append("像素检测发现纯色/损坏无内容画面");
                    repairHints.append("生成包含完整构图与细节纹理的有效画面");
                    hardPenalty += 0.55;
                }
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

Object analyzeImagePixels(const QString &imagePath) {
    QImage img(imagePath);
    if (img.isNull()) {
        return Object{{"valid", false}};
    }
    const QImage scaled = (img.width() > 256 || img.height() > 256)
                              ? img.scaled(256, 256, Qt::KeepAspectRatio, Qt::FastTransformation)
                              : img;
    const QImage rgb = scaled.convertToFormat(QImage::Format_RGB888);
    const int w = rgb.width();
    const int h = rgb.height();
    const int total = qMax(1, w * h);
    int blackPixels = 0;
    double sum = 0.0;
    double sumSq = 0.0;
    for (int y = 0; y < h; ++y) {
        const uchar *line = rgb.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const double lum = 0.299 * line[x * 3] + 0.587 * line[x * 3 + 1] + 0.114 * line[x * 3 + 2];
            if (lum < 12.0) ++blackPixels;
            sum += lum;
            sumSq += lum * lum;
        }
    }
    const double mean = sum / double(total);
    const double variance = qMax(0.0, sumSq / double(total) - mean * mean);
    return Object{{"valid", true},
                  {"width", img.width()},
                  {"height", img.height()},
                  {"black_ratio", double(blackPixels) / double(total)},
                  {"mean_luminance", mean},
                  {"luma_stddev", std::sqrt(variance)}};
}

Object invokeLiveVlmQc(Store &store, const Object &node, const QString &imagePath, const Object &anchorContext) {
    if (Access::offlineTest() || imagePath.trimmed().isEmpty() || !QFileInfo::exists(imagePath)) {
        return {};
    }
    const auto chain = LocalProviders::routeChain(store, "chat");
    if (chain.isEmpty()) return {};
    const auto &provider = chain.first();
    const QString key = LocalProviders::key(store, provider.id).trimmed();
    if (LocalProviders::requiresKey(provider) && key.isEmpty()) return {};

    QImage img(imagePath);
    if (img.isNull()) return {};
    const QImage thumb = img.scaled(640, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray jpg;
    QBuffer buf(&jpg);
    buf.open(QIODevice::WriteOnly);
    thumb.save(&buf, "JPEG", 82);

    QUrl url(provider.baseUrl.trimmed());
    QString path = url.path();
    while (path.endsWith('/')) path.chop(1);
    if (!path.endsWith("/chat/completions")) {
        if (path.endsWith("/v1")) url.setPath(path + "/chat/completions");
        else url.setPath(path + "/v1/chat/completions");
    }
    const QString sys = "你是影视质检专家。请严格返回 JSON: {\"score\":0~1,\"issues\":[],\"repair_hint\":\"\"}。检查人脸/手部畸变、黑帧、与角色服装锚点一致性。";
    const QString usr = QString("节点:%1\n锚点:%2")
                            .arg(node["title"].toString(), anchorContext["prompt_suffix"].toString("无"));
    const Object imgUrl{{"url", "data:image/jpeg;base64," + QString::fromLatin1(jpg.toBase64())}};
    const Object userMsg{
        {"role", "user"},
        {"content", Array{Object{{"type", "text"}, {"text", usr}}, Object{{"type", "image_url"}, {"image_url", imgUrl}}}}};
    const QByteArray body = json(Object{
        {"model", provider.model},
        {"messages", Array{Object{{"role", "system"}, {"content", sys}}, userMsg}}});
    try {
        const auto raw = httpRequest(url, body, key.toUtf8(), {});
        const auto doc = QJsonDocument::fromJson(raw).object();
        const QString text = doc["choices"].toArray().first().toObject()["message"].toObject()["content"].toString();
        const int sIdx = text.indexOf('{');
        const int eIdx = text.lastIndexOf('}');
        if (sIdx >= 0 && eIdx > sIdx) {
            return QJsonDocument::fromJson(text.mid(sIdx, eIdx - sIdx + 1).toUtf8()).object();
        }
    } catch (...) {
    }
    return {};
}

double parseTimecodeSeconds(const QString &raw) {
    QString s = raw.trimmed().toLower();
    if (s.endsWith('s')) s.chop(1);
    s = s.trimmed();
    if (s.isEmpty()) return -1.0;
    if (!s.contains(':')) {
        bool ok = false;
        const double val = s.toDouble(&ok);
        return (ok && std::isfinite(val) && val >= 0.0) ? val : -1.0;
    }
    const auto parts = s.split(':');
    if (parts.size() < 2 || parts.size() > 3) return -1.0;
    double total = 0.0;
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const double v = parts[i].toDouble(&ok);
        if (!ok || !std::isfinite(v) || v < 0.0) return -1.0;
        total = total * 60.0 + v;
    }
    return total;
}

Object assemblePlayableMp4(const QString &ffmpegPath, const Array &clips, const QString &audioPath,
                           const QString &outputMp4Path, int width, int height) {
    Array lineage;
    double cursor = 0.0;
    QStringList realFiles;
    QList<double> realDurations;
    QList<bool> realIsImage;

    for (const auto &entry : clips) {
        const auto c = entry.toObject();
        const double dur = qMax(0.5, c["duration"].toDouble(3.0));
        const QString fp = c["file_path"].toString().trimmed();
        lineage.append(Object{{"node_id", c["node_id"].toString()},
                              {"title", c["title"].toString()},
                              {"prompt", c["prompt"].toString()},
                              {"file_path", fp},
                              {"start", cursor},
                              {"end", cursor + dur},
                              {"duration", dur}});
        cursor += dur;
        if (!fp.isEmpty() && QFileInfo::exists(fp)) {
            const QString ext = QFileInfo(fp).suffix().toLower();
            realFiles.append(fp);
            realDurations.append(dur);
            realIsImage.append(QStringList{"png", "jpg", "jpeg", "webp", "bmp"}.contains(ext));
        }
    }

    bool ffmpegUsed = false;
    QString ffmpegError;
    const bool hasFfmpeg = !ffmpegPath.trimmed().isEmpty() && QFileInfo::exists(ffmpegPath);
    if (hasFfmpeg && !realFiles.isEmpty() && !outputMp4Path.trimmed().isEmpty()) {
        QDir().mkpath(QFileInfo(outputMp4Path).absolutePath());
        QStringList args{"-y"};
        QStringList filterSteps;
        QStringList concatInputs;
        for (int i = 0; i < realFiles.size(); ++i) {
            if (realIsImage[i]) {
                args << "-loop" << "1" << "-t" << QString::number(realDurations[i], 'f', 2) << "-i" << realFiles[i];
            } else {
                args << "-i" << realFiles[i];
            }
            filterSteps << QString("[%1:v]scale=%2:%3:force_original_aspect_ratio=decrease,"
                                   "pad=%2:%3:(ow-iw)/2:(oh-ih)/2:color=black,setsar=1,fps=24,format=yuv420p[v%1]")
                               .arg(i)
                               .arg(width)
                               .arg(height);
            concatInputs << QString("[v%1]").arg(i);
        }
        const bool hasAudio = !audioPath.trimmed().isEmpty() && QFileInfo::exists(audioPath);
        if (hasAudio) {
            args << "-i" << audioPath;
        } else {
            args << "-f" << "lavfi" << "-t" << QString::number(qMax(1.0, cursor), 'f', 2)
                 << "-i" << "anullsrc=channel_layout=stereo:sample_rate=48000";
        }
        const int audioInputIdx = int(realFiles.size());
        filterSteps << QString("%1concat=n=%2:v=1:a=0[vout]").arg(concatInputs.join(""), QString::number(realFiles.size()));
        args << "-filter_complex" << filterSteps.join(";")
             << "-map" << "[vout]"
             << "-map" << QString("%1:a").arg(audioInputIdx)
             << "-c:v" << "libx264" << "-preset" << "ultrafast" << "-pix_fmt" << "yuv420p"
             << "-c:a" << "aac" << "-shortest" << outputMp4Path;

        QProcess ff;
        ff.start(ffmpegPath, args);
        if (ff.waitForFinished(45000) && ff.exitCode() == 0 && QFileInfo::exists(outputMp4Path) &&
            QFileInfo(outputMp4Path).size() > 0) {
            ffmpegUsed = true;
        } else {
            ffmpegError = QString::fromUtf8(ff.readAllStandardError()).right(240);
        }
    }

    return Object{{"schema", "fbwx-rough-cut/1"},
                  {"assembled", true},
                  {"ffmpeg_used", ffmpegUsed},
                  {"ffmpeg_error", ffmpegError},
                  {"output_mp4", ffmpegUsed ? outputMp4Path : QString()},
                  {"total_duration", cursor},
                  {"clip_count", lineage.size()},
                  {"timeline_lineage", lineage},
                  {"manifest_digest", digest(lineage)}};
}

Object locateNodeByTimecode(const Object &assemblyManifest, double timecodeSec) {
    if (timecodeSec < 0.0) return Object{{"found", false}};
    for (const auto &v : assemblyManifest["timeline_lineage"].toArray()) {
        const auto seg = v.toObject();
        const double st = seg["start"].toDouble(0.0);
        const double en = seg["end"].toDouble(0.0);
        if (timecodeSec >= st - 1e-6 && timecodeSec <= en + 1e-6) {
            return Object{{"found", true},
                          {"node_id", seg["node_id"]},
                          {"title", seg["title"]},
                          {"prompt", seg["prompt"]},
                          {"clip_start", st},
                          {"clip_end", en},
                          {"file_path", seg["file_path"]}};
        }
    }
    return Object{{"found", false}};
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

    test("像素级黑帧/纯色坏图自动拦截与时间码反查血缘节点定位", [&] {
        QTemporaryDir dir;
        const QString blackPath = QDir(dir.path()).filePath("black.png");
        QImage black(64, 64, QImage::Format_RGB32);
        black.fill(Qt::black);
        needLocal(black.save(blackPath), "保存黑图测试夹具失败");

        const auto badRes = evaluateDualLayerQc(Object{{"id", "n_black"}}, Object{{"file_path", blackPath}},
                                                Object{{"min_score", 0.75}});
        needLocal(!badRes.passed && !badRes.hardPassed && badRes.hardIssues.join("").contains("黑"),
                  "像素级黑帧检测未拦截纯黑产出");

        const QString validPath = QDir(dir.path()).filePath("scene.png");
        QImage rich(128, 72, QImage::Format_RGB32);
        for (int y = 0; y < 72; ++y)
            for (int x = 0; x < 128; ++x) rich.setPixelColor(x, y, QColor((x * 2) % 255, (y * 3) % 255, 160));
        needLocal(rich.save(validPath), "保存正常图像夹具失败");

        const auto manifest = assemblePlayableMp4(
            {},
            Array{Object{{"node_id", "hero_assets"}, {"title", "镜1"}, {"file_path", validPath}, {"duration", 3.0}},
                  Object{{"node_id", "video_batch"}, {"title", "镜2"}, {"file_path", validPath}, {"duration", 4.5}}},
            {}, QDir(dir.path()).filePath("out.mp4"));
        needLocal(std::abs(parseTimecodeSeconds("00:05.2") - 5.2) < 1e-4, "时间码解析失败");
        const auto hit = locateNodeByTimecode(manifest, parseTimecodeSeconds("00:05.2"));
        needLocal(hit["found"].toBool() && hit["node_id"].toString() == "video_batch",
                  "时间码血缘反查未命中对应 DAG 节点");
    });

    return checks;
}

} // namespace ProductionQuality
