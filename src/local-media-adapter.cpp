#include "local-media-adapter.h"

#include "access.h"
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QUrlQuery>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>

namespace LocalMedia {
namespace {
void need(bool condition, const QString &message) { if (!condition) throw Failure(message); }

QString cleanBase(const QString &value) {
    auto text = value.trimmed();
    while (text.endsWith('/')) text.chop(1);
    return text;
}

QPair<QString, QString> splitPreset(const QString &preset) {
    const auto separator = preset.lastIndexOf('-');
    need(separator > 0 && separator + 1 < preset.size(), "画幅规格无效");
    auto size = preset.left(separator).trimmed().toLower();
    auto ratio = preset.mid(separator + 1).trimmed();
    ratio.replace('_', ':');
    need(!size.isEmpty() && ratio.contains(':'), "画幅规格无效");
    return {size, ratio};
}

ProtectedDirector::Headers headersFor(const LocalProviders::Provider &provider, const QString &key) {
    ProtectedDirector::Headers headers;
    if (provider.auth == "x-api-key")
        headers["x-api-key"] = key.toUtf8();
    else
        headers["authorization"] = "Bearer " + key.toUtf8();
    headers["content-type"] = "application/json";
    headers["accept"] = "application/json";
    return headers;
}

ProtectedDirector::Response realRequest(const QByteArray &method, const QUrl &url, const QByteArray &body,
                                        const ProtectedDirector::Headers &headers) {
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    for (auto it = headers.begin(); it != headers.end(); ++it) request.setRawHeader(it.key(), it.value());
    request.setTransferTimeout(300000);
    QNetworkReply *reply = method == "GET" ? manager.get(request) : manager.post(request, body);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] { reply->abort(); loop.quit(); });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(300000);
    loop.exec();
    ProtectedDirector::Response response;
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    response.body = reply->readAll();
    response.contentType = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
    const auto error = reply->error();
    reply->deleteLater();
    if (error != QNetworkReply::NoError && response.status == 0) {
        throw ServiceFailure("无法连接用户配置的模型线路，请检查接口地址与网络", 0, false);
    }
    return response;
}

QByteArray decodeBase64(QString value) {
    value = value.trimmed();
    const auto comma = value.indexOf(',');
    if (value.startsWith("data:") && comma > 0) value = value.mid(comma + 1);
    return QByteArray::fromBase64(value.toLatin1());
}

QString responseError(const ProtectedDirector::Response &response) {
    Object parsed;
    try { parsed = QJsonDocument::fromJson(response.body).object(); } catch (...) {}
    const auto message = parsed["error"].toObject()["message"].toString(parsed["message"].toString());
    if (!message.trimmed().isEmpty()) return Access::publicText(message.trimmed()).left(300);
    if (response.status == 401 || response.status == 403) return "供应商拒绝了这个 API key";
    if (response.status == 429) return "供应商请求频率受限，请稍后再试";
    if (response.status >= 400) return QString("供应商拒绝了请求（HTTP %1）").arg(response.status);
    return "供应商没有返回可读取的图片结果";
}
} // namespace

Result image(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &preset, const QString &outputFormat, const Transport &transport) {
    need(provider.output == "image", "当前线路不是图片线路");
    if (provider.protocol == "comfyui")
        return comfyuiImage(store, provider, prompt, preset, provider.workflow, provider.bindings, transport);
    need(provider.protocol == "json-media" || provider.protocol == "openai-images", "当前图片适配器尚未支持该协议");
    const auto key = LocalProviders::key(store, provider.id);
    need(!key.trimmed().isEmpty(), "请先在模型线路里配置 API key");
    const auto [size, ratio] = splitPreset(preset);
    need(provider.sizes.isEmpty() || provider.sizes.contains(size), "当前线路不支持这个规格");
    need(provider.ratios.isEmpty() || provider.ratios.contains(ratio), "当前线路不支持这个画幅");
    const auto clamped = LocalProviders::clampPrompt(provider, prompt);
    need(!clamped.isEmpty(), "生成描述为空");

    Object body;
    QString path;
    if (provider.protocol == "json-media") {
        path = "/v8/images/generations";
        body = Object{{"model", provider.model}, {"prompt", clamped}, {"n", 1},
                      {"resolution", size}, {"aspect_ratio", ratio}};
    } else {
        path = "/images/generations";
        body = Object{{"model", provider.model}, {"prompt", clamped}, {"n", 1}};
        if (!size.isEmpty()) body["size"] = size;
    }
    const QUrl url(cleanBase(provider.baseUrl) + path);
    need(url.isValid(), "模型线路地址无效");
    const auto request = transport ? transport : realRequest;
    const auto response = request("POST", url, json(body), headersFor(provider, key));
    need(response.status >= 200 && response.status < 300, responseError(response));

    auto document = QJsonDocument::fromJson(response.body).object();
    const auto data = document["data"].toArray();
    need(!data.isEmpty() && data.first().isObject(), responseError(response));
    const auto item = data.first().toObject();
    Result result;
    result.providerId = provider.id;
    result.model = provider.model;
    result.size = size;
    result.ratio = ratio;
    if (item["url"].isString() && !item["url"].toString().trimmed().isEmpty()) {
        result.encoding = "url";
        result.value = item["url"].toString().trimmed();
        need(QUrl(result.value).isValid(), "供应商返回的图片地址无效");
        result.mime = QString("image/") + (outputFormat == "jpg" ? "jpeg" : outputFormat);
    } else if (item["b64_json"].isString() && !item["b64_json"].toString().isEmpty()) {
        result.encoding = "base64";
        result.bytes = decodeBase64(item["b64_json"].toString());
        need(!result.bytes.isEmpty(), "供应商返回了空图片");
        result.mime = QString("image/") + (outputFormat == "jpg" ? "jpeg" : outputFormat);
    } else {
        throw Failure(responseError(response));
    }
    result.receipt = Object{{"provider_id", provider.id}, {"model", provider.model}, {"size", size},
                            {"aspect_ratio", ratio}, {"encoding", result.encoding}, {"mime", result.mime},
                            {"bytes", double(result.bytes.size())}};
    return result;
}

