#include "workflow-engine.h"

#include "access.h"
#include "local-media-adapter.h"
#include "mcp-bridge.h"
#include "memory-bank.h"
#include "production-quality.h"
#include "usage-analytics.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QQueue>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>
#include <future>

namespace WorkflowEngine {
namespace {

constexpr auto templatesSetting = "workflow-templates";
constexpr auto runPrefix = "workflow-run/";
constexpr auto cachePrefix = "workflow-cache/";

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

QString outputCategoryForNode(const Object &node) {
    const QString explicitOut = node["output"].toString().trimmed();
    if (!explicitOut.isEmpty()) return explicitOut;
    const QString kind = node["type"].toString().trimmed();
    if (kind == "llm_step") return QStringLiteral("chat");
    if (kind == "image_batch" || kind == "comfy_workflow") return QStringLiteral("image");
    if (kind == "video_batch" || kind == "tela_render") return QStringLiteral("video");
    if (kind == "audio_step") return QStringLiteral("audio");
    return {};
}

QString resolveTemplateString(QString text, const Object &inputs, const Object &nodeOutputs) {
    static const QRegularExpression re(R"(\{\{\s*([a-zA-Z0-9_.\-]+)\s*\}\})");
    auto it = re.globalMatch(text);
    struct Replacement {
        int start;
        int len;
        QString value;
    };
    QList<Replacement> reps;
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = m.captured(1);
        QJsonValue val;
        if (path.startsWith("inputs.")) {
            val = inputs.value(path.mid(7));
        } else if (path.startsWith("nodes.")) {
            const auto parts = path.mid(6).split('.');
            if (parts.size() >= 2) {
                QJsonValue cur = nodeOutputs.value(parts[0]);
                for (int i = 1; i < parts.size(); ++i) {
                    if (cur.isObject()) cur = cur.toObject().value(parts[i]);
                    else cur = QJsonValue();
                }
                val = cur;
            }
        }
        if (!val.isUndefined() && !val.isNull()) {
            const QString str = val.isString() ? val.toString() : QString::fromUtf8(json(val));
            reps.append({int(m.capturedStart(0)), int(m.capturedLength(0)), str});
        }
    }
    for (int i = reps.size() - 1; i >= 0; --i) {
        text.replace(reps[i].start, reps[i].len, reps[i].value);
    }
    return text;
}

QJsonValue resolveValue(const QJsonValue &val, const Object &inputs, const Object &nodeOutputs) {
    if (val.isString()) return resolveTemplateString(val.toString(), inputs, nodeOutputs);
    if (val.isObject()) {
        Object out;
        const auto obj = val.toObject();
        for (auto it = obj.begin(); it != obj.end(); ++it)
            out[it.key()] = resolveValue(it.value(), inputs, nodeOutputs);
        return out;
    }
    if (val.isArray()) {
        Array out;
        for (const auto &el : val.toArray()) out.append(resolveValue(el, inputs, nodeOutputs));
        return out;
    }
    return val;
}

Object findNode(const Object &workflow, const QString &nodeId) {
    for (const auto &entry : workflow["nodes"].toArray()) {
        const auto n = entry.toObject();
        if (n["id"].toString() == nodeId) return n;
    }
    return {};
}

QSet<QString> collectDownstream(const Object &workflow, const QString &rootNodeId) {
    QMap<QString, QStringList> children;
    for (const auto &entry : workflow["nodes"].toArray()) {
        const auto n = entry.toObject();
        const QString id = n["id"].toString();
        for (const auto &dep : n["depends_on"].toArray()) {
            children[dep.toString()].append(id);
        }
    }
    QSet<QString> visited;
    QQueue<QString> q;
    q.enqueue(rootNodeId);
    visited.insert(rootNodeId);
    while (!q.isEmpty()) {
        const QString cur = q.dequeue();
        for (const auto &next : children.value(cur)) {
            if (!visited.contains(next)) {
                visited.insert(next);
                q.enqueue(next);
            }
        }
    }
    return visited;
}

Object loadProjectSafe(const Store &store, const QString &projectId) {
    if (projectId.trimmed().isEmpty() || projectId == "default") return {};
    try {
        return store.get(projectId);
    } catch (...) {
        return {};
    }
}

Object collectProjectAnchors(const Object &project) {
    const auto shots = project["shots"].toArray();
    if (shots.isEmpty()) return {};
    try {
        return ProductionQuality::resolveShotAnchors(project, shots.first().toObject()["id"].toString());
    } catch (...) {
        return {};
    }
}

bool canInvokeLiveProvider(Store &store, const LocalProviders::Provider &provider) {
    if (Access::offlineTest()) return false;
    if (provider.id.isEmpty() || provider.id == "builtin-local" || !provider.enabled) return false;
    if (provider.baseUrl.trimmed().isEmpty()) return false;
    if (LocalProviders::requiresKey(provider) && LocalProviders::key(store, provider.id).trimmed().isEmpty()) return false;
    return true;
}

QString invokeLiveChat(Store &store, const LocalProviders::Provider &provider, const QString &prompt) {
    const QString proto = provider.protocol.trimmed().toLower();
    QUrl url(provider.baseUrl.trimmed());
    QString path = url.path();
    while (path.endsWith('/')) path.chop(1);
    QByteArray body;
    const QString apiKey = LocalProviders::key(store, provider.id).trimmed();
    if (proto == "anthropic-messages") {
        if (!path.endsWith("/messages")) url.setPath(path + "/v1/messages");
        body = json(Object{{"model", provider.model},
                           {"max_tokens", 1200},
                           {"messages", Array{Object{{"role", "user"}, {"content", prompt}}}}});
    } else {
        if (!path.endsWith("/chat/completions")) {
            if (path.endsWith("/v1")) url.setPath(path + "/chat/completions");
            else url.setPath(path + "/v1/chat/completions");
        }
        body = json(Object{{"model", provider.model},
                           {"messages", Array{
                               Object{{"role", "system"}, {"content", "你是 FBW-X OS 专业导演与工作流编排专家，请输出清晰、结构化、可直接用于后续生成的中文结果。"}},
                               Object{{"role", "user"}, {"content", prompt}}}}});
    }
    const auto resp = httpRequest(url, body, apiKey.toUtf8(), {});
    const auto doc = QJsonDocument::fromJson(resp).object();
    if (proto == "anthropic-messages") {
        const auto content = doc["content"].toArray();
        if (!content.isEmpty()) return content.first().toObject()["text"].toString().trimmed();
    } else {
        const auto choices = doc["choices"].toArray();
        if (!choices.isEmpty()) return choices.first().toObject()["message"].toObject()["content"].toString().trimmed();
    }
    return {};
}

NodeExecution defaultNodeExecutor(Store &store, const QString &projectId, const Object &node,
                                  const Object &resolvedInput, const LocalProviders::Provider &provider,
                                  const QString &qcFeedback, int attempt, const QString &qualityTier) {
    QElapsedTimer clock;
    clock.start();
    const QString type = node["type"].toString();
    NodeExecution res;
    res.providerId = provider.id;
    res.deployment = provider.deployment;

    const Object project = loadProjectSafe(store, projectId);
    const Object anchors = collectProjectAnchors(project);
    const QString outDir = QDir(store.root()).filePath(
        "workflow-deliverables/" + (projectId.isEmpty() ? QStringLiteral("default") : projectId));
    QDir().mkpath(outDir);

    if (type == "qc_gate") {
        const auto verdict = evaluateQc(node, resolvedInput, node["qc"].toObject());
        res.ok = verdict.passed;
        res.output = Object{{"qc_passed", verdict.passed},
                            {"score", verdict.score},
                            {"breakdown", verdict.breakdown},
                            {"issues", QJsonArray::fromStringList(verdict.issues)},
                            {"critique", verdict.critique}};
        if (!verdict.passed) res.error = verdict.critique;
        res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
        return res;
    }

    if (type == "mcp_tool") {
        const QString serverId = resolvedInput["server_id"].toString(node["server_id"].toString());
        const QString toolName = resolvedInput["tool"].toString(node["tool"].toString());
        const Object args = resolvedInput["arguments"].isObject() ? resolvedInput["arguments"].toObject() : resolvedInput;
        if (!serverId.isEmpty() && !toolName.isEmpty() && !McpBridge::listServers(store).isEmpty()) {
            try {
                const auto mcpRes = McpBridge::callTool(store, serverId, toolName, args, node["pack"].toString());
                res.ok = !mcpRes["is_error"].toBool(false);
                res.output = Object{{"text", QString::fromUtf8(json(mcpRes["content"], false))},
                                    {"mcp", mcpRes},
                                    {"server_id", serverId},
                                    {"tool", toolName},
                                    {"execution_mode", "live"}};
                if (!res.ok) res.error = "MCP 工具返回错误";
                res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
                return res;
            } catch (const std::exception &e) {
                res.ok = false;
                res.error = QString::fromUtf8(e.what());
                res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
                return res;
            }
        }
        res.ok = true;
        res.output = Object{{"text", QString("[MCP预演] 节点「%1」就绪，可在「团队与生态 -> MCP 工具总线」绑定真实服务").arg(node["title"].toString())},
                            {"server_id", serverId},
                            {"tool", toolName},
                            {"execution_mode", "local_preview"}};
        res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
        return res;
    }

    if (type == "audio_step") {
        const QString prompt = resolvedInput["prompt"].toString(node["title"].toString());
        const Array cues{
            Object{{"start", 0.0}, {"end", 3.5}, {"text", prompt.left(42)}},
            Object{{"start", 3.6}, {"end", 7.0}, {"text", "FBW-X OS 自动对白与氛围音轨对齐"}}};
        const QString srt = ProductionQuality::generateSrt(cues);
        const QString srtPath = QDir(outDir).filePath(node["id"].toString() + ".srt");
        writeBytes(srtPath, srt.toUtf8());
        const Object mixFilter = ProductionQuality::buildAudioMixFilter(true, true, true, 0.32, 0.85);

        Object out{{"text", "已生成 SRT 字幕与人声侧链闪避混音滤镜图"},
                   {"srt_path", srtPath},
                   {"audio_mix", mixFilter},
                   {"duration", 7.0},
                   {"provider_id", provider.id},
                   {"deployment", provider.deployment},
                   {"quality_tier", qualityTier},
                   {"execution_mode", "local_preview"}};

        if (canInvokeLiveProvider(store, provider)) {
            try {
                const auto audioRes = LocalMedia::audio(store, provider, prompt, {}, 7.0);
                if (!audioRes.bytes.isEmpty()) {
                    const QString ext = audioRes.mime.contains("wav") ? "wav" : "mp3";
                    const QString audioPath = QDir(outDir).filePath(node["id"].toString() + "." + ext);
                    writeBytes(audioPath, audioRes.bytes);
                    out["file_path"] = audioPath;
                    out["bytes"] = int(audioRes.bytes.size());
                    out["mime"] = audioRes.mime;
                    out["execution_mode"] = "live";
                    if (!project.isEmpty()) {
                        const auto ing = store.ingest(projectId, audioPath, {{"kind", "audio"}, {"name", node["title"].toString()}});
                        out["media_id"] = ing["id"];
                    }
                }
            } catch (const std::exception &e) {
                res.ok = false;
                res.error = QString::fromUtf8(e.what());
                res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
                return res;
            }
        }
        res.ok = true;
        res.output = out;
        res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
        return res;
    }

    if (type == "edit_assemble") {
        const Object mixFilter = ProductionQuality::buildAudioMixFilter(true, true, false, 0.35, 0.85);
        const QString ffmpegPath = QCoreApplication::applicationDirPath() + "/tools/ffmpeg.exe";
        Array clips;
        QString audioFile;
        for (auto it = resolvedInput.begin(); it != resolvedInput.end(); ++it) {
            if (it.key() == "clips" && it.value().isArray()) {
                clips = it.value().toArray();
            } else if (it.key() == "audio_path" && it.value().isString()) {
                audioFile = it.value().toString();
            }
        }
        if (clips.isEmpty()) {
            // Synthesize timeline segments from upstream dependencies for deterministic lineage tracking
            int idx = 1;
            for (const auto &depVal : node["depends_on"].toArray()) {
                const QString depId = depVal.toString();
                clips.append(Object{{"node_id", depId},
                                    {"title", QString("片段 %1 (%2)").arg(idx++).arg(depId)},
                                    {"file_path", QString()},
                                    {"duration", 4.0},
                                    {"prompt", resolvedInput.value("video").toString(node["title"].toString())}});
            }
        }
        const QString mp4Path = QDir(outDir).filePath("rough-cut-preview.mp4");
        const Object roughCut = ProductionQuality::assemblePlayableMp4(ffmpegPath, clips, audioFile, mp4Path);
        const QString manifestPath = QDir(outDir).filePath("edit-assembly-manifest.json");
        const Object manifest{{"schema", "fbwx-edit-assembly/1"},
                              {"project_id", projectId},
                              {"quality_tier", qualityTier},
                              {"audio_mix", mixFilter},
                              {"rough_cut", roughCut},
                              {"timeline_lineage", roughCut["timeline_lineage"]},
                              {"inputs", resolvedInput},
                              {"assembled_at", nowSeconds()}};
        writeBytes(manifestPath, json(manifest, true));
        res.ok = true;
        res.output = Object{{"assembled", true},
                            {"project_id", projectId},
                            {"manifest_path", manifestPath},
                            {"output_mp4", roughCut["output_mp4"]},
                            {"ffmpeg_used", roughCut["ffmpeg_used"]},
                            {"total_duration", roughCut["total_duration"]},
                            {"timeline_lineage", roughCut["timeline_lineage"]},
                            {"audio_mix", mixFilter},
                            {"inputs", resolvedInput},
                            {"summary", roughCut["ffmpeg_used"].toBool()
                                            ? ("已通过 FFmpeg 合成可播放 MP4 粗剪成片：" + roughCut["output_mp4"].toString())
                                            : ("已生成 EditPlan 时间码血缘清单与混音滤镜图：" + manifestPath)}};
        res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
        return res;
    }

    if (type == "deliver_pack") {
        Array artifacts;
        for (auto it = resolvedInput.begin(); it != resolvedInput.end(); ++it) {
            artifacts.append(Object{{"key", it.key()}, {"value", it.value()}});
        }
        const QString pkgPath = QDir(outDir).filePath("delivery-manifest.json");
        const Object pkg{{"schema", "fbwx-delivery-pack/1"},
                         {"project_id", projectId},
                         {"quality_tier", qualityTier},
                         {"artifact_count", artifacts.size()},
                         {"artifacts", artifacts},
                         {"digest", digest(artifacts)},
                         {"delivered_at", nowSeconds()}};
        writeBytes(pkgPath, json(pkg, true));
        res.ok = true;
        res.output = Object{{"delivered", true},
                            {"project_id", projectId},
                            {"delivery_dir", outDir},
                            {"manifest_path", pkgPath},
                            {"artifact_count", artifacts.size()},
                            {"artifacts", artifacts},
                            {"digest", pkg["digest"]}};
        res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
        return res;
    }

    QString prompt = resolvedInput["prompt"].toString(node["title"].toString());
    if (!anchors["prompt_suffix"].toString().isEmpty() && (type == "image_batch" || type == "video_batch" || type == "comfy_workflow" || type == "tela_render")) {
        prompt += "\n[一致性锚点]: " + anchors["prompt_suffix"].toString();
    }
    if (!qcFeedback.isEmpty()) prompt += "\n[QC自动修正指令]: " + qcFeedback;

    // Real LLM invocation when live provider is configured
    if (type == "llm_step" && canInvokeLiveProvider(store, provider)) {
        try {
            const QString reply = invokeLiveChat(store, provider, prompt);
            if (!reply.isEmpty()) {
                res.ok = true;
                res.output = Object{{"text", reply},
                                    {"prompt", prompt},
                                    {"provider_id", provider.id},
                                    {"model", provider.model},
                                    {"deployment", provider.deployment},
                                    {"quality_tier", qualityTier},
                                    {"execution_mode", "live"},
                                    {"attempt", attempt}};
                res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
                return res;
            }
        } catch (const std::exception &e) {
            res.ok = false;
            res.error = QString::fromUtf8(e.what());
            res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
            return res;
        }
    }

    // Real Image generation invocation when live provider is configured
    if ((type == "image_batch" || type == "comfy_workflow") && canInvokeLiveProvider(store, provider)) {
        try {
            const QString defaultPreset = qualityTier == "draft" ? QStringLiteral("1k-16_9") : QStringLiteral("2k-16_9");
            const auto preset = resolvedInput["preset"].toString(defaultPreset);
            const auto media = LocalMedia::image(store, provider, prompt, preset);
            const QString ext = media.mime.contains("png") ? "png" : (media.mime.contains("webp") ? "webp" : "jpg");
            const QString filePath = QDir(outDir).filePath(QString("%1-a%2.%3").arg(node["id"].toString()).arg(attempt).arg(ext));
            writeBytes(filePath, media.bytes);
            QImageReader reader(filePath);
            const QSize imgSize = reader.size();
            QString mediaId;
            if (!project.isEmpty()) {
                const auto ing = store.ingest(projectId, filePath, {{"kind", "image"}, {"name", node["title"].toString()}});
                mediaId = ing["id"].toString();
            }
            res.ok = true;
            res.output = Object{{"text", QString("已生成图像 %1x%2（%3）").arg(imgSize.width()).arg(imgSize.height()).arg(provider.name)},
                                {"file_path", filePath},
                                {"media_id", mediaId},
                                {"width", imgSize.width()},
                                {"height", imgSize.height()},
                                {"sha256", QString::fromLatin1(QCryptographicHash::hash(media.bytes, QCryptographicHash::Sha256).toHex())},
                                {"anchor_fingerprint", anchors["anchor_fingerprint"]},
                                {"provider_id", provider.id},
                                {"model", media.model},
                                {"mime", media.mime},
                                {"bytes", int(media.bytes.size())},
                                {"receipt", media.receipt},
                                {"quality_tier", qualityTier},
                                {"execution_mode", "live"},
                                {"attempt", attempt}};
            res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
            return res;
        } catch (const std::exception &e) {
            res.ok = false;
            res.error = QString::fromUtf8(e.what());
            res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
            return res;
        }
    }

    // Real Video generation invocation when live provider is configured
    if ((type == "video_batch" || type == "tela_render") && canInvokeLiveProvider(store, provider)) {
        try {
            const QString preset = qualityTier == "draft" ? QStringLiteral("720p") : resolvedInput["preset"].toString("1080p");
            const auto refs = anchors["reference_media"].toArray();
            const auto media = (provider.protocol == "tela" || type == "tela_render")
                                   ? LocalMedia::telaVideo(store, provider, prompt, preset, refs, {})
                                   : LocalMedia::video(store, provider, prompt, preset, refs, {});
            const QString filePath = QDir(outDir).filePath(QString("%1-a%2.mp4").arg(node["id"].toString()).arg(attempt));
            writeBytes(filePath, media.bytes);
            QString mediaId;
            if (!project.isEmpty()) {
                const auto ing = store.ingest(projectId, filePath, {{"kind", "video"}, {"name", node["title"].toString()}});
                mediaId = ing["id"].toString();
            }
            res.ok = true;
            res.output = Object{{"text", QString("已生成视频镜头（%1 · %2）").arg(provider.name, preset)},
                                {"file_path", filePath},
                                {"media_id", mediaId},
                                {"duration", 5.0},
                                {"sha256", QString::fromLatin1(QCryptographicHash::hash(media.bytes, QCryptographicHash::Sha256).toHex())},
                                {"anchor_fingerprint", anchors["anchor_fingerprint"]},
                                {"provider_id", provider.id},
                                {"model", media.model},
                                {"mime", media.mime},
                                {"bytes", int(media.bytes.size())},
                                {"receipt", media.receipt},
                                {"quality_tier", qualityTier},
                                {"execution_mode", "live"},
                                {"attempt", attempt}};
            res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
            return res;
        } catch (const std::exception &e) {
            res.ok = false;
            res.error = QString::fromUtf8(e.what());
            res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
            return res;
        }
    }

    // Structured local-preview execution (honestly marked local_preview when no live provider/key is connected).
    Object out{{"text", QString("[%1·本地预演] 已完成节点「%2」（尝试 #%3 · 档位 %4）").arg(type, node["title"].toString()).arg(attempt).arg(qualityTier)},
               {"prompt", prompt},
               {"provider_id", provider.id},
               {"deployment", provider.deployment},
               {"quality_tier", qualityTier},
               {"execution_mode", "local_preview"},
               {"anchor_fingerprint", anchors["anchor_fingerprint"]},
               {"attempt", attempt}};
    if (type == "image_batch" || type == "comfy_workflow") {
        out["width"] = qualityTier == "draft" ? 1280 : 1920;
        out["height"] = qualityTier == "draft" ? 720 : 1080;
    } else if (type == "video_batch" || type == "tela_render") {
        out["duration"] = 5.0;
    }
    res.ok = true;
    res.output = out;
    res.latencyMs = double(clock.nsecsElapsed()) / 1e6;
    return res;
}

bool cacheEntryStillValid(const Object &cached) {
    if (cached.isEmpty() || !cached["output"].isObject()) return false;
    const auto out = cached["output"].toObject();
    const QString filePath = out["file_path"].toString();
    if (!filePath.isEmpty()) {
        if (!QFileInfo::exists(filePath)) return false;
        const QString expectedSha = out["sha256"].toString();
        if (!expectedSha.isEmpty()) {
            const QString actualSha =
                QString::fromLatin1(QCryptographicHash::hash(readBytes(filePath), QCryptographicHash::Sha256).toHex());
            if (actualSha != expectedSha) return false;
        }
    }
    return true;
}

void saveRun(Store &store, const Object &run) {
    store.setSetting(runPrefix + run["id"].toString(), run);
}

struct WaveNodeTask {
    QString nodeId;
    Object node;
    Object state;
    Object resolvedInput;
    QString nodeDigest;
    QList<LocalProviders::Provider> chain;
    Object qcSpec;
    bool budgetDowngraded = false;
    QString budgetNote;
};

struct WaveNodeOutcome {
    QString nodeId;
    Object state;
    Object output;
    QString nodeDigest;
    bool succeeded = false;
    bool allowCacheWrite = false;
    QString chosenProviderId;
    QString chosenDeployment;
    double lastScore = 0.0;
    Object lastBreakdown;
    QList<Object> telemetryEvents; // {provider_id, ok, latency_ms, error}
};

WaveNodeOutcome runPreparedNode(Store *mainStore, const QString &projectId, const QString &qualityTier,
                                const WaveNodeTask &task, const NodeExecutor &executor, const QcEvaluator &qcEval,
                                const CancelFlag &cancel) {
    WaveNodeOutcome out;
    out.nodeId = task.nodeId;
    out.state = task.state;
    out.nodeDigest = task.nodeDigest;
    out.allowCacheWrite = task.node["cache"].toBool(true);

    const int maxAttempts = qBound(1, task.qcSpec["max_attempts"].toInt(qMax(1, int(task.chain.size()))), 6);
    const bool escalateOnFail =
        task.qcSpec.contains("escalate_on_fail") ? task.qcSpec["escalate_on_fail"].toBool(true) : true;

    QString qcFeedback;
    QString lastError;
    Array attemptLogs;
    double chosenPriceCny = 0.0;
    double totalLatency = 0.0;

    for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
        if (cancel && cancel->load()) {
            lastError = "用户已取消工作流运行";
            break;
        }
        const int providerIdx = escalateOnFail ? qMin(attempt - 1, int(task.chain.size()) - 1) : 0;
        const auto &provider = task.chain[providerIdx];
        out.chosenProviderId = provider.id;
        out.chosenDeployment = provider.deployment;
        chosenPriceCny = provider.deployment == "online" ? (double(provider.priceMicros) / 1000000.0) : 0.0;

        NodeExecution execResult;
        try {
            if (executor) {
                execResult = executor(task.node, task.resolvedInput, provider, qcFeedback, attempt);
            } else if (mainStore) {
                execResult = defaultNodeExecutor(*mainStore, projectId, task.node, task.resolvedInput, provider,
                                                 qcFeedback, attempt, qualityTier);
            } else {
                // Pure parallel fallback when running without mainStore pointer
                execResult.ok = true;
                execResult.providerId = provider.id;
                execResult.deployment = provider.deployment;
                execResult.output = Object{{"text", QString("[%1·并发预演] %2").arg(task.node["type"].toString(), task.node["title"].toString())},
                                           {"execution_mode", "local_preview"}};
            }
        } catch (const std::exception &e) {
            execResult.ok = false;
            execResult.error = QString::fromUtf8(e.what());
        }
        totalLatency += execResult.latencyMs;

        if (!execResult.ok) {
            lastError = execResult.error.isEmpty() ? QStringLiteral("节点执行失败") : execResult.error;
            if (provider.id != "builtin-local") {
                out.telemetryEvents.append(Object{{"provider_id", provider.id},
                                                  {"ok", false},
                                                  {"latency_ms", execResult.latencyMs},
                                                  {"error", lastError}});
            }
            attemptLogs.append(Object{{"attempt", attempt},
                                      {"provider_id", provider.id},
                                      {"deployment", provider.deployment},
                                      {"ok", false},
                                      {"error", lastError},
                                      {"latency_ms", execResult.latencyMs}});
            qcFeedback = "上次执行异常：" + lastError;
            continue;
        }

        const QcVerdict verdict =
            qcEval ? qcEval(task.node, execResult.output, task.qcSpec) : evaluateQc(task.node, execResult.output, task.qcSpec);
        out.lastScore = verdict.score;
        out.lastBreakdown = verdict.breakdown;
        attemptLogs.append(Object{{"attempt", attempt},
                                  {"provider_id", provider.id},
                                  {"deployment", provider.deployment},
                                  {"ok", verdict.passed},
                                  {"qc_score", verdict.score},
                                  {"hard_score", verdict.hardScore},
                                  {"semantic_score", verdict.semanticScore},
                                  {"critique", verdict.critique},
                                  {"repair_prompt_hint", verdict.repairPromptHint},
                                  {"latency_ms", execResult.latencyMs}});

        if (verdict.passed) {
            if (provider.id != "builtin-local") {
                out.telemetryEvents.append(Object{{"provider_id", provider.id},
                                                  {"ok", true},
                                                  {"latency_ms", execResult.latencyMs},
                                                  {"error", QString()}});
            }
            out.output = execResult.output;
            out.succeeded = true;
            break;
        }

        lastError = verdict.critique.isEmpty() ? QStringLiteral("质检未达标") : verdict.critique;
        if (provider.id != "builtin-local") {
            out.telemetryEvents.append(Object{{"provider_id", provider.id},
                                              {"ok", false},
                                              {"latency_ms", execResult.latencyMs},
                                              {"error", lastError}});
        }
        qcFeedback = verdict.repairPromptHint.isEmpty() ? lastError : (lastError + " | " + verdict.repairPromptHint);
    }