Result video(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &preset, const Array &referenceMedia, const QString &resumeTaskId,
             const Transport &transport) {
    need(provider.output == "video", "当前线路不是视频线路");
    if (provider.protocol == "tela")
        return telaVideo(store, provider, prompt, preset, referenceMedia, resumeTaskId, transport);
    const auto key = LocalProviders::key(store, provider.id);
    need(!key.trimmed().isEmpty(), "请先在模型线路里配置 API key");
    const auto [size, ratio] = splitPreset(preset);
    need(provider.sizes.isEmpty() || provider.sizes.contains(size), "当前线路不支持这个规格");
    need(provider.ratios.isEmpty() || provider.ratios.contains(ratio), "当前线路不支持这个画幅");
    const auto clamped = LocalProviders::clampPrompt(provider, prompt);
    need(!clamped.isEmpty(), "生成描述为空");
    const auto request = transport ? transport : realRequest;
    const auto base = cleanBase(provider.baseUrl);
    need(!base.isEmpty(), "模型线路地址无效");

    QString taskId = resumeTaskId.trimmed();
    QString pollPath;
    if (taskId.isEmpty()) {
        if (provider.protocol == "seedance") {
            Array content{Object{{"type", "text"}, {"text", clamped}}};
            for (const auto &entry : referenceMedia) {
                const auto file = store.mediaPath(entry.toString());
                need(!file.isEmpty(), "参考媒体文件缺失");
                const auto bytes = readBytes(file);
                need(!bytes.isEmpty(), "参考媒体文件为空");
                content.append(Object{{"type", "image_url"},
                    {"image_url", QString("data:image/jpeg;base64,") + QString::fromLatin1(bytes.toBase64())}});
            }
            const auto response = request("POST", QUrl(base + "/contents/generations/tasks"),
                json(Object{{"model", provider.model}, {"content", content}}), headersFor(provider, key));
            need(response.status >= 200 && response.status < 300, responseError(response));
            taskId = QJsonDocument::fromJson(response.body).object()["id"].toString();
            pollPath = "/contents/generations/tasks/";
        } else if (provider.protocol == "json-media") {
            const auto response = request("POST", QUrl(base + "/v8/videos/generations"),
                json(Object{{"model", provider.model}, {"prompt", clamped},
                            {"resolution", size}, {"aspect_ratio", ratio}}), headersFor(provider, key));
            need(response.status >= 200 && response.status < 300, responseError(response));
            const auto document = QJsonDocument::fromJson(response.body).object();
            if (document["video_url"].isString() && !document["video_url"].toString().isEmpty()) {
                const auto download = request("GET", QUrl(document["video_url"].toString()), {}, {});
                need(download.status >= 200 && download.status < 300 && !download.body.isEmpty(),
                     "视频下载失败");
                Result result;
                result.providerId = provider.id;
                result.model = provider.model;
                result.size = size;
                result.ratio = ratio;
                result.encoding = "bytes";
                result.bytes = download.body;
                result.mime = "video/mp4";
                result.receipt = Object{{"provider_id", provider.id}, {"model", provider.model},
                                        {"size", size}, {"ratio", ratio}, {"task_id", QString()}};
                return result;
            }
            taskId = document["task_id"].toString(document["id"].toString());
            pollPath = "/video/tasks/";
        } else {
            need(provider.protocol == "wan3", "当前线路不支持视频协议");
            Object body{{"model", provider.model}, {"prompt", clamped}};
            if (!size.isEmpty()) body["resolution"] = size;
            if (!ratio.isEmpty()) body["aspect_ratio"] = ratio;
            for (const auto &entry : referenceMedia) {
                const auto file = store.mediaPath(entry.toString());
                if (file.isEmpty()) continue;
                const auto bytes = readBytes(file);
                if (!bytes.isEmpty()) body["first_frame"] =
                    QString("data:image/jpeg;base64,") + QString::fromLatin1(bytes.toBase64());
            }
            const auto response = request("POST", QUrl(base + "/video/submit"), json(body),
                                          headersFor(provider, key));
            need(response.status >= 200 && response.status < 300, responseError(response));
            const auto document = QJsonDocument::fromJson(response.body).object();
            taskId = document["task_id"].toString(document["id"].toString());
            pollPath = "/video/tasks/";
        }
        need(!taskId.isEmpty(), "供应商没有返回视频任务编号");
    } else {
        pollPath = provider.protocol == "seedance" ? "/contents/generations/tasks/" : "/video/tasks/";
    }

    QElapsedTimer timer;
    timer.start();
    QString videoUrl;
    while (timer.elapsed() < 600000) {
        const auto response = request("GET", QUrl(base + pollPath + taskId), {}, {});
        need(response.status >= 200 && response.status < 300, responseError(response));
        const auto document = QJsonDocument::fromJson(response.body).object();
        const auto status = document["status"].toString().toLower();
        if (status == "succeeded" || status == "success" || status == "completed") {
            videoUrl = document["video_url"].toString();
            if (videoUrl.isEmpty())
                for (const auto &entry : document["content"].toArray()) {
                    videoUrl = entry.toObject()["video_url"].toString();
                    if (!videoUrl.isEmpty()) break;
                }
            break;
        }
        if (status == "failed" || status == "failure" || status == "error") {
            const auto message = document["message"].toString(document["error"].toString());
            throw Failure(message.trimmed().isEmpty() ? "视频任务失败" : Access::publicText(message).left(300));
        }
        if (transport && timer.elapsed() > 20000) break;
        if (!transport) QThread::msleep(1500);
    }
    need(!videoUrl.isEmpty(), "视频任务超时或没有返回地址");
    const auto download = request("GET", QUrl(videoUrl), {}, {});
    need(download.status >= 200 && download.status < 300 && !download.body.isEmpty(), "视频下载失败");
    Result result;
    result.providerId = provider.id;
    result.model = provider.model;
    result.size = size;
    result.ratio = ratio;
    result.encoding = "bytes";
    result.bytes = download.body;
    result.mime = "video/mp4";
    result.receipt = Object{{"provider_id", provider.id}, {"model", provider.model}, {"size", size},
                            {"ratio", ratio}, {"task_id", taskId}};
    return result;
}

Result telaVideo(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
                 const QString &preset, const Array &referenceMedia, const QString &resumeTaskId,
                 const Transport &transport) {
    need(provider.protocol == "tela", "当前线路不是 Tela H3 协议");
    const auto [size, ratio] = splitPreset(preset);
    const auto clamped = LocalProviders::clampPrompt(provider, prompt);
    need(!clamped.isEmpty(), "Tela 生成描述为空");
    const auto apiKey = LocalProviders::key(store, provider.id);
    ProtectedDirector::Headers headers;
    headers["content-type"] = "application/json";
    headers["accept"] = "application/json";
    if (!apiKey.trimmed().isEmpty()) headers["authorization"] = "Bearer " + apiKey.trimmed().toUtf8();

    const auto request = transport ? transport : realRequest;
    const QString base = cleanBase(provider.baseUrl);
    QString jobId = resumeTaskId.trimmed();
    QString downloadUrl;

    if (jobId.isEmpty()) {
        Object body{{"preset", provider.model.isEmpty() ? QStringLiteral("h3-15sigma") : provider.model},
                    {"prompt", clamped},
                    {"size", size},
                    {"aspect_ratio", ratio},
                    {"audio", "generate"}};
        if (!referenceMedia.isEmpty()) body["references"] = referenceMedia;
        const auto submit = request("POST", QUrl(base + "/api/jobs"), json(body), headers);
        need(submit.status >= 200 && submit.status < 300, responseError(submit));
        const auto doc = QJsonDocument::fromJson(submit.body).object();
        downloadUrl = doc["video_url"].toString(doc["output_url"].toString());
        jobId = doc["job_id"].toString(doc["id"].toString());
        need(!downloadUrl.isEmpty() || !jobId.isEmpty(), "Tela 服务未返回任务编号或成片地址");
    }

    QElapsedTimer timer;
    timer.start();
    while (downloadUrl.isEmpty()) {
        const auto poll = request("GET", QUrl(base + "/api/jobs/" + jobId), {}, headers);
        need(poll.status >= 200 && poll.status < 300, responseError(poll));
        const auto doc = QJsonDocument::fromJson(poll.body).object();
        const QString st = doc["status"].toString().toLower();
        if (st == "completed" || st == "succeeded" || st == "done") {
            downloadUrl = doc["video_url"].toString(doc["output_url"].toString());
            if (!downloadUrl.isEmpty() && downloadUrl.startsWith('/')) downloadUrl = base + downloadUrl;
            break;
        }
        if (st == "failed" || st == "error" || st == "cancelled") {
            throw Failure(doc["error"].toString("Tela 渲染失败"));
        }
        if (transport && timer.elapsed() > 20000) break;
        if (!transport) QThread::msleep(1500);
    }

    need(!downloadUrl.isEmpty(), "Tela 渲染超时或未返回成片地址");
    const auto dl = request("GET", QUrl(downloadUrl), {}, headers);
    need(dl.status >= 200 && dl.status < 300 && !dl.body.isEmpty(), "Tela 成片下载失败");
    Result result;
    result.providerId = provider.id;
    result.model = provider.model;
    result.size = size;
    result.ratio = ratio;
    result.encoding = "bytes";
    result.bytes = dl.body;
    result.mime = "video/mp4";
    result.receipt = Object{{"provider_id", provider.id}, {"protocol", "tela"}, {"deployment", provider.deployment},
                            {"model", provider.model}, {"task_id", jobId}, {"references", referenceMedia.size()}};
    return result;
}

Result audio(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &voice, double durationSeconds, const Transport &transport) {
    need(provider.output == "audio", "当前线路不是音频线路");
    need(provider.protocol == "openai-tts" || provider.protocol == "json-audio" || provider.protocol == "ace-music" ||
             provider.protocol == "local-http",
         "当前音频适配器尚未支持该协议：" + provider.protocol);
    const auto clamped = LocalProviders::clampPrompt(provider, prompt);
    need(!clamped.isEmpty(), "音频生成描述为空");
    const auto apiKey = LocalProviders::key(store, provider.id);
    if (LocalProviders::requiresKey(provider)) need(!apiKey.trimmed().isEmpty(), "请先在模型线路里配置音频 API key");

    ProtectedDirector::Headers headers;
    headers["content-type"] = "application/json";
    if (!apiKey.trimmed().isEmpty()) {
        if (provider.auth == "x-api-key") headers["x-api-key"] = apiKey.trimmed().toUtf8();
        else headers["authorization"] = "Bearer " + apiKey.trimmed().toUtf8();
    }

    const QString base = cleanBase(provider.baseUrl);
    const auto request = transport ? transport : realRequest;
    QString path = "/v1/audio/generations";
    Object body{{"model", provider.model}, {"prompt", clamped}};
    if (provider.protocol == "openai-tts") {
        path = base.endsWith("/v1") ? "/audio/speech" : "/v1/audio/speech";
        body = Object{{"model", provider.model},
                      {"input", clamped},
                      {"voice", voice.trimmed().isEmpty() ? QStringLiteral("alloy") : voice.trimmed()},
                      {"response_format", "mp3"}};
    } else if (provider.protocol == "ace-music") {
        path = "/api/generate";
        body = Object{{"model", provider.model},
                      {"prompt", clamped},
                      {"duration", durationSeconds > 0.0 ? durationSeconds : 15.0}};
    } else if (durationSeconds > 0.0) {
        body["duration"] = durationSeconds;
    }

    const auto response = request("POST", QUrl(base + path), json(body), headers);
    need(response.status >= 200 && response.status < 300, responseError(response));

    Result result;
    result.providerId = provider.id;
    result.model = provider.model;
    const QString ct = QString::fromLatin1(response.contentType).toLower();
    if (provider.protocol == "openai-tts" || ct.startsWith("audio/")) {
        need(!response.body.isEmpty(), "音频服务返回了空音频");
        result.encoding = "bytes";
        result.bytes = response.body;
        result.mime = ct.contains("wav") ? "audio/wav" : "audio/mpeg";
    } else {
        const auto doc = QJsonDocument::fromJson(response.body).object();
        QString urlStr = doc["audio_url"].toString(doc["url"].toString());
        if (urlStr.isEmpty() && !doc["data"].toArray().isEmpty()) {
            const auto first = doc["data"].toArray().first().toObject();
            urlStr = first["url"].toString();
            if (urlStr.isEmpty() && first["b64_json"].isString()) {
                result.encoding = "base64";
                result.bytes = decodeBase64(first["b64_json"].toString());
            }
        }
        if (result.bytes.isEmpty() && !urlStr.isEmpty()) {
            if (urlStr.startsWith('/')) urlStr = base + urlStr;
            const auto dl = request("GET", QUrl(urlStr), {}, headers);
            need(dl.status >= 200 && dl.status < 300 && !dl.body.isEmpty(), "音频成片下载失败");
            result.encoding = "bytes";
            result.bytes = dl.body;
        }
        need(!result.bytes.isEmpty(), "音频服务未返回可用音频数据");
        result.mime = urlStr.endsWith(".wav", Qt::CaseInsensitive) ? "audio/wav" : "audio/mpeg";
    }
    result.receipt = Object{{"provider_id", provider.id}, {"protocol", provider.protocol},
                            {"model", provider.model}, {"mime", result.mime}, {"bytes", double(result.bytes.size())}};
    return result;
}