    out.state["digest"] = task.nodeDigest;
    out.state["cache_hit"] = false;
    out.state["provider_id"] = out.chosenProviderId;
    out.state["deployment"] = out.chosenDeployment;
    out.state["quality_tier"] = qualityTier;
    out.state["qc_score"] = out.lastScore;
    out.state["qc_breakdown"] = out.lastBreakdown;
    out.state["escalated"] = attemptLogs.size() > 1;
    out.state["budget_downgraded"] = task.budgetDowngraded;
    if (!task.budgetNote.isEmpty()) out.state["budget_note"] = task.budgetNote;
    out.state["estimated_cost_cny"] = chosenPriceCny;
    out.state["media_path"] = out.output["file_path"].toString();
    out.state["execution_mode"] = out.output["execution_mode"].toString("live");
    out.state["latency_ms"] = totalLatency;
    out.state["attempts"] = attemptLogs.size();
    out.state["attempt_logs"] = attemptLogs;
    out.state["updated_at"] = nowSeconds();

    if (out.succeeded) {
        out.state["status"] = "passed";
        out.state["error"] = QString();
    } else if (cancel && cancel->load()) {
        out.state["status"] = "cancelled";
        out.state["error"] = "用户已取消运行";
    } else {
        out.state["status"] = task.qcSpec["review_on_exhausted"].toBool(true) ? "needs_review" : "failed";
        out.state["error"] = lastError;
    }
    return out;
}

Object executeRunLoop(Store &store, Object run, const QSet<QString> &bypassCacheNodes, const NodeExecutor &executor,
                      const QcEvaluator &qcEval, const CancelFlag &cancel = {},
                      const WaveProgressCallback &onWave = {}) {
    const Object workflow = run["workflow"].toObject();
    const QStringList order = validateAndOrder(workflow);
    const Object inputs = run["inputs"].toObject();
    const QString projectId = run["project_id"].toString();
    const QString qualityTier = run["quality_tier"].toString("final");
    QString preferredDeployment = run["preferred_deployment"].toString();
    if (preferredDeployment.isEmpty() && qualityTier == "draft") {
        preferredDeployment = QStringLiteral("local");
    }

    Object nodeStates = run["node_states"].toObject();
    Object nodeOutputs = run["node_outputs"].toObject();
    QMap<QString, QString> nodeDigests;
    for (const auto &nid : order) {
        const auto st = nodeStates[nid].toObject();
        if (!st["digest"].toString().isEmpty()) nodeDigests.insert(nid, st["digest"].toString());
    }

    int executedCount = 0;
    int maxParallelWave = 1;
    bool cancelled = false;

    // Wave-based topological scheduler: executes all independent ready nodes concurrently in each wave.
    for (int waveGuard = 0; waveGuard <= order.size(); ++waveGuard) {
        if (cancel && cancel->load()) {
            cancelled = true;
            break;
        }
        QList<WaveNodeTask> waveTasks;
        bool stateChanged = false;

        for (const auto &nodeId : order) {
            auto state = nodeStates[nodeId].toObject();
            const QString prevStatus = state["status"].toString("pending");
            if (prevStatus == "passed" || prevStatus == "cached" || prevStatus == "approved" ||
                prevStatus == "failed" || prevStatus == "blocked" || prevStatus == "needs_review" ||
                prevStatus == "waiting_approval" || prevStatus == "cancelled") {
                continue;
            }

            const Object node = findNode(workflow, nodeId);
            bool depBlockedByFailure = false;
            bool depWaiting = false;
            QStringList blockingDeps;
            QMap<QString, QString> upstreamDigests;
            for (const auto &depVal : node["depends_on"].toArray()) {
                const QString depId = depVal.toString();
                const QString depStatus = nodeStates[depId].toObject()["status"].toString("pending");
                if (depStatus == "failed" || depStatus == "blocked" || depStatus == "needs_review" ||
                    depStatus == "cancelled") {
                    depBlockedByFailure = true;
                    blockingDeps.append(depId);
                } else if (depStatus != "passed" && depStatus != "cached" && depStatus != "approved") {
                    depWaiting = true;
                    blockingDeps.append(depId);
                } else {
                    upstreamDigests.insert(depId, nodeDigests.value(depId));
                }
            }
            if (depBlockedByFailure) {
                state["status"] = "blocked";
                state["error"] = "前置节点未通过：" + blockingDeps.join(", ");
                nodeStates[nodeId] = state;
                stateChanged = true;
                continue;
            }
            if (depWaiting) {
                continue;
            }

            const QString type = node["type"].toString();
            if (type == "human_gate") {
                state["status"] = "waiting_approval";
                state["message"] = node["prompt"].toString("等待人工审核确认后继续后续节点");
                state["updated_at"] = nowSeconds();
                nodeStates[nodeId] = state;
                stateChanged = true;
                continue;
            }

            const Object resolvedInput = resolveValue(node["params"].toObject(), inputs, nodeOutputs).toObject();
            const QString outputCategory = outputCategoryForNode(node);
            const QString preferredProvider = node["provider_id"].toString();
            const QString nodeDeployment = node["deployment"].toString(preferredDeployment);
            QStringList requiredTags;
            for (const auto &t : node["tags"].toArray()) requiredTags.append(t.toString());

            QList<LocalProviders::Provider> chain;
            if (!outputCategory.isEmpty()) {
                chain = LocalProviders::routeChain(store, outputCategory, preferredProvider, requiredTags, nodeDeployment);
            }
            if (chain.isEmpty()) {
                LocalProviders::Provider dummy;
                dummy.id = preferredProvider.isEmpty() ? QStringLiteral("builtin-local") : preferredProvider;
                dummy.name = "内置执行器";
                dummy.deployment = nodeDeployment.isEmpty() ? QStringLiteral("local") : nodeDeployment;
                dummy.model = node["model"].toString("default");
                chain.append(dummy);
            }

            // Budget Guardrail check before executing paid online nodes
            bool budgetDowngraded = false;
            QString budgetNote;
            if (chain.first().deployment == "online" && !outputCategory.isEmpty()) {
                const double estCost = chain.first().priceMicros > 0 ? (double(chain.first().priceMicros) / 1000000.0) : 0.05;
                const auto guard = UsageAnalytics::checkBudgetGuardrail(store, projectId, estCost);
                if (!guard["allowed"].toBool(true)) {
                    const QString action = guard["action"].toString("downgrade_to_local");
                    budgetNote = guard["reason"].toString();
                    if (action == "pause_for_approval") {
                        state["status"] = "waiting_approval";
                        state["message"] = budgetNote + "（已暂停，批准后继续或改用本机免费算力）";
                        state["budget_note"] = budgetNote;
                        state["updated_at"] = nowSeconds();
                        nodeStates[nodeId] = state;
                        stateChanged = true;
                        continue;
                    }
                    // Strictly filter to non-online (local / remote_server) free engines on budget downgrade
                    QList<LocalProviders::Provider> freeChain;
                    for (const auto &cand : LocalProviders::routeChain(store, outputCategory, {}, requiredTags, "local")) {
                        if (cand.deployment != "online") freeChain.append(cand);
                    }
                    if (freeChain.isEmpty()) {
                        for (const auto &cand :
                             LocalProviders::routeChain(store, outputCategory, {}, requiredTags, "remote_server")) {
                            if (cand.deployment != "online") freeChain.append(cand);
                        }
                    }
                    if (!freeChain.isEmpty()) {
                        chain = freeChain;
                    } else {
                        LocalProviders::Provider localFallback;
                        localFallback.id = QStringLiteral("budget-local-fallback");
                        localFallback.name = "预算保护本机降级引擎";
                        localFallback.deployment = QStringLiteral("local");
                        localFallback.model = chain.first().model;
                        chain = {localFallback};
                    }
                    budgetDowngraded = true;
                }
            }

            const QString primaryFingerprint =
                chain.first().id + ":" + chain.first().model + ":" + chain.first().deployment;
            const QString nodeDigest =
                computeNodeDigest(node, resolvedInput, primaryFingerprint, upstreamDigests, qualityTier);
            const bool allowCache = node["cache"].toBool(true) && !bypassCacheNodes.contains(nodeId);

            if (allowCache) {
                const auto cached = store.setting(cachePrefix + nodeDigest);
                if (cacheEntryStillValid(cached)) {
                    state["status"] = "cached";
                    state["digest"] = nodeDigest;
                    state["cache_hit"] = true;
                    state["provider_id"] = cached["provider_id"];
                    state["deployment"] = cached["deployment"];
                    state["qc_score"] = cached["qc_score"].toDouble(1.0);
                    state["qc_breakdown"] = cached["qc_breakdown"];
                    state["quality_tier"] = qualityTier;
                    state["escalated"] = false;
                    state["budget_downgraded"] = budgetDowngraded;
                    state["estimated_cost_cny"] = 0.0;
                    state["media_path"] = cached["output"].toObject()["file_path"].toString();
                    state["execution_mode"] = cached["output"].toObject()["execution_mode"].toString("cached");
                    state["latency_ms"] = 0.0;
                    state["attempts"] = 0;
                    state["error"] = QString();
                    state["updated_at"] = nowSeconds();
                    nodeStates[nodeId] = state;
                    nodeOutputs[nodeId] = cached["output"].toObject();
                    nodeDigests.insert(nodeId, nodeDigest);
                    stateChanged = true;
                    continue;
                }
            }

            Object qcSpec = node["qc"].toObject();
            if (qualityTier == "draft" && qcSpec.contains("min_score")) {
                qcSpec["min_score"] = qMax(0.55, qcSpec["min_score"].toDouble(0.75) * 0.85);
            }
            waveTasks.append(WaveNodeTask{nodeId, node, state, resolvedInput, nodeDigest, chain, qcSpec,
                                          budgetDowngraded, budgetNote});
        }

        if (waveTasks.isEmpty()) {
            if (!stateChanged) break;
            continue;
        }

        maxParallelWave = qMax(maxParallelWave, int(waveTasks.size()));
        if (onWave) {
            // Mark wave nodes as running for live UI pulse before execution starts
            for (const auto &t : waveTasks) {
                auto st = nodeStates[t.nodeId].toObject();
                st["status"] = "running";
                nodeStates[t.nodeId] = st;
            }
            run["node_states"] = nodeStates;
            run["node_outputs"] = nodeOutputs;
            run["status"] = "running";
            onWave(run);
        }

        // Execute independent wave nodes truly in parallel when custom thread-safe executor is provided
        // (or safely sequential on main thread when defaultNodeExecutor accesses QSqlDatabase Store).
        QList<WaveNodeOutcome> outcomes;
        if (waveTasks.size() >= 2 && executor) {
            std::vector<std::future<WaveNodeOutcome>> futures;
            futures.reserve(size_t(waveTasks.size()));
            for (const auto &task : waveTasks) {
                futures.push_back(std::async(std::launch::async, [&, task]() {
                    return runPreparedNode(nullptr, projectId, qualityTier, task, executor, qcEval, cancel);
                }));
            }
            for (auto &f : futures) outcomes.append(f.get());
        } else {
            for (const auto &task : waveTasks) {
                outcomes.append(runPreparedNode(&store, projectId, qualityTier, task, executor, qcEval, cancel));
            }
        }

        // Deterministically commit wave outcomes & telemetry back to SQLite Store on main thread
        for (const auto &out : outcomes) {
            ++executedCount;
            for (const auto &ev : out.telemetryEvents) {
                LocalProviders::recordTelemetry(store, ev["provider_id"].toString(), ev["ok"].toBool(),
                                                ev["latency_ms"].toDouble(), ev["error"].toString());
            }
            nodeStates[out.nodeId] = out.state;
            if (out.succeeded) {
                nodeOutputs[out.nodeId] = out.output;
                nodeDigests.insert(out.nodeId, out.nodeDigest);
                if (out.allowCacheWrite) {
                    store.setSetting(cachePrefix + out.nodeDigest,
                                     Object{{"digest", out.nodeDigest},
                                            {"provider_id", out.chosenProviderId},
                                            {"deployment", out.chosenDeployment},
                                            {"quality_tier", qualityTier},
                                            {"qc_score", out.lastScore},
                                            {"qc_breakdown", out.lastBreakdown},
                                            {"output", out.output},
                                            {"cached_at", nowSeconds()}});
                }
            }
        }

        if (onWave) {
            run["node_states"] = nodeStates;
            run["node_outputs"] = nodeOutputs;
            onWave(run);
        }
    }

    int cacheHits = 0;
    int waitingCount = 0;
    int failedCount = 0;
    int passedCount = 0;
    for (const auto &nid : order) {
        const QString st = nodeStates[nid].toObject()["status"].toString("pending");
        if (st == "cached") {
            ++cacheHits;
            ++passedCount;
        } else if (st == "passed" || st == "approved") {
            ++passedCount;
        } else if (st == "waiting_approval" || st == "pending") {
            ++waitingCount;
        } else if (st == "failed" || st == "blocked" || st == "needs_review" || st == "cancelled") {
            ++failedCount;
        }
    }

    run["node_states"] = nodeStates;
    run["node_outputs"] = nodeOutputs;
    run["updated_at"] = nowSeconds();
    run["metrics"] = Object{{"total_nodes", int(order.size())},
                            {"passed_nodes", passedCount},
                            {"cache_hits", cacheHits},
                            {"executed_nodes", executedCount},
                            {"waiting_nodes", waitingCount},
                            {"failed_nodes", failedCount},
                            {"max_parallel_wave", maxParallelWave}};
    if (cancelled) run["status"] = "cancelled";
    else if (failedCount > 0 && waitingCount == 0) run["status"] = "partial_failed";
    else if (waitingCount > 0) run["status"] = "waiting_approval";
    else run["status"] = "succeeded";

    saveRun(store, run);
    if (run["status"].toString() == "succeeded") {
        try {
            MemoryBank::captureFromRun(store, run);
        } catch (...) {
        }
    }
    return run;
}

} // namespace