Object run(Store &store, Object &job, const Cancel &cancel, const Progress &progress, const Transport &transport) {
    const auto payload = job["payload"].toObject();
    const auto prepared = payload["protected_media"].toObject();
    const auto modelId = prepared["model_id"].toString();
    need(modelId.startsWith("local:"), "不是本地模型线路任务");
    const auto providerId = modelId.mid(6);
    bool ok = false;
    const auto route = LocalProviders::provider(store, providerId, &ok);
    need(ok, "本地线路不存在，原任务已保留");
    const auto requestId = prepared["request_id"].toString();
    const auto projectId = job["project"].toString();
    const auto preset = prepared["preset"].toString();
    const auto prompt = prepared["prompt"].toString();
    need(!requestId.isEmpty() && !projectId.isEmpty(), "本地媒体任务缺少项目或编号");
    if (progress) progress("正在提交本地模型线路");
    const bool videoRoute = route.output == "video";
    const bool audioRoute = route.output == "audio";
    Array referenceMedia;
    for (const auto &entry : prepared["references"].toArray()) referenceMedia.append(entry.toString());
    const auto resumeTask = job["video_task_id"].toString();
    auto generated = audioRoute
                         ? audio(store, route, prompt, prepared["voice"].toString(),
                                 prepared["duration"].toDouble(0.0), transport)
                         : (videoRoute ? video(store, route, prompt, preset, referenceMedia, resumeTask, transport)
                                       : image(store, route, prompt, preset, "jpeg", transport));
    QByteArray bytes = generated.bytes;
    if (generated.encoding == "url") {
        const auto request = transport ? transport : realRequest;
        const auto response = request("GET", QUrl(generated.value), {}, {});
        need(response.status >= 200 && response.status < 300 && response.body.size() > 0,
             "模型线路返回的图片下载失败");
        bytes = response.body;
    }
    need(bytes.size() > 0, "模型线路没有返回媒体内容");
    const auto sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    QTemporaryDir directory;
    need(directory.isValid(), "无法创建本地生成临时目录");
    const auto suffix = audioRoute ? (generated.mime == "audio/wav" ? ".wav" : ".mp3")
                                   : (videoRoute ? ".mp4" : (generated.mime == "image/png" ? ".png" : ".jpg"));
    const auto file = directory.filePath(QStringLiteral("generated") + suffix);
    {
        QFile output(file);
        need(output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size(), "本地生成媒体写入失败");
    }
    const QString mediaKind = audioRoute ? "audio" : (videoRoute ? "video" : "image");
    const auto medium = store.ingest(projectId, file,
        Object{{"kind", mediaKind}, {"mime", generated.mime}, {"name", "本地生成 · " + route.name}});
    job["submitted"] = true;
    job["external_id"] = requestId;
    if (videoRoute) job["video_task_id"] = generated.receipt["task_id"].toString();
    job["billing"] = Object{{"state", "local"}, {"settlement", "local"},
                            {"model_name", route.name}, {"credential_owner", "user"}};
    job["protected_media_receipt"] = Object{{"request_id", requestId}, {"status", "completed"},
        {"job", Object{{"state", "completed"}}}};
    store.putJob(job);
    if (progress) progress(audioRoute ? "本地模型已生成音频" : (videoRoute ? "本地模型已生成视频" : "本地模型已生成图片"));
    return Object{{"file", file}, {"sha256", sha}, {"mime", generated.mime},
                  {"kind", mediaKind},
                  {"media_id", medium["id"]}, {"size", double(bytes.size())},
                  {"request_id", requestId}, {"candidate_index", 0},
                  {"etag", "\"local-" + sha.left(16) + "\""},
                  {"preserve_outside_mask_applied", false}};
}
namespace {
bool setPath(Object &root, const QStringList &parts, const QJsonValue &value) {
    if (parts.isEmpty()) return false;
    if (parts.size() == 1) {
        root[parts.first()] = value;
        return true;
    }
    auto child = root[parts.first()].toObject();
    if (!setPath(child, parts.mid(1), value)) return false;
    root[parts.first()] = child;
    return true;
}
} // namespace