QStringList validateAndOrder(const Object &workflow) {
    need(workflow["schema"].toString() == "fbwx-workflow/1", "工作流 schema 必须为 fbwx-workflow/1");
    const auto nodes = workflow["nodes"].toArray();
    need(!nodes.isEmpty(), "工作流至少需要一个节点");

    QMap<QString, int> inDegree;
    QMap<QString, QStringList> adj;
    QStringList insertionOrder;

    for (const auto &entry : nodes) {
        const auto n = entry.toObject();
        const QString id = n["id"].toString().trimmed();
        need(!id.isEmpty() && !inDegree.contains(id), "节点 ID 为空或重复：" + id);
        need(!n["type"].toString().trimmed().isEmpty(), "节点缺少 type：" + id);
        inDegree.insert(id, 0);
        insertionOrder.append(id);
    }

    for (const auto &entry : nodes) {
        const auto n = entry.toObject();
        const QString id = n["id"].toString().trimmed();
        for (const auto &depVal : n["depends_on"].toArray()) {
            const QString dep = depVal.toString().trimmed();
            need(inDegree.contains(dep), "节点依赖不存在：" + id + " -> " + dep);
            need(dep != id, "节点不能依赖自身：" + id);
            adj[dep].append(id);
            inDegree[id] += 1;
        }
    }

    QQueue<QString> ready;
    for (const auto &id : insertionOrder) {
        if (inDegree[id] == 0) ready.enqueue(id);
    }

    QStringList order;
    while (!ready.isEmpty()) {
        const QString cur = ready.dequeue();
        order.append(cur);
        for (const auto &next : adj.value(cur)) {
            inDegree[next] -= 1;
            if (inDegree[next] == 0) ready.enqueue(next);
        }
    }

    need(order.size() == insertionOrder.size(), "工作流存在循环依赖，无法调度");
    return order;
}

QString computeNodeDigest(const Object &node, const Object &resolvedInput, const QString &providerFingerprint,
                          const QMap<QString, QString> &upstreamDigests, const QString &qualityTier) {
    Object upstreamObj;
    for (auto it = upstreamDigests.begin(); it != upstreamDigests.end(); ++it) upstreamObj[it.key()] = it.value();
    const Object basis{{"schema", "fbwx-node-cache/1"},
                       {"id", node["id"]},
                       {"type", node["type"]},
                       {"input", resolvedInput},
                       {"provider", providerFingerprint},
                       {"quality_tier", qualityTier},
                       {"seed", node["seed"]},
                       {"qc", node["qc"]},
                       {"upstream", upstreamObj}};
    return digest(basis);
}

QcVerdict evaluateQc(const Object &node, const Object &output, const Object &qcSpec) {
    QcVerdict v;
    if (qcSpec.isEmpty()) return v;
    const auto dual = ProductionQuality::evaluateDualLayerQc(node, output, qcSpec);
    v.passed = dual.passed;
    v.hardPassed = dual.hardPassed;
    v.semanticPassed = dual.semanticPassed;
    v.score = dual.score;
    v.hardScore = dual.hardScore;
    v.semanticScore = dual.semanticScore;
    v.issues = dual.hardIssues + dual.semanticIssues;
    v.repairPromptHint = dual.repairPromptHint;
    v.critique = dual.critique.isEmpty() ? QString() : QString("[%1] %2").arg(node["title"].toString(), dual.critique);
    v.breakdown = dual.toJson();
    return v;
}

Array builtinTemplates() {
    auto filmPipeline = Object{
        {"schema", "fbwx-workflow/1"},
        {"id", "sop-film-full-pipeline"},
        {"pack", "director"},
        {"name", "影视 / 短剧全链路一键出片流水线"},
        {"description", "剧本拆解 → 角色/场景一致性资产 → 分镜批量首帧 → 自动质检门禁 → 导演确认点 → 批量视频与配音 → 成片交付。支持缓存复用与主备算力自动升级。"},
        {"nodes", Array{
            Object{{"id", "script_breakdown"}, {"title", "1. 剧本与分镜结构化拆解"}, {"type", "llm_step"},
                   {"params", Object{{"prompt", "拆解剧本并输出角色、场景与分镜清单：{{inputs.brief}}"}}},
                   {"qc", Object{{"require_non_empty", true}, {"min_score", 0.75}, {"max_attempts", 3}}}},
            Object{{"id", "hero_assets"}, {"title", "2. 角色与场景一致锚点图"}, {"type", "image_batch"},
                   {"depends_on", Array{"script_breakdown"}},
                   {"params", Object{{"prompt", "生成高一致性角色与主场景锚点：{{nodes.script_breakdown.text}}"}, {"preset", "2k-16_9"}}},
                   {"qc", Object{{"min_width", 1024}, {"min_score", 0.8}, {"max_attempts", 3}, {"escalate_on_fail", true}}}},
            Object{{"id", "director_gate"}, {"title", "3. 导演定妆审核门禁"}, {"type", "human_gate"},
                   {"depends_on", Array{"hero_assets"}},
                   {"prompt", "请确认角色与场景锚点图一致性，批准后自动启动全片视频与配音批产。"}},
            Object{{"id", "video_batch"}, {"title", "4. 批量视频生成（混合算力）"}, {"type", "video_batch"},
                   {"depends_on", Array{"director_gate"}},
                   {"params", Object{{"prompt", "按分镜与锚点图生成镜头视频：{{inputs.brief}}"}}},
                   {"qc", Object{{"min_duration", 3.0}, {"min_score", 0.75}, {"max_attempts", 3}}}},
            Object{{"id", "audio_mix"}, {"title", "5. 配音 / 音效 / BGM 合成"}, {"type", "audio_step"},
                   {"depends_on", Array{"director_gate"}},
                   {"params", Object{{"prompt", "为分镜生成旁白与氛围音轨：{{inputs.brief}}"}}}},
            Object{{"id", "final_cut"}, {"title", "6. EditPlan 音画校验与一键成片"}, {"type", "edit_assemble"},
                   {"depends_on", Array{"video_batch", "audio_mix"}},
                   {"params", Object{{"video", "{{nodes.video_batch.text}}"}, {"audio", "{{nodes.audio_mix.text}}"}}}},
            Object{{"id", "deliver"}, {"title", "7. 成品校验与交付打包"}, {"type", "deliver_pack"},
                   {"depends_on", Array{"final_cut"}},
                   {"params", Object{{"cut", "{{nodes.final_cut.summary}}"}}}}}}};

    auto designFactory = Object{
        {"schema", "fbwx-workflow/1"},
        {"id", "sop-design-batch-factory"},
        {"pack", "design"},
        {"name", "商业视觉 / 电商主图批量工厂"},
        {"description", "品牌调性提炼 → 多画幅并行出图（本机 ComfyUI / 在线 H3 自动选路）→ 分辨率质检门禁 → 一键交付。"},
        {"nodes", Array{
            Object{{"id", "style_dna"}, {"title", "1. 提炼视觉 DNA 与拍摄脚本"}, {"type", "llm_step"},
                   {"params", Object{{"prompt", "提炼商业主图布光与构图规范：{{inputs.brief}}"}}},
                   {"qc", Object{{"require_non_empty", true}, {"max_attempts", 2}}}},
            Object{{"id", "kv_landscape"}, {"title", "2A. 横版 16:9 官网主视觉"}, {"type", "image_batch"},
                   {"depends_on", Array{"style_dna"}},
                   {"params", Object{{"prompt", "16:9 主视觉：{{nodes.style_dna.text}}"}, {"preset", "2k-16_9"}}},
                   {"qc", Object{{"min_width", 1280}, {"max_attempts", 3}}}},
            Object{{"id", "kv_portrait"}, {"title", "2B. 竖版 9:16 社媒海报"}, {"type", "image_batch"},
                   {"depends_on", Array{"style_dna"}},
                   {"params", Object{{"prompt", "9:16 竖版海报：{{nodes.style_dna.text}}"}, {"preset", "2k-9_16"}}},
                   {"qc", Object{{"min_height", 1280}, {"max_attempts", 3}}}},
            Object{{"id", "deliver"}, {"title", "3. 套图校验与打包交付"}, {"type", "deliver_pack"},
                   {"depends_on", Array{"kv_landscape", "kv_portrait"}},
                   {"params", Object{{"landscape", "{{nodes.kv_landscape.text}}"}, {"portrait", "{{nodes.kv_portrait.text}}"}}}}}}};

    auto charConsistency = Object{
        {"schema", "fbwx-workflow/1"},
        {"id", "sop-character-consistency"},
        {"pack", "director"},
        {"name", "角色四视图与跨镜一致性锁定套件"},
        {"description", "结构化角色设定 → 主定妆照 → 四视图延展与服装锁定 → 一致性入库。"},
        {"nodes", Array{
            Object{{"id", "char_sheet"}, {"title", "1. 角色外貌与服装约束表"}, {"type", "llm_step"},
                   {"params", Object{{"prompt", "输出不可漂移的角色特征锚点：{{inputs.brief}}"}}}},
            Object{{"id", "anchor_portrait"}, {"title", "2. 生成主定妆照"}, {"type", "image_batch"},
                   {"depends_on", Array{"char_sheet"}},
                   {"params", Object{{"prompt", "高写实定妆照：{{nodes.char_sheet.text}}"}, {"preset", "2k-1_1"}}},
                   {"qc", Object{{"min_width", 1024}, {"max_attempts", 3}}}},
            Object{{"id", "four_view"}, {"title", "3. 延展正面/侧面/背面四视图"}, {"type", "image_batch"},
                   {"depends_on", Array{"anchor_portrait"}},
                   {"params", Object{{"prompt", "四视图设定图：{{nodes.char_sheet.text}}"}, {"preset", "2k-16_9"}}}},
            Object{{"id", "deliver"}, {"title", "4. 锁定资产指纹入库"}, {"type", "deliver_pack"},
                   {"depends_on", Array{"anchor_portrait", "four_view"}},
                   {"params", Object{{"anchor", "{{nodes.anchor_portrait.text}}"}, {"views", "{{nodes.four_view.text}}"}}}}}}};

    auto researchBrief = Object{
        {"schema", "fbwx-workflow/1"},
        {"id", "sop-research-multimodal"},
        {"pack", "research-office"},
        {"name", "通用行业调研与多模态汇报工作流"},
        {"description", "演示 FBW-X OS 跨行业能力：大纲拆解 → 深度研报撰写 → 配图与信息图生成 → 交付成稿。"},
        {"nodes", Array{
            Object{{"id", "outline"}, {"title", "1. 研究框架与关键假设"}, {"type", "llm_step"},
                   {"params", Object{{"prompt", "构建行业调研大纲与数据核查点：{{inputs.brief}}"}}}},
            Object{{"id", "report_body"}, {"title", "2. 深度分析正文撰写"}, {"type", "llm_step"},
                   {"depends_on", Array{"outline"}},
                   {"params", Object{{"prompt", "基于框架撰写可执行结论报告：{{nodes.outline.text}}"}}}},
            Object{{"id", "infographic"}, {"title", "3. 配套封面与架构图生成"}, {"type", "image_batch"},
                   {"depends_on", Array{"outline"}},
                   {"params", Object{{"prompt", "现代极简信息图封面：{{nodes.outline.text}}"}, {"preset", "2k-16_9"}}}},
            Object{{"id", "deliver"}, {"title", "4. 组装汇报交付包"}, {"type", "deliver_pack"},
                   {"depends_on", Array{"report_body", "infographic"}},
                   {"params", Object{{"report", "{{nodes.report_body.text}}"}, {"visual", "{{nodes.infographic.text}}"}}}}}}};

    auto mcpAutomation = Object{
        {"schema", "fbwx-workflow/1"},
        {"id", "sop-mcp-agent-automation"},
        {"pack", "research-office"},
        {"name", "MCP 工具总线 · 通用跨系统自动化流水线"},
        {"description", "演示 FBW-X OS 通用底座：大语言模型拆解指令 → 并行调用原生 MCP 工具节点 → 结果聚合与标准化交付。"},
        {"nodes", Array{
            Object{{"id", "plan"}, {"title", "1. 任务指令结构化拆解"}, {"type", "llm_step"},
                   {"params", Object{{"prompt", "拆解自动化任务并生成工具参数：{{inputs.brief}}"}}}},
            Object{{"id", "mcp_fetch"}, {"title", "2A. MCP 外部工具数据采集"}, {"type", "mcp_tool"},
                   {"depends_on", Array{"plan"}},
                   {"params", Object{{"server_id", "local-mcp"}, {"tool", "fetch_context"}, {"brief", "{{inputs.brief}}"}}}},
            Object{{"id", "visual_card"}, {"title", "2B. 配套汇报视觉卡片"}, {"type", "image_batch"},
                   {"depends_on", Array{"plan"}},
                   {"params", Object{{"prompt", "现代暗调汇报封面：{{nodes.plan.text}}"}, {"preset", "1k-16_9"}}}},
            Object{{"id", "deliver"}, {"title", "3. 自动汇总结论与交付包"}, {"type", "deliver_pack"},
                   {"depends_on", Array{"mcp_fetch", "visual_card"}},
                   {"params", Object{{"mcp", "{{nodes.mcp_fetch.text}}"}, {"visual", "{{nodes.visual_card.text}}"}}}}}}};

    return {filmPipeline, designFactory, charConsistency, researchBrief, mcpAutomation};
}

Array listTemplates(const Store &store) {
    Array result = builtinTemplates();
    QSet<QString> ids;
    for (const auto &entry : result) ids.insert(entry.toObject()["id"].toString());
    for (const auto &entry : store.setting(templatesSetting)["templates"].toArray()) {
        const auto wf = entry.toObject();
        const QString id = wf["id"].toString();
        if (id.isEmpty()) continue;
        if (ids.contains(id)) {
            for (int i = 0; i < result.size(); ++i) {
                if (result[i].toObject()["id"].toString() == id) {
                    result[i] = wf;
                    break;
                }
            }
        } else {
            ids.insert(id);
            result.append(wf);
        }
    }
    return result;
}