Result comfyuiImage(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
                     const QString &preset, const Object &workflow, const Object &bindings,
                     const Transport &transport) {
    Q_UNUSED(store);
    need(provider.protocol == "comfyui", "当前线路不是 ComfyUI 线路");
    need(!workflow.isEmpty(), "ComfyUI workflow 为空");
    const auto separator = preset.lastIndexOf('-');
    need(separator > 0, "ComfyUI 画幅规格无效");
    const auto size = preset.left(separator).toLower();
    const auto ratio = QString(preset.mid(separator + 1)).replace('_', ':');
    const auto parts = ratio.split(':');
    need(parts.size() == 2 && parts[0].toInt() > 0 && parts[1].toInt() > 0, "ComfyUI 画幅比例无效");
    const int base = size == "4k" ? 4096 : size == "2k" ? 2048 : 1024;
    int width = base, height = base;
    if (parts[0].toInt() >= parts[1].toInt()) height = qMax(1, base * parts[1].toInt() / parts[0].toInt());
    else width = qMax(1, base * parts[0].toInt() / parts[1].toInt());
    const auto bound = bindComfyWorkflow(workflow, bindings,
        Object{{"prompt", prompt}, {"width", width}, {"height", height},
               {"seed", double(QRandomGenerator::global()->generate() % 2147483647)}});
    const auto promptId = submitComfy(provider, bound, transport);
    const auto request = transport ? transport : realRequest;
    QElapsedTimer timer;
    timer.start();
    Array files;
    while (timer.elapsed() < 600000 && !(transport && timer.elapsed() > 20000)) {
        const auto response = request("GET", QUrl(cleanBase(provider.baseUrl) + "/history/" + promptId), {}, {});
        if (response.status >= 200 && response.status < 300) {
            const auto document = QJsonDocument::fromJson(response.body).object();
            auto entry = document[promptId].toObject();
            if (entry.isEmpty() && document.contains("outputs")) entry = document;
            files = comfyOutputFiles(entry);
            if (!files.isEmpty()) break;
        }
        if (timer.elapsed() >= 600000) break;
        QThread::msleep(transport ? 1 : 1500);
    }
    need(!files.isEmpty(), "ComfyUI 没有返回图片结果");
    const auto file = files.first().toObject();
    QUrl view(cleanBase(provider.baseUrl) + "/view");
    QUrlQuery query;
    query.addQueryItem("filename", file["filename"].toString());
    query.addQueryItem("subfolder", file["subfolder"].toString());
    query.addQueryItem("type", file["type"].toString("output"));
    view.setQuery(query);
    const auto response = request("GET", view, {}, {});
    need(response.status >= 200 && response.status < 300 && !response.body.isEmpty(), "ComfyUI 图片下载失败");
    Result result;
    result.providerId = provider.id;
    result.model = provider.model;
    result.encoding = "bytes";
    result.bytes = response.body;
    result.mime = "image/png";
    result.receipt = Object{{"provider_id", provider.id}, {"prompt_id", promptId}, {"size", size}, {"ratio", ratio}};
    return result;
}
Object testLocalLlm(const LocalProviders::Provider &provider, const Transport &transport) {
    need(provider.protocol == "ollama" || provider.protocol == "lmstudio" || provider.protocol == "openai-chat",
         "当前线路不是本地 LLM 线路");
    const auto request = transport ? transport : realRequest;
    const auto path = provider.protocol == "ollama" ? "/api/tags" : "/v1/models";
    const auto response = request("GET", QUrl(cleanBase(provider.baseUrl) + path), {}, {});
    need(response.status >= 200 && response.status < 300, "本地 LLM 连接失败，请确认服务已启动");
    const auto document = QJsonDocument::fromJson(response.body).object();
    Array models;
    if (provider.protocol == "ollama") {
        for (const auto &value : document["models"].toArray())
            if (value.toObject()["name"].isString()) models.append(value.toObject()["name"]);
    } else {
        for (const auto &value : document["data"].toArray())
            if (value.toObject()["id"].isString()) models.append(value.toObject()["id"]);
    }
    need(!models.isEmpty(), "本地 LLM 没有返回可用模型");
    return Object{{"protocol", provider.protocol}, {"models", models}};
}
Object testComfy(const LocalProviders::Provider &provider, const Transport &transport) {
    need(provider.protocol == "comfyui", "当前线路不是 ComfyUI 线路");
    const auto request = transport ? transport : realRequest;
    const auto response = request("GET", QUrl(cleanBase(provider.baseUrl) + "/system_stats"), {}, {});
    need(response.status >= 200 && response.status < 300, "ComfyUI 连接失败，请确认本机服务已启动");
    const auto document = QJsonDocument::fromJson(response.body).object();
    need(!document.isEmpty(), "ComfyUI 返回的系统状态无效");
    return document;
}
Array comfyModels(const LocalProviders::Provider &provider, const Transport &transport) {
    const auto request = transport ? transport : realRequest;
    const auto response = request("GET", QUrl(cleanBase(provider.baseUrl) + "/object_info"), {}, {});
    need(response.status >= 200 && response.status < 300, "ComfyUI object_info 读取失败");
    const auto document = QJsonDocument::fromJson(response.body).object();
    Array models;
    static const QStringList loaders{"CheckpointLoaderSimple", "CheckpointLoader", "LoraLoader",
        "LoraLoaderModelOnly", "UNETLoader"};
    for (const auto &name : loaders) {
        const auto node = document[name].toObject();
        if (node.isEmpty()) continue;
        const auto required = node["input"].toObject()["required"].toObject();
        for (auto it = required.begin(); it != required.end(); ++it) {
            const auto spec = it.value().toArray();
            if (spec.isEmpty()) continue;
            for (const auto &entry : spec.first().toArray())
                if (entry.isString() && !models.contains(entry.toString())) models.append(entry.toString());
        }
    }
    return models;
}
Object autoBindWorkflow(const Object &workflow) {
    Object bindings;
    QString promptNode;
    for (auto it = workflow.begin(); it != workflow.end(); ++it) {
        const auto node = it.value().toObject();
        const auto classType = node["class_type"].toString();
        const auto inputs = node["inputs"].toObject();
        if (classType == "EmptyLatentImage" && !bindings.contains("width")) {
            bindings["width"] = it.key() + ".inputs.width";
            bindings["height"] = it.key() + ".inputs.height";
        } else if (classType == "KSampler" && !bindings.contains("seed")) {
            bindings["seed"] = it.key() + (inputs.contains("noise_seed") ? ".inputs.noise_seed" : ".inputs.seed");
        } else if (classType == "CLIPTextEncode" && promptNode.isEmpty() && inputs.contains("text")) {
            promptNode = it.key();
        }
    }
    if (!promptNode.isEmpty()) bindings["prompt"] = promptNode + ".inputs.text";
    return bindings;
}
QString submitComfy(const LocalProviders::Provider &provider, const Object &workflow, const Transport &transport) {
    need(provider.protocol == "comfyui", "当前线路不是 ComfyUI 线路");
    need(!workflow.isEmpty(), "ComfyUI workflow 为空");
    const QUrl url(cleanBase(provider.baseUrl) + "/prompt");
    need(url.isValid(), "ComfyUI 地址无效");
    const auto request = transport ? transport : realRequest;
    const auto response = request("POST", url, json(Object{{"prompt", workflow}}),
                                  ProtectedDirector::Headers{{"content-type", "application/json"}});
    need(response.status >= 200 && response.status < 300, "ComfyUI 拒绝了工作流提交");
    const auto body = QJsonDocument::fromJson(response.body).object();
    const auto id = body["prompt_id"].toString();
    need(!id.isEmpty(), "ComfyUI 没有返回 prompt_id");
    return id;
}
Object bindComfyWorkflow(const Object &workflow, const Object &bindings, const Object &values) {
    Object result = workflow;
    for (auto it = bindings.begin(); it != bindings.end(); ++it) {
        if (!values.contains(it.key())) continue;
        const auto parts = it.value().toString().split('.', Qt::SkipEmptyParts);
        need(parts.size() >= 2, "ComfyUI 绑定路径无效");
        need(setPath(result, parts, values[it.key()]), "ComfyUI 绑定字段不存在");
    }
    return result;
}