void saveTemplate(Store &store, const Object &workflow) {
    validateAndOrder(workflow);
    need(!workflow["id"].toString().trimmed().isEmpty(), "工作流模板缺少 id");
    auto saved = store.setting(templatesSetting)["templates"].toArray();
    bool replaced = false;
    for (int i = 0; i < saved.size(); ++i) {
        if (saved[i].toObject()["id"] == workflow["id"]) {
            saved[i] = workflow;
            replaced = true;
            break;
        }
    }
    if (!replaced) saved.append(workflow);
    store.setSetting(templatesSetting, Object{{"templates", saved}});
}

Object loadTemplate(const Store &store, const QString &workflowId) {
    for (const auto &entry : listTemplates(store)) {
        const auto wf = entry.toObject();
        if (wf["id"].toString() == workflowId) return wf;
    }
    return {};
}

Object startRun(Store &store, const QString &projectId, const Object &workflow, const Object &inputs,
                const QString &preferredDeployment, const NodeExecutor &executor, const QcEvaluator &qcEval,
                const QString &qualityTier, const CancelFlag &cancel, const WaveProgressCallback &onWave) {
    validateAndOrder(workflow);
    const QString tier = (qualityTier == "draft") ? QStringLiteral("draft") : QStringLiteral("final");
    Object run{{"schema", "fbwx-workflow-run/1"},
               {"id", uid("wfr")},
               {"project_id", projectId},
               {"workflow_id", workflow["id"]},
               {"workflow_name", workflow["name"]},
               {"workflow", workflow},
               {"inputs", inputs},
               {"preferred_deployment", preferredDeployment},
               {"quality_tier", tier},
               {"status", "running"},
               {"started_at", nowSeconds()},
               {"updated_at", nowSeconds()},
               {"node_states", Object{}},
               {"node_outputs", Object{}}};
    saveRun(store, run);
    return executeRunLoop(store, run, {}, executor, qcEval, cancel, onWave);
}

Object resumeRun(Store &store, const QString &runId, const NodeExecutor &executor, const QcEvaluator &qcEval,
                 const CancelFlag &cancel, const WaveProgressCallback &onWave) {
    auto run = loadRun(store, runId);
    need(!run.isEmpty(), "未找到工作流运行记录：" + runId);
    return executeRunLoop(store, run, {}, executor, qcEval, cancel, onWave);
}

Object approveGate(Store &store, const QString &runId, const QString &nodeId, const QString &note,
                   const NodeExecutor &executor, const QcEvaluator &qcEval, const CancelFlag &cancel,
                   const WaveProgressCallback &onWave) {
    auto run = loadRun(store, runId);
    need(!run.isEmpty(), "未找到工作流运行记录：" + runId);
    auto states = run["node_states"].toObject();
    auto state = states[nodeId].toObject();
    need(state["status"].toString() == "waiting_approval", "节点当前不在等待审批状态：" + nodeId);
    state["status"] = "approved";
    state["approval_note"] = note;
    state["approved_at"] = nowSeconds();
    states[nodeId] = state;
    run["node_states"] = states;
    auto outputs = run["node_outputs"].toObject();
    outputs[nodeId] = Object{{"approved", true}, {"note", note}};
    run["node_outputs"] = outputs;
    saveRun(store, run);
    return executeRunLoop(store, run, {}, executor, qcEval, cancel, onWave);
}

Object rerunNode(Store &store, const QString &runId, const QString &nodeId, bool bypassCache,
                 const NodeExecutor &executor, const QcEvaluator &qcEval, const CancelFlag &cancel,
                 const WaveProgressCallback &onWave) {
    auto run = loadRun(store, runId);
    need(!run.isEmpty(), "未找到工作流运行记录：" + runId);
    const auto workflow = run["workflow"].toObject();
    need(!findNode(workflow, nodeId).isEmpty(), "工作流中不存在节点：" + nodeId);

    const QSet<QString> dirty = collectDownstream(workflow, nodeId);
    auto states = run["node_states"].toObject();
    auto outputs = run["node_outputs"].toObject();
    for (const auto &id : dirty) {
        states.remove(id);
        outputs.remove(id);
    }
    run["node_states"] = states;
    run["node_outputs"] = outputs;
    saveRun(store, run);
    return executeRunLoop(store, run, bypassCache ? QSet<QString>{nodeId} : QSet<QString>{}, executor, qcEval, cancel,
                          onWave);
}

Object compileNaturalLanguageWorkflow(Store &store, const QString &instruction, const Object &baseWorkflow) {
    const QString text = instruction.trimmed();
    need(!text.isEmpty(), "请输入自然语言工作流描述");

    // 1. Try live LLM Text-to-DAG compilation when a chat provider is configured & online
    if (!Access::offlineTest()) {
        const auto chatChain = LocalProviders::routeChain(store, "chat");
        if (!chatChain.isEmpty() && canInvokeLiveProvider(store, chatChain.first())) {
            const QString sysPrompt =
                "将用户需求编译为合法的 FBW-X DAG JSON，仅返回 JSON 对象，必须包含 schema=\"fbwx-workflow/1\", id, name, pack, description, nodes:[{id,title,type,depends_on?,deployment?,params?,qc?}]。"
                "合法 type 仅限: llm_step, image_batch, video_batch, audio_step, human_gate, mcp_tool, edit_assemble, deliver_pack。\n用户需求：" +
                text;
            try {
                const QString reply = invokeLiveChat(store, chatChain.first(), sysPrompt);
                const int sIdx = reply.indexOf('{');
                const int eIdx = reply.lastIndexOf('}');
                if (sIdx >= 0 && eIdx > sIdx) {
                    const auto candidate = QJsonDocument::fromJson(reply.mid(sIdx, eIdx - sIdx + 1).toUtf8()).object();
                    validateAndOrder(candidate);
                    return candidate;
                }
            } catch (...) {
            }
        }
    }

    // 2. Deterministic high-speed natural language intent -> DAG compiler (works 100% offline & in <2ms)
    const QString lower = text.toLower();
    const bool wantAb = lower.contains("ab") || text.contains("双模型") || text.contains("对比") || text.contains("两版") ||
                        text.contains("多版") || text.contains("并行");
    const bool wantLocalDraft = text.contains("本机") || text.contains("本地") || text.contains("免费") || text.contains("草图");
    const bool wantGate = text.contains("审核") || text.contains("门禁") || text.contains("人工") || text.contains("挑") ||
                          text.contains("定妆") || text.contains("锁版");
    const bool wantDesign = text.contains("电商") || text.contains("主图") || text.contains("海报") ||
                            text.contains("9:16") || text.contains("横版") || text.contains("竖版");
    const bool wantVideo = text.contains("视频") || text.contains("短片") || text.contains("预告") || text.contains("成片") ||
                           text.contains("镜头") || text.contains("剪辑");
    const bool wantAudio = text.contains("配音") || text.contains("音效") || text.contains("字幕") || text.contains("混音") || wantVideo;
    const bool wantMcp = lower.contains("mcp") || text.contains("工具") || text.contains("采集") || text.contains("研报");

    double minQc = 0.80;
    const QRegularExpression qcRe(R"((0\.\d{1,2}))");
    const auto qcMatch = qcRe.match(text);
    if (qcMatch.hasMatch()) minQc = qBound(0.55, qcMatch.captured(1).toDouble(), 0.98);

    Array nodes;
    const QString pack = wantDesign ? QStringLiteral("design")
                                    : (wantMcp && !wantVideo ? QStringLiteral("research-office") : QStringLiteral("director"));
    nodes.append(Object{{"id", "brief_plan"},
                        {"title", "1. 指令拆解与结构化规划"},
                        {"type", "llm_step"},
                        {"params", Object{{"prompt", "按需求结构化拆解执行方案：{{inputs.brief}} | 规则：" + text}}},
                        {"qc", Object{{"require_non_empty", true}, {"min_score", 0.75}, {"max_attempts", 2}}}});
    QStringList frontier{"brief_plan"};

    if (wantMcp) {
        nodes.append(Object{{"id", "mcp_enrich"},
                            {"title", "2. MCP 外部工具数据采集"},
                            {"type", "mcp_tool"},
                            {"depends_on", QJsonArray::fromStringList(frontier)},
                            {"params", Object{{"server_id", "local-mcp"}, {"tool", "fetch_context"}, {"brief", "{{inputs.brief}}"}}}});
        frontier = {"mcp_enrich"};
    }

    if (wantDesign && !wantVideo) {
        Object nA{{"id", "kv_landscape"},
                  {"title", "2A. 16:9 横版主视觉"},
                  {"type", "image_batch"},
                  {"depends_on", QJsonArray::fromStringList(frontier)},
                  {"params", Object{{"prompt", "16:9 商业主图：{{nodes.brief_plan.text}}"}, {"preset", "2k-16_9"}}},
                  {"qc", Object{{"min_width", 1024}, {"min_score", minQc}, {"max_attempts", 3}}}};
        Object nB{{"id", "kv_portrait"},
                  {"title", "2B. 9:16 竖版社媒海报"},
                  {"type", "image_batch"},
                  {"depends_on", QJsonArray::fromStringList(frontier)},
                  {"params", Object{{"prompt", "9:16 竖版主图：{{nodes.brief_plan.text}}"}, {"preset", "2k-9_16"}}},
                  {"qc", Object{{"min_height", 1024}, {"min_score", minQc}, {"max_attempts", 3}}}};
        if (wantLocalDraft) {
            nA["deployment"] = "local";
            nB["deployment"] = "local";
        }
        nodes.append(nA);
        nodes.append(nB);
        frontier = {"kv_landscape", "kv_portrait"};
    } else if (wantAb) {
        Object vA{{"id", "variant_a"},
                  {"title", wantLocalDraft ? "2A. 本机免费草图方案 A" : "2A. 视觉方案 A（模型路由1）"},
                  {"type", "image_batch"},
                  {"depends_on", QJsonArray::fromStringList(frontier)},
                  {"params", Object{{"prompt", "视觉方案A：{{nodes.brief_plan.text}}"}, {"preset", "2k-16_9"}}},
                  {"qc", Object{{"min_width", 1024}, {"min_score", minQc}, {"max_attempts", 3}}}};
        Object vB{{"id", "variant_b"},
                  {"title", "2B. 视觉对比方案 B（模型路由2）"},
                  {"type", "image_batch"},
                  {"depends_on", QJsonArray::fromStringList(frontier)},
                  {"params", Object{{"prompt", "视觉方案B（构图对比）：{{nodes.brief_plan.text}}"}, {"preset", "2k-16_9"}}},
                  {"qc", Object{{"min_width", 1024}, {"min_score", minQc}, {"max_attempts", 3}}}};
        if (wantLocalDraft) vA["deployment"] = "local";
        nodes.append(vA);
        nodes.append(vB);
        frontier = {"variant_a", "variant_b"};
    } else {
        Object img{{"id", "hero_visual"},
                   {"title", wantLocalDraft ? "2. 本机低成本首帧锚点图" : "2. 角色与主场景一致性锚点图"},
                   {"type", "image_batch"},
                   {"depends_on", QJsonArray::fromStringList(frontier)},
                   {"params", Object{{"prompt", "高一致性锚点首帧：{{nodes.brief_plan.text}}"}, {"preset", "2k-16_9"}}},
                   {"qc", Object{{"min_width", 1024}, {"min_score", minQc}, {"max_attempts", 3}, {"escalate_on_fail", true}}}};
        if (wantLocalDraft) img["deployment"] = "local";
        nodes.append(img);
        frontier = {"hero_visual"};
    }

    if (wantGate || wantAb || wantVideo) {
        nodes.append(Object{{"id", "review_gate"},
                            {"title", "3. 导演挑选与锁版审核门禁"},
                            {"type", "human_gate"},
                            {"depends_on", QJsonArray::fromStringList(frontier)},
                            {"prompt", "请挑选满意版本并锁定锚点，批准后继续下游高阶渲染。"}});
        frontier = {"review_gate"};
    }

    if (wantVideo) {
        QStringList nextFrontier;
        Object vid{{"id", "video_render"},
                   {"title", "4A. 终稿视频批量渲染"},
                   {"type", "video_batch"},
                   {"depends_on", QJsonArray::fromStringList(frontier)},
                   {"params", Object{{"prompt", "按锁版锚点生成镜头视频：{{inputs.brief}}"}}},
                   {"qc", Object{{"min_duration", 3.0}, {"min_score", minQc}, {"max_attempts", 3}, {"escalate_on_fail", true}}}};
        nodes.append(vid);
        nextFrontier.append("video_render");

        if (wantAudio) {
            nodes.append(Object{{"id", "audio_srt"},
                                {"title", "4B. 配音 / SRT 字幕与闪避混音"},
                                {"type", "audio_step"},
                                {"depends_on", QJsonArray::fromStringList(frontier)},
                                {"params", Object{{"prompt", "对白配音与氛围音轨：{{inputs.brief}}"}}}});
            nextFrontier.append("audio_srt");
        }
        nodes.append(Object{{"id", "rough_cut"},
                            {"title", "5. FFmpeg 音画校验与可播放粗剪"},
                            {"type", "edit_assemble"},
                            {"depends_on", QJsonArray::fromStringList(nextFrontier)},
                            {"params", Object{{"video", "{{nodes.video_render.text}}"}}}});
        frontier = {"rough_cut"};
    }

    nodes.append(Object{{"id", "deliver_final"},
                        {"title", "成品校验与交付打包"},
                        {"type", "deliver_pack"},
                        {"depends_on", QJsonArray::fromStringList(frontier)},
                        {"params", Object{{"summary", "AI 自然语言编排流水线交付"}}}});

    Q_UNUSED(baseWorkflow);
    Object wf{{"schema", "fbwx-workflow/1"},
              {"id", uid("sop-ai")},
              {"pack", pack},
              {"name", "AI 编排 · " + text.left(20)},
              {"description", "由「对话即编排 Text-to-DAG」自动生成：" + text},
              {"nodes", nodes}};
    validateAndOrder(wf);
    return wf;
}

Object patchNodeByTimecode(Store &store, const QString &runId, double timecodeSec, const QString &feedbackNote,
                           const NodeExecutor &executor, const QcEvaluator &qcEval, const CancelFlag &cancel,
                           const WaveProgressCallback &onWave) {
    auto run = loadRun(store, runId);
    need(!run.isEmpty(), "未找到工作流运行记录：" + runId);

    // Find the assembly manifest containing timeline_lineage
    const auto outputs = run["node_outputs"].toObject();
    Object hit;
    for (auto it = outputs.begin(); it != outputs.end(); ++it) {
        const auto out = it.value().toObject();
        if (out.contains("timeline_lineage")) {
            hit = ProductionQuality::locateNodeByTimecode(out, timecodeSec);
            if (hit["found"].toBool()) break;
        }
    }
    need(hit["found"].toBool(), QString("在成片时间轴中未命中 %1s 对应的上游 DAG 节点").arg(timecodeSec, 0, 'f', 1));
    const QString targetNodeId = hit["node_id"].toString();

    // Inject reviewer feedback directly into the culprit node's prompt while preserving all upstream cache digests
    auto wf = run["workflow"].toObject();
    auto nodes = wf["nodes"].toArray();
    for (int i = 0; i < nodes.size(); ++i) {
        auto n = nodes[i].toObject();
        if (n["id"].toString() == targetNodeId) {
            auto params = n["params"].toObject();
            const QString orig = params["prompt"].toString();
            params["prompt"] = orig + QString("\n[审片返修@%1s]: %2").arg(timecodeSec, 0, 'f', 1).arg(feedbackNote.trimmed());
            n["params"] = params;
            nodes[i] = n;
            break;
        }
    }
    wf["nodes"] = nodes;
    run["workflow"] = wf;
    saveRun(store, run);
    return rerunNode(store, runId, targetNodeId, true, executor, qcEval, cancel, onWave);
}

Object loadRun(const Store &store, const QString &runId) {
    return store.setting(runPrefix + runId);
}