Array comfyOutputFiles(const Object &history) {
    Array files;
    const auto outputs = history["outputs"].toObject();
    for (auto node = outputs.begin(); node != outputs.end(); ++node) {
        for (const auto &value : node.value().toObject()["images"].toArray()) {
            const auto image = value.toObject();
            if (!image["filename"].isString() || image["filename"].toString().isEmpty()) continue;
            files.append(Object{{"filename", image["filename"]}, {"subfolder", image["subfolder"].toString()},
                                {"type", image["type"].toString("output")}});
        }
    }
    return files;
}
Array runTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &failure) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(failure.what())}});
        }
    };
    QTemporaryDir directory;
    Store store(directory.path());
    const auto defaultProvider = LocalProviders::Provider::fromJson(LocalProviders::defaults().first().toObject());
    LocalProviders::save(store, LocalProviders::defaults());
    LocalProviders::setKey(store, defaultProvider.id, "test-key");

    test("json-media 请求按 H3 契约编译并截断 prompt", [&] {
        QUrl seenUrl;
        QByteArray seenBody, seenAuth;
        const auto transport = [&](const QByteArray &method, const QUrl &url, const QByteArray &body,
                                   const ProtectedDirector::Headers &headers) {
            need(method == "POST", "请求方法错误");
            seenUrl = url;
            seenBody = body;
            seenAuth = headers.value("authorization");
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = R"({"data":[{"url":"https://cdn.example/image.jpg"}]})";
            return response;
        };
        const auto result = LocalMedia::image(store, defaultProvider, QString(2000, 'x'), "2k-9_16", "jpeg", transport);
        need(seenUrl.host() == "www.zizidonghua.com" && seenUrl.path() == "/v8/images/generations", "请求地址错误");
        need(seenAuth == "Bearer test-key", "认证头错误");
        const auto body = QJsonDocument::fromJson(seenBody).object();
        need(body["model"] == "minimax-h3-image" && body["resolution"] == "2k" && body["aspect_ratio"] == "9:16",
             "H3 请求字段错误");
        need(body["prompt"].toString().size() == 900, "prompt 未按线路能力截断");
        need(result.encoding == "url" && result.value.endsWith("image.jpg"), "图片结果解析错误");
    });
    test("base64 图片结果可解码", [&] {
        const auto transport = [](const QByteArray &, const QUrl &, const QByteArray &,
                                  const ProtectedDirector::Headers &) {
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = R"({"data":[{"b64_json":"aGVsbG8="}]})";
            return response;
        };
        const auto result = LocalMedia::image(store, defaultProvider, "cat", "1k-1_1", "png", transport);
        need(result.encoding == "base64" && result.bytes == "hello" && result.mime == "image/png", "base64 图片解析错误");
    });
    test("供应商错误映射为可读失败", [&] {
        const auto transport = [](const QByteArray &, const QUrl &, const QByteArray &,
                                  const ProtectedDirector::Headers &) {
            ProtectedDirector::Response response;
            response.status = 401;
            response.body = R"({"error":{"message":"invalid api key"}})";
            return response;
        };
        bool failed = false;
        try { LocalMedia::image(store, defaultProvider, "cat", "1k-1_1", "jpeg", transport); }
        catch (const std::exception &error) {
            failed = true;
            need(QString::fromUtf8(error.what()).contains("invalid api key"), "错误原因未透出");
        }
        need(failed, "401 未被拒绝");
    });
    test("缺少密钥与无效画幅在联网前被拒绝", [&] {
        LocalProviders::remove(store, defaultProvider.id);
        LocalProviders::save(store, LocalProviders::defaults());
        bool failed = false;
        try { LocalMedia::image(store, defaultProvider, "cat", "1k-1_1", "jpeg", {}); }
        catch (...) { failed = true; }
        need(failed, "缺少密钥未拒绝");
        LocalProviders::setKey(store, defaultProvider.id, "test-key");
        failed = false;
        try { LocalMedia::image(store, defaultProvider, "cat", "9k-2_3", "jpeg", {}); }
        catch (...) { failed = true; }
        need(failed, "无效规格未拒绝");
    });
    test("ComfyUI workflow 自动绑定识别 prompt、尺寸与 seed 并可回写", [&] {
        const Object workflow{
            {"6", Object{{"class_type", "CLIPTextEncode"}, {"inputs", Object{{"text", QString()}}}}},
            {"5", Object{{"class_type", "EmptyLatentImage"}, {"inputs", Object{{"width", 1024}, {"height", 1024}}}}},
            {"3", Object{{"class_type", "KSampler"}, {"inputs", Object{{"seed", 1}, {"noise_seed", 1}}}}}};
        const auto bindings = LocalMedia::autoBindWorkflow(workflow);
        need(bindings["prompt"].toString() == "6.inputs.text" &&
            bindings["width"].toString() == "5.inputs.width" &&
            bindings["height"].toString() == "5.inputs.height" &&
            bindings["seed"].toString() == "3.inputs.noise_seed",
            "自动绑定未生成期望字段路径");
        const auto bound = LocalMedia::bindComfyWorkflow(workflow, bindings,
            Object{{"prompt", "p"}, {"width", 16}, {"height", 9}, {"seed", 3.0}});
        need(bound["6"].toObject()["inputs"].toObject()["text"].toString() == "p" &&
            bound["5"].toObject()["inputs"].toObject()["width"].toInt() == 16 &&
            bound["3"].toObject()["inputs"].toObject()["noise_seed"].toDouble() == 3.0,
            "自动绑定路径未回写进 workflow");
        const auto empty = LocalMedia::autoBindWorkflow(Object{});
        need(empty.isEmpty(), "空 workflow 不应产生绑定");
    });
    test("视频 BYOK：Wan3 提交轮询下载、中断续跑与失败回执", [&] {
        QTemporaryDir directory;
        Store store(directory.path());
        auto items = LocalProviders::defaults();
        auto item = LocalProviders::Provider::fromJson(items.first().toObject()).toJson();
        item["id"] = "wan3-fixture";
        item["name"] = "Wan3 fixture";
        item["protocol"] = "wan3";
        item["base_url"] = "https://wan3.invalid";
        item["model"] = "wan3.0";
        item["output"] = "video";
        item["modes"] = QJsonArray::fromStringList(QStringList{"text", "image"});
        item["sizes"] = QJsonArray::fromStringList(QStringList{"1k"});
        item["ratios"] = QJsonArray::fromStringList(QStringList{"16:9"});
        items.append(LocalProviders::Provider::fromJson(item).toJson());
        auto seedance = item;
        seedance["id"] = "seedance-fixture";
        seedance["name"] = "Seedance fixture";
        seedance["protocol"] = "seedance";
        items.append(LocalProviders::Provider::fromJson(seedance).toJson());
        need(LocalProviders::save(store, items), "保存视频线路失败");
        need(LocalProviders::setKey(store, "wan3-fixture", "wan3-key"), "写入 Wan3 密钥失败");
        need(LocalProviders::setKey(store, "seedance-fixture", "seedance-key"), "写入 Seedance 密钥失败");
        const auto provider = LocalProviders::provider(store, "wan3-fixture");
        const auto seedanceProvider = LocalProviders::provider(store, "seedance-fixture");

        int posts = 0, polls = 0, downloads = 0;
        Transport transport = [&](const QByteArray &method, const QUrl &url, const QByteArray &,
                                  const ProtectedDirector::Headers &) {
            ProtectedDirector::Response response;
            if (method == "POST") { ++posts; response.status = 200; response.body = QByteArray(R"({"task_id":"task-1"})"); return response; }
            if (url.path().contains("/tasks/")) {
                ++polls;
                response.status = 200;
                response.body = polls == 1 ? QByteArray(R"({"status":"running"})")
                                           : QByteArray(R"({"status":"succeeded","video_url":"https://wan3.invalid/v.mp4"})");
                return response;
            }
            ++downloads;
            response.status = 200;
            response.body = QByteArray("mp4-bytes");
            return response;
        };
        const auto result = LocalMedia::video(store, provider, "一只猫", "1k-16:9", Array{}, QString(), transport);
        need(posts == 1 && polls == 2 && downloads == 1 && result.mime == "video/mp4" &&
            result.receipt["task_id"].toString() == "task-1", "Wan3 视频流程不正确");

        posts = 0; polls = 0; downloads = 0;
        const auto resumed = LocalMedia::video(store, provider, "一只猫", "1k-16:9", Array{}, "task-1", transport);
        need(posts == 0 && polls >= 1 && downloads == 1 && resumed.mime == "video/mp4",
            "中断续跑没有跳过提交");

        Transport failing = [&](const QByteArray &method, const QUrl &, const QByteArray &,
                                const ProtectedDirector::Headers &) {
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = method == "POST" ? QByteArray(R"({"task_id":"task-2"})")
                                             : QByteArray(R"({"status":"failed","message":"节点 seed 缺失"})");
            return response;
        };
        bool failed = false;
        try { LocalMedia::video(store, provider, "一只猫", "1k-16:9", Array{}, QString(), failing); }
        catch (const Failure &) { failed = true; }
        need(failed, "失败任务没有抛出回执");

        int seedPosts = 0;
        Transport seedanceTransport = [&](const QByteArray &method, const QUrl &url, const QByteArray &,
                                          const ProtectedDirector::Headers &) {
            ProtectedDirector::Response response;
            if (method == "POST") { ++seedPosts; response.status = 200; response.body = QByteArray(R"({"id":"seed-task-1"})"); return response; }
            if (url.path().contains("/tasks/")) {
                response.status = 200;
                response.body = QByteArray(R"({"status":"succeeded","content":[{"video_url":"https://sd.invalid/v.mp4"}]})");
                return response;
            }
            response.status = 200;
            response.body = QByteArray("seedance-bytes");
            return response;
        };
        const auto seeded = LocalMedia::video(store, seedanceProvider, "一只猫", "1k-16:9", Array{}, QString(), seedanceTransport);
        need(seedPosts == 1 && seeded.mime == "video/mp4" &&
            seeded.receipt["task_id"].toString() == "seed-task-1", "Seedance 视频流程不正确");
    });
    test("ComfyUI workflow 绑定与输出解析", [&] {
        Object workflow{{"3", Object{{"inputs", Object{{"seed", 1}}}}},
                        {"5", Object{{"inputs", Object{{"width", 512}, {"height", 512}}}}},
                        {"6", Object{{"inputs", Object{{"text", QString()}}}}}};
        const auto bound = LocalMedia::bindComfyWorkflow(workflow,
            Object{{"prompt", "6.inputs.text"}, {"width", "5.inputs.width"}, {"seed", "3.inputs.seed"}},
            Object{{"prompt", "a cat"}, {"width", 1024}, {"seed", 42}});
        need(bound["6"].toObject()["inputs"].toObject()["text"] == "a cat", "prompt 未绑定");
        need(bound["5"].toObject()["inputs"].toObject()["width"] == 1024, "width 未绑定");
        need(bound["3"].toObject()["inputs"].toObject()["seed"] == 42, "seed 未绑定");
        const auto files = LocalMedia::comfyOutputFiles(Object{{"outputs", Object{{"9",
            Object{{"images", Array{Object{{"filename", "out.png"}, {"subfolder", ""}, {"type", "output"}}}}}}}}});
        need(files.size() == 1 && files.first().toObject()["filename"] == "out.png", "ComfyUI 输出解析错误");
    });    test("ComfyUI 提交返回 prompt_id", [&] {
        LocalProviders::Provider provider;
        provider.id = "comfy"; provider.protocol = "comfyui"; provider.baseUrl = "http://127.0.0.1:8188";
        const auto transport = [](const QByteArray &method, const QUrl &url, const QByteArray &body,
                                  const ProtectedDirector::Headers &) {
            need(method == "POST" && url.path() == "/prompt", "ComfyUI 提交路径错误");
            need(QJsonDocument::fromJson(body).object()["prompt"].isObject(), "ComfyUI workflow 未提交");
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = R"({"prompt_id":"abc123","number":1})";
            return response;
        };
        need(LocalMedia::submitComfy(provider, Object{{"1", Object{}}}, transport) == "abc123", "prompt_id 解析失败");
    });    test("ComfyUI 完整提交轮询下载", [&] {
        LocalProviders::Provider provider;
        provider.id = "comfy"; provider.protocol = "comfyui"; provider.baseUrl = "http://127.0.0.1:8188";
        int calls = 0;
        const auto transport = [&](const QByteArray &method, const QUrl &url, const QByteArray &body,
                                   const ProtectedDirector::Headers &) {
            calls++;
            ProtectedDirector::Response response;
            if (url.path() == "/prompt") { response.status = 200; response.body = R"({"prompt_id":"p1"})"; }
            else if (url.path() == "/history/p1") { response.status = 200;
                response.body = R"({"p1":{"outputs":{"9":{"images":[{"filename":"o.png","subfolder":"","type":"output"}]}}}})"; }
            else if (url.path() == "/view") { response.status = 200; response.body = "PNG"; }
            else { response.status = 404; }
            return response;
        };
        const auto result = LocalMedia::comfyuiImage(store, provider, "cat", "1k-16_9",
            Object{{"6", Object{{"inputs", Object{{"text", QString()}}}}}},
            Object{{"prompt", "6.inputs.text"}}, transport);
        need(result.bytes == "PNG" && result.receipt["prompt_id"] == "p1", "ComfyUI 图片结果错误");
        need(calls >= 3, "ComfyUI 未完成提交-轮询-下载");
    });    test("ComfyUI 连接测试读取 system_stats", [&] {
        LocalProviders::Provider provider;
        provider.id = "comfy"; provider.protocol = "comfyui"; provider.baseUrl = "http://127.0.0.1:8188";
        const auto transport = [](const QByteArray &method, const QUrl &url, const QByteArray &,
                                  const ProtectedDirector::Headers &) {
            need(method == "GET" && url.path() == "/system_stats", "ComfyUI 连接测试路径错误");
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = R"({"system":{"os":"nt"},"devices":[{"name":"cuda:0"}]})";
            return response;
        };
        const auto status = LocalMedia::testComfy(provider, transport);
        need(status["devices"].toArray().first().toObject()["name"] == "cuda:0", "ComfyUI 系统状态解析失败");
    });    test("本地 LLM 模型列表解析", [&] {
        LocalProviders::Provider provider;
        provider.id = "local"; provider.protocol = "ollama"; provider.baseUrl = "http://127.0.0.1:11434";
        const auto transport = [](const QByteArray &method, const QUrl &url, const QByteArray &,
                                  const ProtectedDirector::Headers &) {
            need(method == "GET" && url.path() == "/api/tags", "Ollama 模型列表路径错误");
            ProtectedDirector::Response response;
            response.status = 200;
            response.body = R"({"models":[{"name":"qwen2.5:32b"},{"name":"llama3.3"}]})";
            return response;
        };
        const auto info = LocalMedia::testLocalLlm(provider, transport);
        need(info["models"].toArray().size() == 2 && info["models"].toArray().first() == "qwen2.5:32b",
             "本地 LLM 模型列表解析失败");
    });    test("Tela H3 本地与远程服务器协议支持参考图提交、轮询与下载", [&] {
        LocalProviders::Provider p;
        p.id = "remote-tela";
        p.name = "团队 Tela 渲染机";
        p.protocol = "tela";
        p.baseUrl = "http://192.168.1.100:17860";
        p.model = "h3-15sigma";
        p.output = "video";
        p.deployment = "remote_server";
        p.modes = {"text", "image"};
        int polls = 0;
        const auto transport = [&](const QByteArray &method, const QUrl &url, const QByteArray &body,
                                   const ProtectedDirector::Headers &) {
            ProtectedDirector::Response r;
            if (method == "POST" && url.path() == "/api/jobs") {
                const auto req = QJsonDocument::fromJson(body).object();
                need(req["references"].toArray().size() == 2, "Tela 未透传角色参考图");
                r.status = 200;
                r.body = R"({"job_id":"tela-99"})";
            } else if (method == "GET" && url.path() == "/api/jobs/tela-99") {
                ++polls;
                r.status = 200;
                r.body = polls == 1 ? R"({"status":"running"})"
                                    : R"({"status":"completed","video_url":"/outputs/tela-99.mp4"})";
            } else if (method == "GET" && url.path() == "/outputs/tela-99.mp4") {
                r.status = 200;
                r.body = "MP4-TELA-BYTES";
            } else {
                r.status = 404;
            }
            return r;
        };
        const auto res = LocalMedia::video(store, p, "雨夜镜头", "720p-16_9", Array{"ref-1.png", "ref-2.png"}, {}, transport);
        need(res.bytes == "MP4-TELA-BYTES" && res.receipt["task_id"] == "tela-99" && polls == 2,
             "Tela H3 视频轮询或下载失败");
    });
    test("音频 BYOK 适配器支持 OpenAI TTS 与 ACE Music 协议并可直入媒体库", [&] {
        LocalProviders::Provider tts;
        tts.id = "byok-tts";
        tts.name = "配音线路";
        tts.protocol = "openai-tts";
        tts.baseUrl = "https://tts.example/v1";
        tts.model = "gpt-4o-mini-tts";
        tts.output = "audio";
        tts.modes = {"text"};
        auto all = LocalProviders::load(store);
        all.append(tts.toJson());
        need(LocalProviders::save(store, all), "保存 TTS 线路失败");
        need(LocalProviders::setKey(store, "byok-tts", "tts-secret"), "保存 TTS 密钥失败");

        const auto ttsTransport = [](const QByteArray &method, const QUrl &url, const QByteArray &,
                                     const ProtectedDirector::Headers &headers) {
            need(method == "POST" && url.path() == "/v1/audio/speech", "TTS 路径错误");
            need(headers.value("authorization") == "Bearer tts-secret", "TTS 鉴权头缺失");
            ProtectedDirector::Response r;
            r.status = 200;
            r.contentType = "audio/mpeg";
            r.body = "ID3-MP3-DATA";
            return r;
        };
        const auto ttsRes = LocalMedia::audio(store, tts, "这是一句电影旁白", "nova", 0.0, ttsTransport);
        need(ttsRes.bytes == "ID3-MP3-DATA" && ttsRes.mime == "audio/mpeg", "TTS 音频返回异常");

        LocalProviders::Provider music;
        music.id = "local-ace-music";
        music.name = "本机 ACE Music";
        music.protocol = "ace-music";
        music.baseUrl = "http://127.0.0.1:7865";
        music.model = "ace-step-v1";
        music.output = "audio";
        music.deployment = "local";
        music.modes = {"text"};
        const auto musicTransport = [](const QByteArray &method, const QUrl &url, const QByteArray &,
                                       const ProtectedDirector::Headers &) {
            ProtectedDirector::Response r;
            if (method == "POST" && url.path() == "/api/generate") {
                r.status = 200;
                r.body = R"({"audio_url":"/files/bgm.wav"})";
            } else if (method == "GET" && url.path() == "/files/bgm.wav") {
                r.status = 200;
                r.body = "RIFF-WAV-BGM";
            } else {
                r.status = 404;
            }
            return r;
        };
        const auto bgmRes = LocalMedia::audio(store, music, "赛博雨夜环境合成器配乐", {}, 15.0, musicTransport);
        need(bgmRes.bytes == "RIFF-WAV-BGM" && bgmRes.mime == "audio/wav", "ACE Music BGM 下载异常");
    });
    test("删除项目清理项目、媒体与任务", [&] {
        const auto project = store.create("删除测试项目");
        const auto id = project["id"].toString();
        const auto file = directory.filePath("delete-test.jpg");
        {
            QFile image(file);
            need(image.open(QIODevice::WriteOnly) && image.write("jpeg-bytes") == 10, "测试媒体写入失败");
        }
        const auto medium = store.ingest(id, file, Object{{"kind", "image"}, {"mime", "image/jpeg"}});
        need(!medium["id"].toString().isEmpty(), "测试媒体入库失败");
        need(!store.projects().isEmpty(), "测试项目未创建");
        store.deleteProject(id);
        bool gone = false;
        try { store.get(id); } catch (...) { gone = true; }
        need(gone, "项目记录未删除");
        need(!QFileInfo::exists(store.root() + "/media/" + medium["file"].toString()), "媒体文件未删除");
    });
    return checks;
}

} // namespace LocalMedia