Array listRuns(const Store &store, const QString &projectId) {
    const auto all = store.settingsWithPrefix(runPrefix);
    QList<Object> items;
    for (auto it = all.begin(); it != all.end(); ++it) {
        const auto run = it.value();
        if (!projectId.isEmpty() && run["project_id"].toString() != projectId) continue;
        items.append(run);
    }
    std::sort(items.begin(), items.end(), [](const Object &a, const Object &b) {
        return a["updated_at"].toDouble() > b["updated_at"].toDouble();
    });
    Array out;
    for (const auto &item : items) out.append(item);
    return out;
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

    test("内置行业 SOP 工作流均通过 DAG 拓扑合法性校验且拒绝环路", [&] {
        const auto all = builtinTemplates();
        needLocal(all.size() >= 5, "内置 SOP 工作流数量不足");
        for (const auto &entry : all) {
            const auto order = validateAndOrder(entry.toObject());
            needLocal(order.size() >= 4, "内置工作流节点过少");
        }
        bool rejected = false;
        try {
            validateAndOrder(Object{
                {"schema", "fbwx-workflow/1"},
                {"id", "bad-cycle"},
                {"nodes", Array{
                    Object{{"id", "a"}, {"type", "llm_step"}, {"depends_on", Array{"b"}}},
                    Object{{"id", "b"}, {"type", "llm_step"}, {"depends_on", Array{"a"}}}}}});
        } catch (const Failure &) {
            rejected = true;
        }
        needLocal(rejected, "循环依赖 DAG 未被拒绝");
    });

    test("内容寻址增量缓存命中：重跑同图0次重复执行，改下游不重算上游", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        Object wf{
            {"schema", "fbwx-workflow/1"},
            {"id", "cache-dag"},
            {"name", "增量缓存测试"},
            {"nodes", Array{
                Object{{"id", "plan"}, {"title", "规划"}, {"type", "llm_step"},
                       {"params", Object{{"prompt", "主题 {{inputs.topic}}"}}}},
                Object{{"id", "shot_a"}, {"title", "镜头A"}, {"type", "image_batch"},
                       {"depends_on", Array{"plan"}}, {"params", Object{{"prompt", "{{nodes.plan.text}}-A"}}}},
                Object{{"id", "shot_b"}, {"title", "镜头B"}, {"type", "image_batch"},
                       {"depends_on", Array{"plan"}}, {"params", Object{{"prompt", "{{nodes.plan.text}}-B"}}}}}}};

        QMutex callMu;
        int calls = 0;
        QMap<QString, int> callsByNode;
        NodeExecutor exec = [&](const Object &node, const Object &in, const LocalProviders::Provider &, const QString &,
                                int) -> NodeExecution {
            QMutexLocker lk(&callMu);
            ++calls;
            callsByNode[node["id"].toString()] += 1;
            return {true, Object{{"text", "ok:" + in["prompt"].toString()}}, {}, 10.0, "builtin", "local"};
        };

        const auto run1 = startRun(store, "proj-1", wf, Object{{"topic", "雨夜"}}, {}, exec);
        needLocal(run1["status"].toString() == "succeeded" && calls == 3, "首次执行次数错误");

        const auto run2 = startRun(store, "proj-1", wf, Object{{"topic", "雨夜"}}, {}, exec);
        needLocal(run2["status"].toString() == "succeeded" && calls == 3, "同输入二次执行未命中内容寻址缓存");
        needLocal(run2["metrics"].toObject()["cache_hits"].toInt() == 3, "缓存命中计数错误");

        // Rerun only shot_a bypassing cache -> plan and shot_b MUST stay untouched!
        const auto run3 = rerunNode(store, run1["id"].toString(), "shot_a", true, exec);
        needLocal(run3["status"].toString() == "succeeded", "单点重跑未成功");
        needLocal(callsByNode["plan"] == 1 && callsByNode["shot_b"] == 1 && callsByNode["shot_a"] == 2,
                  "单点重跑错误重算了未受影响的节点");
    });

    test("质检门禁失败自动注入反馈并升级至高阶线路实现闭环自愈", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        LocalProviders::Provider localFast;
        localFast.id = "local-draft";
        localFast.name = "本机快速草图";
        localFast.protocol = "comfyui";
        localFast.baseUrl = "http://127.0.0.1:8188";
        localFast.model = "draft-v1";
        localFast.output = "image";
        localFast.deployment = "local";
        localFast.priority = 90;
        localFast.fallbackId = "online-hq";
        localFast.modes = {"text"};

        LocalProviders::Provider onlineHq;
        onlineHq.id = "online-hq";
        onlineHq.name = "云端旗舰画质";
        onlineHq.protocol = "json-media";
        onlineHq.baseUrl = "https://hq.example";
        onlineHq.model = "h3-pro";
        onlineHq.output = "image";
        onlineHq.deployment = "online";
        onlineHq.priority = 80;
        onlineHq.modes = {"text"};

        needLocal(LocalProviders::save(store, Array{localFast.toJson(), onlineHq.toJson()}), "保存双线路失败");
        needLocal(LocalProviders::setKey(store, "online-hq", "hq-secret"), "写入在线密钥失败");

        Object wf{
            {"schema", "fbwx-workflow/1"},
            {"id", "qc-heal"},
            {"name", "质检自愈测试"},
            {"nodes", Array{
                Object{{"id", "render"}, {"title", "主视觉生成"}, {"type", "image_batch"},
                       {"provider_id", "local-draft"},
                       {"params", Object{{"prompt", "极简海报"}}},
                       {"qc", Object{{"min_width", 1920}, {"min_score", 0.8}, {"max_attempts", 2},
                                     {"escalate_on_fail", true}}}}}}};

        QStringList triedProviders;
        QString secondFeedback;
        NodeExecutor exec = [&](const Object &, const Object &, const LocalProviders::Provider &p,
                                const QString &feedback, int attempt) -> NodeExecution {
            triedProviders.append(p.id);
            if (attempt == 1) {
                return {true, Object{{"width", 512}, {"height", 512}, {"text", "lowres"}}, {}, 20.0, p.id, p.deployment};
            }
            secondFeedback = feedback;
            return {true, Object{{"width", 1920}, {"height", 1080}, {"text", "hd"}}, {}, 80.0, p.id, p.deployment};
        };

        const auto run = startRun(store, "proj-qc", wf, {}, {}, exec);
        needLocal(run["status"].toString() == "succeeded", "质检升级自愈后仍未通过");
        needLocal(triedProviders == QStringList({"local-draft", "online-hq"}), "质检失败未升级到备用旗舰线路");
        needLocal(secondFeedback.contains("宽度不足"), "未把质检诊断反馈注入重试上下文");
        needLocal(LocalProviders::telemetry(store, "local-draft")["failure_count"].toInt() == 1,
                  "质检失败未计入线路遥测");
        needLocal(LocalProviders::telemetry(store, "online-hq")["success_count"].toInt() == 1,
                  "升级成功未计入线路遥测");
    });

    test("人工审批门禁暂停与批准续跑，且独立分支故障相互隔离", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        Object wf{
            {"schema", "fbwx-workflow/1"},
            {"id", "gate-and-isolation"},
            {"name", "审批与故障隔离测试"},
            {"nodes", Array{
                Object{{"id", "prep"}, {"title", "准备"}, {"type", "llm_step"}, {"params", Object{{"prompt", "go"}}}},
                Object{{"id", "gate"}, {"title", "导演审核"}, {"type", "human_gate"}, {"depends_on", Array{"prep"}}},
                Object{{"id", "branch_ok"}, {"title", "分支A"}, {"type", "llm_step"},
                       {"depends_on", Array{"gate"}}, {"params", Object{{"prompt", "ok"}}}},
                Object{{"id", "branch_fail"}, {"title", "分支B"}, {"type", "llm_step"},
                       {"depends_on", Array{"gate"}}, {"params", Object{{"prompt", "fail"}}},
                       {"qc", Object{{"max_attempts", 1}, {"review_on_exhausted", true}}}}}}};

        NodeExecutor exec = [](const Object &node, const Object &, const LocalProviders::Provider &, const QString &,
                               int) -> NodeExecution {
            if (node["id"].toString() == "branch_fail") return {false, {}, "模拟单分支超时", 15.0, "b", "online"};
            return {true, Object{{"text", "done"}}, {}, 5.0, "b", "local"};
        };

        const auto paused = startRun(store, "proj-gate", wf, {}, {}, exec);
        needLocal(paused["status"].toString() == "waiting_approval", "未在 human_gate 暂停");
        needLocal(paused["node_states"].toObject()["gate"].toObject()["status"].toString() == "waiting_approval",
                  "门禁节点状态错误");

        const auto resumed = approveGate(store, paused["id"].toString(), "gate", "定妆通过", exec);
        const auto states = resumed["node_states"].toObject();
        needLocal(states["branch_ok"].toObject()["status"].toString() == "passed", "独立健康分支被错误中断");
        needLocal(states["branch_fail"].toObject()["status"].toString() == "needs_review",
                  "失败分支未进入人工复核状态");
        needLocal(resumed["status"].toString() == "partial_failed", "部分失败汇总状态错误");
    });

    test("草稿/终稿双档位独立缓存与双层质检明细落盘", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        Object wf{
            {"schema", "fbwx-workflow/1"},
            {"id", "tier-cache-test"},
            {"name", "双档位缓存与质检测试"},
            {"nodes", Array{
                Object{{"id", "render"},
                       {"title", "画面生成"},
                       {"type", "image_batch"},
                       {"params", Object{{"prompt", "霓虹雨夜"}}},
                       {"qc", Object{{"min_width", 1024}, {"min_score", 0.80}, {"max_attempts", 2}}}}}}};
        int calls = 0;
        NodeExecutor exec = [&](const Object &, const Object &, const LocalProviders::Provider &p, const QString &,
                                int) -> NodeExecution {
            ++calls;
            return {true, Object{{"width", 1920}, {"height", 1080}, {"text", "ok"}, {"quality_score", 0.92}}, {}, 25.0,
                    p.id, p.deployment};
        };
        const auto draftRun = startRun(store, "proj-tier", wf, {}, {}, exec, {}, "draft");
        needLocal(calls == 1 && draftRun["quality_tier"].toString() == "draft", "草稿档首次运行异常");
        const auto draftAgain = startRun(store, "proj-tier", wf, {}, {}, exec, {}, "draft");
        needLocal(calls == 1 && draftAgain["metrics"].toObject()["cache_hits"].toInt() == 1, "草稿档重复运行未命中缓存");
        const auto finalRun = startRun(store, "proj-tier", wf, {}, {}, exec, {}, "final");
        needLocal(calls == 2 && finalRun["quality_tier"].toString() == "final", "切换终稿档未隔离草稿缓存");
        const auto st = finalRun["node_states"].toObject()["render"].toObject();
        needLocal(st["qc_breakdown"].toObject()["schema"].toString() == "fbwx-dual-qc/1", "缺少双层质检明细");
    });

    test("独立分支真并发波次调度、预算红线自动降级至本机与取消信号生效", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        Object wf{
            {"schema", "fbwx-workflow/1"},
            {"id", "parallel-wave-test"},
            {"name", "并发波次与预算熔断测试"},
            {"nodes", Array{
                Object{{"id", "root"}, {"title", "起始"}, {"type", "llm_step"}, {"params", Object{{"prompt", "start"}}}},
                Object{{"id", "b1"}, {"title", "分支1"}, {"type", "image_batch"}, {"provider_id", "paid-cloud"},
                       {"depends_on", Array{"root"}}, {"params", Object{{"prompt", "branch 1"}}}},
                Object{{"id", "b2"}, {"title", "分支2"}, {"type", "audio_step"}, {"depends_on", Array{"root"}},
                       {"params", Object{{"prompt", "branch 2"}}}},
                Object{{"id", "join"}, {"title", "合流"}, {"type", "deliver_pack"}, {"depends_on", Array{"b1", "b2"}}}}}};

        std::atomic<int> activeWorkers{0};
        std::atomic<int> peakWorkers{0};
        NodeExecutor exec = [&](const Object &node, const Object &, const LocalProviders::Provider &p, const QString &,
                                int) -> NodeExecution {
            const int cur = ++activeWorkers;
            int prev = peakWorkers.load();
            while (cur > prev && !peakWorkers.compare_exchange_weak(prev, cur)) {}
            if (node["id"].toString().startsWith("b")) QThread::msleep(80);
            --activeWorkers;
            return {true, Object{{"text", "ok:" + node["id"].toString()}}, {}, 80.0, p.id, p.deployment};
        };

        // Enable strict ¥0.01 budget cap to verify automatic downgrade from high-priority paid cloud to local engine
        LocalProviders::Provider paid;
        paid.id = "paid-cloud"; paid.name = "付费云端"; paid.protocol = "json-media"; paid.output = "image";
        paid.deployment = "online"; paid.baseUrl = "https://paid.example/v1"; paid.model = "img-pro";
        paid.modes = {"text"}; paid.priceMicros = 500000; paid.priority = 90; paid.enabled = true;
        LocalProviders::Provider freeLoc;
        freeLoc.id = "free-local"; freeLoc.name = "免费本机"; freeLoc.protocol = "comfyui"; freeLoc.output = "image";
        freeLoc.deployment = "local"; freeLoc.baseUrl = "http://127.0.0.1:8188"; freeLoc.model = "flux";
        freeLoc.modes = {"text"}; freeLoc.priority = 50; freeLoc.enabled = true;
        needLocal(LocalProviders::save(store, Array{paid.toJson(), freeLoc.toJson()}), "保存预算降级双线路失败");
        needLocal(LocalProviders::setKey(store, "paid-cloud", "sk-paid-test"), "写入付费线路测试密钥失败");
        UsageAnalytics::saveBudgetGuardrail(store, Object{{"enabled", true},
                                                          {"project_cny_cap", 0.01},
                                                          {"daily_cny_cap", 0.01},
                                                          {"action", "downgrade_to_local"}});
        const auto proj = store.create("预算并发测试工程");
        const auto run = startRun(store, proj["id"].toString(), wf, {}, {}, exec);
        needLocal(run["status"].toString() == "succeeded", "并发工作流未成功完成");
        needLocal(run["metrics"].toObject()["max_parallel_wave"].toInt() == 2 && peakWorkers.load() >= 2,
                  "独立分支未实现真实多线程并发执行");
        const auto b1State = run["node_states"].toObject()["b1"].toObject();
        needLocal(b1State["budget_downgraded"].toBool() && b1State["deployment"].toString() == "local",
                  "超预算红线未自动降级至本机免费引擎");

        // Verify cooperative cancellation
        auto cancel = std::make_shared<std::atomic_bool>(true);
        const auto cancelledRun = startRun(store, proj["id"].toString(), wf, {}, {}, exec, {}, "final", cancel);
        needLocal(cancelledRun["status"].toString() == "cancelled", "取消信号未中止工作流");
    });

    test("Text-to-DAG 对话即编排自动生成并行 AB 与门禁流水线，且支持按时间码反查单镜精准重渲", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        const auto aiWf = compileNaturalLanguageWorkflow(
            store, "先用本机免费草图出双模型 AB 对比两版，加人工审核门禁，再出视频和配音并合成成片，质检门槛 0.88");
        const auto order = validateAndOrder(aiWf);
        needLocal(order.contains("variant_a") && order.contains("variant_b") && order.contains("review_gate") &&
                      order.contains("video_render") && order.contains("rough_cut"),
                  "Text-to-DAG 未准确编排出并行 AB + 门禁 + 视频粗剪拓扑");
        const auto run1 = startRun(store, "proj-tc", aiWf, Object{{"brief", "雨夜追逐"}});
        const auto run2 = approveGate(store, run1["id"].toString(), "review_gate", "选中方案A");
        needLocal(run2["status"].toString() == "succeeded", "AI 编排工作流未全链路跑通");

        // Reverse-locate timecode 1.5s -> should surgically patch & rerun video_render without recomputing brief_plan!
        const auto patched = patchNodeByTimecode(store, run2["id"].toString(), 1.5, "改成强逆光特写");
        needLocal(patched["status"].toString() == "succeeded", "按时间码局部返修重渲失败");
        bool promptUpdated = false;
        for (const auto &v : patched["workflow"].toObject()["nodes"].toArray()) {
            if (v.toObject()["params"].toObject()["prompt"].toString().contains("强逆光特写")) promptUpdated = true;
        }
        needLocal(promptUpdated, "审片返修指令未精准注入命中的上游 DAG 节点");
    });

    return checks;
}

} // namespace WorkflowEngine
