#include "native-protected-media.h"
#include "local-director-media.h"
#include "local-director-turn.h"
#include "local-provider.h"
#include "local-media-adapter.h"
#include "video-submission.h"
#include "access.h"
#include <QtGui/QImageReader>
#include <cmath>

namespace {
constexpr qint64 segmentBytes = 4 * 1024 * 1024;
const QString root = "/api/desktop/media";
void need(bool condition, const QString &message) { if (!condition) throw Failure(message); }
void stopped(const Cancel &cancel) { need(!cancel || !cancel->load(), "媒体任务已停止，原请求和已下载片段已保存"); }
bool validId(const QString &value) { return QRegularExpression("^[a-f0-9]{32}$").match(value).hasMatch(); }
int version(const Object &prepared) {
    const auto stored = prepared.value("transport_version");
    if (stored.isUndefined()) return 1;
    need(stored.isDouble() && stored.toDouble() == stored.toInt(), "媒体传输协议版本格式无效，禁止回退旧协议");
    const int value = stored.toInt();
    need(value == 1 || value == 2, "媒体传输协议版本尚未支持"); return value;
}
QString apiRoot(const Object &prepared) { return version(prepared) == 2 ? root + "/v2" : root; }
Object preparedFor(const Object &job) { return job.value("payload").toObject().value("protected_media").toObject(); }
bool nonnegativeInteger(const QJsonValue &value) {
    const auto number = value.toDouble(-1);
    return value.isDouble() && std::isfinite(number) && number >= 0 &&
        number <= 9007199254740991.0 && number == std::floor(number);
}
void currentMoneyRequest(const Object &request) {
    const bool current = request["price_pending"].toBool() ||
        (QStringList{"CNY", "USD"}.contains(request["currency"].toString()) &&
         nonnegativeInteger(request["max_amount_micros"]));
    need(current && !request.contains("max_credits"),
         "旧费用快照需要按当前API原价重新核对，原已提交任务仍可查询取回");
}
void sameIdentity(Store &store, const QString &identity) {
    if (identity.isEmpty() || store.setting("canvas-session")["identity_epoch"] != identity)
        throw ServiceFailure("账号会话已变化，请回到原账号沿原请求编号恢复", 409, false);
}
Object responseDiagnostic(const ProtectedDirector::Response &response) {
    const auto mime = response.contentType.split(';').first().trimmed().toLower();
    const bool validMime = QRegularExpression("^[a-z0-9.+-]+/[a-z0-9.+-]+$").match(QString::fromLatin1(mime)).hasMatch();
    return {{"http_status", response.status}, {"content_type", validMime ? QString::fromLatin1(mime) : QString("unknown")},
        {"response_bytes", response.body.size()},
        {"response_sha256", QString::fromLatin1(QCryptographicHash::hash(response.body, QCryptographicHash::Sha256).toHex())}};
}
Object decode(const ProtectedDirector::Response &response) {
    QJsonParseError error;
    const auto value = QJsonDocument::fromJson(response.body, &error);
    if (error.error != QJsonParseError::NoError || !value.isObject()) {
        auto diagnostic = responseDiagnostic(response);
        diagnostic["code"] = "MEDIA_RESPONSE_INVALID_JSON";
        diagnostic["error_status"] = "invalid_response";
        diagnostic["json_parse_error"] = int(error.error);
        const bool uncertain = response.status < 200 || response.status == 408 || response.status >= 500 ||
            (response.status >= 200 && response.status < 300);
        throw ServiceFailure(QString("媒体服务返回 HTTP %1，回执格式无效，原请求已保留").arg(response.status),
            response.status, uncertain, diagnostic);
    }
    return value.object();
}
ProtectedDirector::Response send(Store &store, const QByteArray &method, const QString &path,
        const QByteArray &body, const Cancel &cancel, const ProtectedMedia::Transport &transport,
        const ProtectedDirector::Headers &headers = {}) {
    stopped(cancel);
    const auto response = transport ? transport(method, path, body, headers)
                                    : ProtectedDirector::request(store, method, path, body, cancel, headers);
    stopped(cancel);
    need(response.status < 300 || response.status >= 400, "媒体服务重定向已阻止");
    need(response.body.size() <= 8 * 1024 * 1024, "媒体回执超过传输限制");
    if (response.status == 404 && method == "POST" && path.startsWith(root + "/v2/") &&
        (path.endsWith("/reference/start") || path.endsWith("/reference") || path.endsWith("/quote")) &&
        !QJsonDocument::fromJson(body).object().contains("media_id") &&
        !QJsonDocument::fromJson(response.body).object().contains("code"))
        throw ServiceFailure("本地制作v2媒体服务尚未就绪，请升级服务端后沿当前任务继续", 503, false);
    const bool binaryResult = method == "GET" && response.status >= 200 && response.status < 300 &&
        QRegularExpression("/result(?:/[0-9]+)?$").match(path).hasMatch();
    if (!binaryResult) {
        try { decode(response); }
        catch (ServiceFailure &failure) {
            failure.diagnostic["method"] = QString::fromLatin1(method);
            failure.diagnostic["operation"] = path.section('/', -1);
            const Object privateReceipt{{"method", QString::fromLatin1(method)}, {"path", path},
                {"http_status", response.status}, {"content_type", QString::fromLatin1(response.contentType)},
                {"body_base64", QString::fromLatin1(response.body.toBase64())}};
            try {
                writeBytes(store.root() + "/diagnostics/protected-media/" + digest(privateReceipt) + ".dpapi",
                    Access::protect(json(privateReceipt)));
                failure.diagnostic["private_receipt_saved"] = true;
            } catch (const std::exception &) {
                failure.diagnostic["private_receipt_saved"] = false;
            }
            throw;
        }
    }
    return response;
}
Object jsonResponse(const ProtectedDirector::Response &response) {
    const auto value = decode(response);
    if (response.status >= 400) {
        const bool uncertain = response.status == 408 || response.status >= 500;
        auto diagnostic = responseDiagnostic(response);
        diagnostic["billing"] = value["billing"];
        for (const auto key : {"code", "error_status"}) {
            const auto marker = value[key];
            if (marker.isDouble() || (marker.isString() &&
                    QRegularExpression("^[A-Za-z][A-Za-z0-9_.:-]{0,95}$").match(marker.toString()).hasMatch()))
                diagnostic[key] = Access::publicValue(marker);
        }
        throw ServiceFailure(Access::publicText(value["error"].toString("媒体服务拒绝本次请求")),
                             response.status, uncertain, diagnostic);
    }
    need(response.status >= 200, "媒体服务连接结果待核对");
    return value;
}
void save(Store &store, const Object &job) {
    if (!job["id"].toString().isEmpty()) store.putJob(job);
}
void remember(Store &store, Object &job, const Object &receipt) {
    auto current = job["protected_media_receipt"].toObject();
    for (const auto key : {"status", "request_id", "canvas_id", "job_id", "job", "result", "additional_results", "quote", "quote_hash", "manifest_sha256"})
        if (receipt.contains(key)) current[key] = receipt[key];
    if (receipt["billing"].isObject()) {
        current["billing"] = receipt["billing"];
        job["billing"] = receipt["billing"];
    }
    job["protected_media_receipt"] = current;
    save(store, job);
}
ProtectedDirector::Response pollOriginal(Store &store, const QString &path, const Cancel &cancel,
                                        const ProtectedMedia::Transport &transport, const Progress &progress,
                                        bool retryMissing = false) {
    for (int attempt = 0;; ++attempt) {
        try {
            auto response = send(store, "GET", path, {}, cancel, transport);
            if (attempt == 2 || (response.status > 0 && response.status != 408 && response.status != 429 && response.status < 500 &&
                !(retryMissing && response.status == 404))) return response;
        } catch (const ServiceFailure &error) {
            if (attempt == 2 || (!error.uncertain && error.status != 429)) throw;
        }
        if (attempt == 0 && progress) progress("连接暂时中断，正在核对原媒体任务");
        for (int tick = 0; tick < (attempt + 1) * 5; ++tick) { stopped(cancel); QThread::msleep(100); }
    }
}
QString role(const QString &value) {
    if (value == "geometry") return "composition";
    if (QStringList{"character", "prop", "identity"}.contains(value)) return "subject";
    return QStringList{"general", "subject", "brand", "composition", "style", "color", "material",
        "lighting", "first_frame", "last_frame"}.contains(value) ? value : "general";
}
QString hashFile(const QString &path, const Cancel &cancel);
Object existingReference(Store &store, const Object &prepared, const QString &id, const QString &sha,
        const Cancel &cancel, const ProtectedMedia::Transport &transport) {
    const auto response = jsonResponse(send(store, "POST", apiRoot(prepared) + "/reference",
        json(Object{{"project_id", prepared["project_id"]}, {"media_id", id}, {"sha256", sha}}), cancel, transport));
    const auto remote = response["reference"].toObject();
    need(remote["id"] == id && remote["sha256"] == sha, "账号已有参考的服务回执与本机原件不符");
    return remote;
}
Object tryReference(Store &store, const Object &prepared, const QString &id, const QString &sha,
        const Cancel &cancel, const ProtectedMedia::Transport &transport) {
    try { return existingReference(store, prepared, id, sha, cancel, transport); }
    catch (const ServiceFailure &failure) {
        if (failure.status != 404 && failure.status != 410) throw;
        return {};
    }
}
Object upload(Store &store, Object &job, const Object &prepared, const Object &reference,
        const Cancel &cancel, const ProtectedMedia::Transport &transport) {
    const auto media = reference["media"].toObject();
    const auto id = media["id"].toString();
    const auto medium = store.medium(id, prepared["project_id"].toString());
    const auto localPath = store.mediaPath(id, prepared["project_id"].toString());
    const auto serverId = medium["server_media_id"].toString();
    const auto owner = medium["server_owner_scope"].toString();
    const auto account = store.setting("canvas-session")["account_id"].toString();
    const auto identity = store.setting("canvas-session")["identity_epoch"].toString();
    Object cacheBasis{{"owner", account}, {"project", prepared["project_id"]}, {"sha256", medium["sha256"]}};
    if (version(prepared) == 2) cacheBasis["transport_version"] = 2;
    const auto cacheKey = "protected-media-reference-" + digest(cacheBasis);
    const auto cached = store.setting(cacheKey);
    auto expectedCache = cached;
    const bool cachedReusable = validId(cached["id"].toString()) && cached["sha256"] == medium["sha256"] &&
        cached["server_owner_scope"] == account && cached["project_id"] == prepared["project_id"];
    const bool reusable = validId(serverId) && medium["server_source_sha256"] == medium["sha256"] && (owner.isEmpty() || owner == account) &&
        (version(prepared) == 1 || medium["server_transport_version"] == 2);
    QFile file(localPath);
    need(reusable || cachedReusable || (file.size() > 0 && file.size() <= 20 * 1024 * 1024), "单份参考超过当前服务20MiB传输范围，请保留原件并核对可用线路");
    const auto sha = hashFile(localPath, cancel);
    need(sha == medium["sha256"] && (!media.contains("sha256") || sha == media["sha256"]), "参考文件已变化，请按当前素材重新准备任务");
    auto rememberReference = [&](const Object &remote) {
        need(validId(remote["id"].toString()) && remote["sha256"] == sha, "参考缓存回执与实际原件不符");
        sameIdentity(store, identity);
        auto record = remote;
        record["server_owner_scope"] = account;
        record["identity_epoch"] = identity;
        record["project_id"] = prepared["project_id"];
        if (version(prepared) == 2) record["transport_version"] = 2;
        store.compareSetSetting(cacheKey, expectedCache, record);
        sameIdentity(store, identity);
        return remote;
    };
    QString missing;
    if (cachedReusable) {
        const auto remote = tryReference(store, prepared, cached["id"].toString(), sha, cancel, transport);
        if (!remote.isEmpty()) return rememberReference(remote);
        missing = cached["id"].toString();
        if (store.compareSetSetting(cacheKey, expectedCache, {})) expectedCache = {};
    }
    if (reusable && serverId != missing) {
        const auto remote = tryReference(store, prepared, serverId, sha, cancel, transport);
        if (!remote.isEmpty()) return rememberReference(remote);
    }
    need(file.size() > 0 && file.size() <= 20 * 1024 * 1024, "单份参考超过当前服务20MiB传输范围，请保留原件并核对可用线路");
    need(file.open(QIODevice::ReadOnly), "参考文件无法读取");
    if (medium["kind"] == "image") need(!QImageReader(localPath).read().isNull(), "参考图片无法解码");
    auto uploaded = job["protected_media_uploads"].toObject();
    const auto previous = uploaded[id].toObject();
    if (previous["sha256"] == sha && validId(previous["id"].toString()) && previous["id"] != missing) {
        const auto remote = tryReference(store, prepared, previous["id"].toString(), sha, cancel, transport);
        if (!remote.isEmpty()) return rememberReference(remote);
    }
    if (file.size() > segmentBytes) {
        const Object start{{"project_id", prepared["project_id"]}, {"name", medium["name"]}, {"sha256", sha}, {"size", file.size()}};
        const auto session = jsonResponse(send(store, "POST", apiRoot(prepared) + "/reference/start", json(start), cancel, transport));
        Object remote = session["reference"].toObject();
        if (!session["already_uploaded"].toBool()) {
            const auto canvas = session["canvas_id"].toString(), uploadId = session["upload_id"].toString();
            const auto prefix = version(prepared) == 2 ? apiRoot(prepared) + "/reference/" + uploadId + "/chunks" : "/api/transfer/" + canvas + "/" + uploadId;
            const auto finishPath = version(prepared) == 2 ? apiRoot(prepared) + "/reference/" + uploadId + "/finish" : prefix + "/finish";
            const auto chunks = (file.size() + segmentBytes - 1) / segmentBytes;
            need((version(prepared) == 2 ? !session.contains("canvas_id") : validId(canvas)) && validId(uploadId) && session["chunk_path_prefix"] == prefix &&
                 session["finish_path"] == finishPath && session["chunk_size"].toInteger() == segmentBytes &&
                 session["chunk_count"].toInteger() == chunks, "参考分段上传来源或规格无效");
            for (qint64 index = 0; index < chunks; ++index) {
                stopped(cancel);
                const auto bytes = file.read(segmentBytes);
                need(!bytes.isEmpty(), "参考文件分段读取失败");
                jsonResponse(send(store, "POST", prefix + "/" + QString::number(index), bytes, cancel, transport,
                    {{"Content-Type", "application/octet-stream"}}));
            }
            const auto finished = jsonResponse(send(store, "POST", finishPath, json(Object{}), cancel, transport));
            remote = finished["media"].isObject() ? finished["media"].toObject() : finished;
        }
        need(validId(remote["id"].toString()), "参考分段上传没有返回实际媒体编号");
        remote = existingReference(store, prepared, remote["id"].toString(), sha, cancel, transport);
        uploaded[id] = remote;
        job["protected_media_uploads"] = uploaded;
        save(store, job);
        return rememberReference(remote);
    }
    const auto bytes = file.readAll();
    const Object body{{"project_id", prepared["project_id"]}, {"name", medium["name"]},
        {"sha256", sha}, {"bytes_base64", QString::fromLatin1(bytes.toBase64())}};
    const auto response = jsonResponse(send(store, "POST", apiRoot(prepared) + "/reference", json(body), cancel, transport));
    auto result = response["reference"].toObject();
    need(validId(result["id"].toString()) && result["sha256"] == sha, "上传参考的服务回执与实际文件不符");
    result["sha256"] = sha;
    uploaded[id] = result;
    job["protected_media_uploads"] = uploaded;
    save(store, job);
    return rememberReference(result);
}
QString hashFile(const QString &path, const Cancel &cancel) {
    QFile file(path);
    need(file.open(QIODevice::ReadOnly), "生成文件无法读取");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        stopped(cancel);
        const auto bytes = file.read(1024 * 1024);
        need(!bytes.isEmpty() || file.atEnd(), "生成文件读取失败");
        hash.addData(bytes);
    }
    return QString::fromLatin1(hash.result().toHex());
}
void saveDownload(Store &store, Object &job, const Object &result, int index, const Object &state) {
    auto downloads = job["protected_media_downloads"].toObject();
    downloads[result["media_id"].toString()] = state;
    job["protected_media_downloads"] = downloads;
    if (index == 0) job["protected_media_download"] = state;
    save(store, job);
}
void decodeImage(const QString &file, const Object &result, const Cancel &cancel) {
    if (result["kind"] != "image") return;
    stopped(cancel);
    QImageReader reader(file);
    need(!reader.read().isNull(), "生成的候选图片无法完整解码，原文件与任务已保留");
    stopped(cancel);
}
Object download(Store &store, Object &job, const QString &id, const Object &result, int index, const Cancel &cancel,
        const Progress &progress, const ProtectedMedia::Transport &transport) {
    const auto total = result["size"].toInteger(-1);
    const auto etag = result["etag"].toString();
    const auto path = apiRoot(preparedFor(job)) + "/" + id + "/result" + (index == 0 ? QString() : "/" + QString::number(index));
    const auto folder = store.root() + "/work/protected-media";
    need(QDir().mkpath(folder), "无法创建本机媒体下载目录");
    const auto basename = id + (index == 0 ? QString() : "-" + QString::number(index));
    const auto partial = folder + "/" + basename + ".partial";
    const auto final = folder + "/" + basename + ".media";
    auto state = job["protected_media_downloads"].toObject()[result["media_id"].toString()].toObject();
    if (state.isEmpty() && index == 0) state = job["protected_media_download"].toObject();
    if (state.isEmpty())
        state = {{"media_id", result["media_id"]}, {"etag", etag}, {"size", total}, {"bytes", 0}};
    need(state["media_id"] == result["media_id"] && state["etag"] == etag && state["size"].toInteger() == total,
         "候选结果版本已变化，已有原件和请求编号已保留");
    if (state["complete"].toBool() && QFileInfo::exists(final) && QFileInfo(final).size() == total &&
        hashFile(final, cancel) == state["sha256"]) {
        decodeImage(final, result, cancel);
        return {{"file", final}, {"sha256", state["sha256"]}, {"mime", result["mime"]}, {"kind", result["kind"]},
            {"media_id", result["media_id"]}, {"size", total}, {"request_id", id}, {"candidate_index", index}, {"etag", etag},
            {"preserve_outside_mask_applied", job["protected_media_request"].toObject().contains("mask_media_id") &&
                job["protected_media_request"].toObject()["preserve_outside_mask"].toBool(true)}};
    }
    QFile file(partial);
    need(file.open(QIODevice::ReadWrite), "本机媒体下载文件无法打开");
    qint64 offset = state["bytes"].toInteger();
    if (offset < 0 || offset > total || file.size() < offset) offset = 0;
    need(file.resize(offset) && file.seek(0), "本机媒体下载进度无法恢复");
    QCryptographicHash partialHash(QCryptographicHash::Sha256);
    while (file.pos() < offset) {
        stopped(cancel);
        const auto bytes = file.read(qMin<qint64>(1024 * 1024, offset - file.pos()));
        need(!bytes.isEmpty(), "本机下载片段读取失败");
        partialHash.addData(bytes);
    }
    if (offset > 0 && state["partial_sha256"] != QString::fromLatin1(partialHash.result().toHex())) {
        need(file.resize(0), "损坏的下载片段无法重新准备");
        offset = 0;
        partialHash.reset();
    }
    need(file.seek(offset), "本机媒体下载位置无法恢复");
    while (offset < total) {
        stopped(cancel);
        const auto end = qMin(total - 1, offset + segmentBytes - 1);
        const ProtectedDirector::Headers headers{{"Range", "bytes=" + QByteArray::number(offset) + "-" + QByteArray::number(end)},
            {"If-Match", etag.toUtf8()}, {"Accept", "application/octet-stream"}};
        const auto response = send(store, "GET", path, {}, cancel, transport, headers);
        if (response.status >= 400) jsonResponse(response);
        const auto range = QRegularExpression("^bytes (\\d+)-(\\d+)/(\\d+)$").match(QString::fromLatin1(response.contentRange));
        need(response.status == 206 && range.hasMatch() && range.captured(1).toLongLong() == offset &&
             range.captured(2).toLongLong() == end && range.captured(3).toLongLong() == total &&
             response.body.size() == end - offset + 1 && response.headers.value("etag") == etag.toUtf8() &&
             response.headers.value("content-length").toLongLong() == response.body.size() &&
             response.contentType.split(';').first().trimmed().compare(result["mime"].toString().toLatin1(), Qt::CaseInsensitive) == 0,
             "媒体分段下载的范围、长度、类型或版本不符");
        need(file.write(response.body) == response.body.size() && file.flush(), "本机媒体文件写入失败");
        partialHash.addData(response.body);
        offset = end + 1;
        state["bytes"] = offset;
        state["partial_sha256"] = QString::fromLatin1(partialHash.result().toHex());
        saveDownload(store, job, result, index, state);
        if (progress) progress(QString("正在取回生成结果 · 候选 %1 · %2 / %3 MiB")
            .arg(index + 1).arg(offset / 1048576., 0, 'f', 1).arg(total / 1048576., 0, 'f', 1));
    }
    file.close();
    const auto sha = hashFile(partial, cancel);
    need(!result.contains("sha256") || result["sha256"] == sha, "生成结果校验失败");
    decodeImage(partial, result, cancel);
    if (QFileInfo::exists(final)) need(QFile::remove(final), "本机已有下载结果无法更新");
    need(QFile::rename(partial, final), "生成结果无法完成本机归档");
    state["complete"] = true;
    state["sha256"] = sha;
    saveDownload(store, job, result, index, state);
    return {{"file", final}, {"sha256", sha}, {"mime", result["mime"]}, {"kind", result["kind"]},
        {"media_id", result["media_id"]}, {"size", total}, {"request_id", id}, {"candidate_index", index}, {"etag", etag},
        {"preserve_outside_mask_applied", job["protected_media_request"].toObject().contains("mask_media_id") &&
            job["protected_media_request"].toObject()["preserve_outside_mask"].toBool(true)}};
}
Object downloadCandidates(Store &store, Object &job, const Object &receipt, const Cancel &cancel,
        const Progress &progress, const ProtectedMedia::Transport &transport) {
    const auto id = receipt["request_id"].toString();
    need(!receipt.contains("additional_results") || receipt["additional_results"].isArray(), "附加候选结果列表无效");
    Array supplied{receipt["result"]};
    for (const auto &result : receipt["additional_results"].toArray()) supplied.append(result);
    need(supplied.size() <= 16, "候选结果数量超出当前服务合同，原请求已保留");
    need(supplied.size() == 1 || !job["protected_media_request"].toObject().contains("mask_media_id"),
         "当前蒙版制作合同仅支持单图结果，原请求和候选回执已保留");
    const auto output = job["payload"].toObject()["protected_media"].toObject()["output"].toString();
    Array manifest;
    QSet<QString> ids;
    for (int index = 0; index < supplied.size(); ++index) {
        const auto original = supplied[index].toObject();
        Object result;
        for (const auto key : {"media_id", "size", "mime", "kind", "etag", "result_id"})
            if (original.contains(key)) result[key] = original[key];
        if (original.contains("sha256") && !original["sha256"].isNull()) {
            need(QRegularExpression("^[a-f0-9]{64}$").match(original["sha256"].toString()).hasMatch(), "候选媒体SHA回执无效");
            result["sha256"] = original["sha256"];
        }
        const auto path = apiRoot(preparedFor(job)) + "/" + id + "/result" + (index == 0 ? QString() : "/" + QString::number(index));
        need(original["download_path"] == path || (index == 0 && original["download_path"] == path + "/0"),
             "候选媒体下载来源或顺序无效");
        const auto mediaId = result["media_id"].toString();
        need(validId(mediaId) && !ids.contains(mediaId), "候选媒体编号重复或无效");
        const auto total = result["size"].toInteger(-1);
        need(validId(id) && total > 0 && total <= 9007199254740991LL && result["size"].toDouble() == double(total),
             "候选媒体长度无效");
        need(QRegularExpression("^\"[A-Za-z0-9._:-]{1,160}\"$").match(result["etag"].toString()).hasMatch(), "候选媒体版本回执无效");
        need(result["kind"] == output && result["mime"].toString().startsWith(output + "/"), "候选媒体类型与本次制作不一致");
        ids.insert(mediaId);
        result["download_path"] = path;
        manifest.append(result);
    }
    if (version(preparedFor(job)) == 2) {
        Array basis;
        for (const auto &value : manifest) {
            const auto item = value.toObject();
            need(item["result_id"] == item["media_id"] && item["sha256"].isString(), "临时结果清单缺少实际摘要");
            Object selected; for (const auto key : {"result_id", "sha256", "size", "mime", "kind", "etag"}) selected[key] = item[key];
            basis.append(selected);
        }
        need(receipt["manifest_sha256"] == digest(basis), "临时结果清单摘要不一致");
    }
    const auto previous = job["protected_media_results"].toArray();
    need(previous.isEmpty() || previous == manifest, "同一生成请求的候选集合已变化，已有原件与请求编号已保留");
    job["protected_media_results"] = manifest;
    save(store, job);
    Array items;
    for (int index = 0; index < manifest.size(); ++index) {
        items.append(download(store, job, id, manifest[index].toObject(), index, cancel, progress, transport));
        job["protected_media_candidate_items"] = items;
        save(store, job);
    }
    auto result = items.first().toObject();
    result["items"] = items;
    result["billing"] = job["billing"];
    return result;
}
}

Array ProtectedMedia::cachedCatalog(Store &store) {
    if (LocalDirectorTurn::selected(store)) {
        const auto local = LocalDirectorMedia::catalog(store);
        if (!local.isEmpty()) return local;
    }
    const auto cache = store.setting("desktop-media-catalog");
    const auto identity = store.setting("canvas-session")["identity_epoch"].toString();
    if (identity.isEmpty() || cache["identity_epoch"] != identity) return LocalProviders::localCatalog(store);
    auto cached = cache["models"].toArray();
    for (const auto &item : LocalProviders::localCatalog(store)) cached.append(item);
    return cached;
}

Array ProtectedMedia::catalog(Store &store, const Cancel &cancel, const Transport &transport) {
    if (LocalDirectorTurn::selected(store)) {
        const auto local = LocalDirectorMedia::catalog(store);
        if (!local.isEmpty()) return local;
    }
    const auto identity = store.setting("canvas-session")["identity_epoch"].toString();
    sameIdentity(store, identity);
    const auto previous = store.setting("desktop-media-catalog");
    Object value;
    try {
        value = jsonResponse(send(store, "GET", root + "/catalog", {}, cancel, transport));
        sameIdentity(store, identity);
    } catch (const std::exception &) {
        const auto local = LocalProviders::localCatalog(store);
        if (!local.isEmpty()) return local;
        throw;
    }
    need(value["models"].isArray(), "媒体模型目录无效");
    Array models;
    for (const auto &item : value["models"].toArray()) {
        const auto original = item.toObject();
        Object model;
        for (const auto key : {"id", "name", "output", "family", "model_family", "default_for", "presets", "formats",
                               "seconds", "max_references", "capabilities", "price", "configured"})
            if (original.contains(key)) model[key] = original[key];
        for (const auto key : {"availability", "availability_reason", "unavailable_reason"})
            if (original[key].isString()) model[key] = Access::publicText(original[key].toString()).left(1000);
        need(!model["id"].toString().isEmpty() && QStringList{"image", "video"}.contains(model["output"].toString()), "媒体目录条目无效");
        models.append(model);
    }
    for (const auto &item : LocalProviders::localCatalog(store)) models.append(item);
    store.compareSetSetting("desktop-media-catalog", previous,
        {{"models", models}, {"at", nowSeconds()}, {"identity_epoch", identity}});
    sameIdentity(store, identity);
    return models;
}

Object ProtectedMedia::prepare(const QString &project, const Object &plan, const QString &modelId, int transportVersion) {
    const bool video = plan["media_type"] == "video" || plan["purpose"] == "video";
    const bool standalone = (plan["source"] == "manual_canvas" || plan["source"] == "standalone_canvas") &&
        plan["canvas"].toBool() && plan["shot_ids"].toArray().isEmpty();
    auto prompt = plan["prompt"].toString();
    // ZZDH's H3 image endpoint rejects prompts above roughly 1000 characters
    // with a generic HTTP 400 even though the provider contract advertises
    // a higher limit. Keep the character/pose/style head of the authored prompt.
    if (!video && prompt.size() > 900) prompt = prompt.left(900);
    Object result{{"request_id", QUuid::createUuid().toString(QUuid::Id128)}, {"project_id", project},
        {"target_id", plan["target_id"]}, {"source", standalone ? "manual_canvas" : "director"}, {"output", video ? "video" : "image"},
        {"model_id", modelId}, {"prompt", prompt}, {"preset", plan["preset"]}, {"format", "provider"},
        {"mode", plan["mode"].toString("auto")}, {"local_references", plan["references"].toArray()}};
    need(!project.isEmpty() && !modelId.isEmpty() && !plan["prompt"].toString().trimmed().isEmpty(), "媒体制作输入尚未准备完整");
    need(transportVersion == 1 || transportVersion == 2, "媒体传输协议版本无效");
    if (transportVersion == 2) result["transport_version"] = 2;
    if (video) {
        const auto duration = plan["generation_seconds"].toDouble(plan["duration"].toDouble());
        need(duration > 0 && duration <= 120 && duration == std::floor(duration), "视频生成时长需为支持范围内的整数");
        result["seconds"] = int(duration);
        const auto selection = plan["video_model_selection"].toObject();
        result["video_selection"] = Object{{"family", selection["family"]}, {"selection_id", selection["selection_id"]}};
        if (plan.contains("protected_rule_proof")) result["model_rule_proof"] = plan["protected_rule_proof"];
    }
    if (!plan["mask"].toObject().isEmpty()) {
        need(!video && plan["references"].toArray().size() == 1, "局部重绘需要一张原图与PNG蒙版");
        result["local_mask"] = plan["mask"];
        result["preserve_outside_mask"] = plan["preserve_outside_mask"].toBool(true);
    }
    for (const auto key : {"currency", "max_amount_micros", "pricing_version", "quote_version"})
        if (plan.contains(key)) result[key] = plan[key];
    return result;
}

Object ProtectedMedia::archivedResult(Store &store, Object &job, const Cancel &cancel) {
    if (version(preparedFor(job)) != 2) return {};
    const auto delivery = job.value("protected_media_local_delivery").toObject();
    if (delivery.isEmpty()) return {};
    need(delivery["request_id"] == preparedFor(job)["request_id"] &&
         delivery["manifest_sha256"] == job["protected_media_receipt"].toObject()["manifest_sha256"] &&
         delivery["full_decode_verified"] == true, "本机交付记录与原请求依据不符");
    bool valid = !delivery["items"].toArray().isEmpty();
    for (const auto &value : delivery["items"].toArray()) {
        const auto item = value.toObject();
        try {
            const auto source = store.medium(item["source_media_id"].toString(), job["project"].toString());
            const auto delivered = store.medium(item["local_media_id"].toString(), job["project"].toString());
            valid &= source["sha256"] == item["sha256"] && delivered["sha256"] == item["local_sha256"] &&
                hashFile(store.mediaPath(source["id"].toString(), job["project"].toString()), cancel) == item["sha256"] &&
                hashFile(store.mediaPath(delivered["id"].toString(), job["project"].toString()), cancel) == item["local_sha256"];
        } catch (const Failure &) {
            if (cancel && cancel->load()) throw;
            valid = false;
        }
    }
    if (!valid) {
        job["protected_media_local_delivery_warning"] = "已归档本机文件缺失或发生变化，原服务缓存需沿原任务核对，禁止重新生成";
        auto retrieved = job.value("retrieved_media").toObject();
        for (const auto &value : delivery["items"].toArray()) retrieved.remove(value.toObject()["result_id"].toString());
        job["retrieved_media"] = retrieved; save(store, job); return {};
    }
    return delivery["result"].toObject();
}

void ProtectedMedia::recordLocalDelivery(Store &store, Object &job, const Object &result, const Cancel &cancel) {
    if (version(preparedFor(job)) != 2) return;
    const auto manifest = job["protected_media_results"].toArray();
    need(!manifest.isEmpty() && manifest.size() == result["media"].toArray().size(), "本次候选尚未完整归档，不能确认清理临时结果");
    Array items;
    for (const auto &value : manifest) {
        const auto remote = value.toObject();
        const auto mapping = job["retrieved_media"].toObject().value(remote["media_id"].toString()).toObject();
        const auto local = store.medium(mapping["media_id"].toString(), job["project"].toString());
        const auto source = store.medium(local["source_media_id"].toString(local["id"].toString()), job["project"].toString());
        need(source["sha256"] == remote["sha256"] && hashFile(store.mediaPath(source["id"].toString(), job["project"].toString()), cancel) == remote["sha256"],
             "临时结果与本机归档原件SHA不符");
        items.append(Object{{"result_id", remote["result_id"]}, {"sha256", remote["sha256"]}, {"size", remote["size"]},
            {"source_media_id", source["id"]}, {"local_media_id", local["id"]}, {"local_sha256", local["sha256"]}});
    }
    job["result"] = result;
    job["protected_media_local_delivery"] = Object{{"schema", "local-media-delivery/1"}, {"request_id", preparedFor(job)["request_id"]},
        {"manifest_sha256", job["protected_media_receipt"].toObject()["manifest_sha256"]}, {"items", items},
        {"full_decode_verified", true}, {"result", result}};
    job["protected_media_ack_pending"] = true;
    save(store, job);
}

void ProtectedMedia::acknowledge(Store &store, Object &job, const Cancel &cancel, const Transport &transport) {
    if (version(preparedFor(job)) != 2 || !job.value("protected_media_ack_pending").toBool()) return;
    try {
        need(!archivedResult(store, job, cancel).isEmpty(), "临时结果尚未通过完整本机归档核对");
        const auto session = store.setting("canvas-session");
        need(session["account_id"] == job["protected_media_account_id"], "临时结果属于原账号，清理确认待核");
        if (session["identity_epoch"] != job.value("protected_media_identity_epoch") &&
            job.value("protected_media_recovery_requested").toBool()) {
            job["protected_media_identity_epoch"] = session["identity_epoch"];
            save(store, job);
        }
        sameIdentity(store, job["protected_media_identity_epoch"].toString());
        const auto delivery = job["protected_media_local_delivery"].toObject();
        Array items;
        for (const auto &value : delivery["items"].toArray()) {
            const auto item = value.toObject(); items.append(Object{{"result_id", item["result_id"]}, {"sha256", item["sha256"]}, {"size", item["size"]}});
        }
        const Object body{{"manifest_sha256", delivery["manifest_sha256"]}, {"items", items}};
        job["protected_media_ack_request"] = body; save(store, job);
        const auto receipt = jsonResponse(send(store, "POST", apiRoot(preparedFor(job)) + "/" + delivery["request_id"].toString() + "/ack", json(body), cancel, transport));
        sameIdentity(store, job["protected_media_identity_epoch"].toString());
        need(receipt["request_id"] == delivery["request_id"] && receipt["manifest_sha256"] == delivery["manifest_sha256"], "临时清理确认与原交付不符");
        for (const auto &value : items) {
            bool acknowledged = false;
            for (const auto &entry : receipt["acknowledged"].toArray())
                if (entry.toObject()["result_id"] == value.toObject()["result_id"] && entry.toObject()["acknowledged"] == true) acknowledged = true;
            need(acknowledged, "临时结果逐项清理确认尚未完整，已归档成果保持可用");
        }
        job["protected_media_ack_receipt"] = receipt; job["protected_media_ack_pending"] = false;
        job.remove("protected_media_ack_error");
    } catch (const std::exception &error) {
        job["protected_media_ack_pending"] = true;
        job["protected_media_ack_error"] = Access::publicText(QString::fromUtf8(error.what()));
    }
    save(store, job);
}

Object ProtectedMedia::run(Store &store, Object &job, const Cancel &cancel, const Progress &progress,
        const Transport &transport, const std::function<void()> &beforeSubmit) {
    const auto prepared = job["payload"].toObject()["protected_media"].toObject();
    if (prepared.value("model_id").toString().startsWith("local:"))
        return LocalMedia::run(store, job, cancel, progress);
    const auto endpoint = apiRoot(prepared);
    const auto id = prepared["request_id"].toString();
    need(validId(id) && prepared["project_id"] == job["project"], "媒体请求缺少稳定编号或项目依据");
    const auto session = store.setting("canvas-session");
    auto identity = job["protected_media_identity_epoch"].toString();
    auto owner = job["protected_media_account_id"].toString();
    if (identity.isEmpty()) {
        need(!job["protected_media_attempted"].toBool() && !job["submitted"].toBool(),
             "旧媒体任务的原账号身份尚未绑定，请先核对原任务");
        identity = prepared["identity_epoch"].toString(session["identity_epoch"].toString());
        owner = prepared["account_id"].toString(session["account_id"].toString());
        need(!owner.isEmpty(), "请先完成账号会话验证，再执行媒体任务");
        job["protected_media_identity_epoch"] = identity;
        job["protected_media_account_id"] = owner;
        save(store, job);
    }
    if (session["identity_epoch"] != identity && job["protected_media_recovery_requested"].toBool() &&
        !owner.isEmpty() && session["account_id"] == owner) {
        identity = session["identity_epoch"].toString();
        job["protected_media_identity_epoch"] = identity;
        save(store, job);
    }
    sameIdentity(store, identity);
    if (owner.isEmpty() || store.setting("canvas-session")["account_id"] != owner)
        throw ServiceFailure("原媒体任务所属账号尚未验证，请登录原账号后恢复", 409, false);
    const Transport boundTransport = [&](const QByteArray &method, const QString &path,
            const QByteArray &body, const ProtectedDirector::Headers &headers) {
        sameIdentity(store, identity);
        const auto response = transport ? transport(method, path, body, headers)
                                        : ProtectedDirector::request(store, method, path, body, cancel, headers);
        if (response.status != 401) sameIdentity(store, identity);
        return response;
    };
    auto request = job["protected_media_request"].toObject();
    if (request.isEmpty()) {
        VideoSubmission::authorizeRequest(store, job);
        need(!prepared.contains("max_credits") && !prepared.contains("price_version"),
             "旧费用快照需要按当前API原价重新排产");
        request = prepared;
        request.remove("local_references");
        request.remove("currency");
        request.remove("max_amount_micros");
        request.remove("pricing_version");
        request.remove("quote_version");
        request.remove("identity_epoch");
        request.remove("account_id");
        request.remove("local_mask");
        request.remove("transport_version");
        bool wanReferences = request["video_selection"].toObject()["family"] == "wan3";
        for (const auto &value : cachedCatalog(store)) {
            const auto model = value.toObject();
            if (model["id"] == request["model_id"] && (model["family"] == "wan3" || model["model_family"] == "wan3"))
                wanReferences = true;
        }
        Array references;
        for (const auto &item : prepared["local_references"].toArray()) {
            if (progress) progress("正在上传本次生成的实际参考素材");
            const auto reference = item.toObject();
            const auto remote = upload(store, job, prepared, reference, cancel, boundTransport);
            Object binding{{"media_id", remote["id"]}, {"role", role(reference["role"].toString())}};
            if (wanReferences) {
                const auto actual = store.medium(reference["media"].toObject()["id"].toString(), prepared["project_id"].toString());
                if (actual["kind"] == "video" || actual["kind"] == "audio") {
                    const QUrl source(actual["source_url"].toString(), QUrl::StrictMode);
                    if (version(prepared) == 1 && source.isValid() && source.scheme() == "https" && !source.host().isEmpty() && source.userInfo().isEmpty())
                        binding["source_url"] = actual["source_url"];
                    const auto duration = actual["duration"].toDouble();
                    if (actual["duration"].isDouble() && std::isfinite(duration) && duration > 0) binding["duration"] = duration;
                }
            }
            references.append(binding);
        }
        request["references"] = references;
        if (prepared.contains("local_mask")) {
            const auto mask = prepared["local_mask"].toObject();
            const auto reference = prepared["local_references"].toArray().first().toObject()["media"].toObject();
            need(mask["mime"] == "image/png" && mask["width"] == reference["width"] && mask["height"] == reference["height"],
                 "局部重绘的PNG蒙版需与原图像素尺寸一致");
            request["mask_media_id"] = upload(store, job, prepared, {{"media", mask}}, cancel, boundTransport)["id"];
        }
        if (request["output"] == "video" && request["source"] != "manual_canvas" && !request.contains("model_rule_proof"))
            request["model_rule_proof"] = job["protected_rule_proof"];
        const auto quoteResponse = send(store, "POST", endpoint + "/quote", json(request), cancel, boundTransport);
        if (version(prepared) == 2 && quoteResponse.status == 404 && decode(quoteResponse)["code"].isNull())
            throw ServiceFailure("本地制作v2媒体服务尚未就绪，请升级服务端后沿当前任务继续", 503, false);
        const auto quote = jsonResponse(quoteResponse);
        remember(store, job, quote);
        const auto price = quote["quote"].toObject();
        const auto currency = price["currency"].toString();
        const auto amount = price["estimated_amount_micros"];
        const bool pendingPrice = price["price_pending"].toBool() && price["currency"].isNull() && amount.isNull();
        const bool estimate = QStringList{"CNY", "USD"}.contains(currency) && nonnegativeInteger(amount) &&
            QRegularExpression("^[a-f0-9]{64}$").match(price["pricing_version"].toString()).hasMatch();
        need(quote["request_id"] == id && price["version"] == 1 &&
             !quote["quote_hash"].toString().isEmpty() && (pendingPrice || estimate), "媒体准备回执不完整");
        VideoSubmission::authorizeRequest(store, job);
        request["quote_version"] = price["version"];
        request["quote_hash"] = quote["quote_hash"];
        if (pendingPrice) {
            request["price_pending"] = true;
        } else {
            request["currency"] = currency;
            request["max_amount_micros"] = amount;
        }
        job["protected_media_request"] = request;
        save(store, job);
    }
    need(request["request_id"] == id && request["project_id"] == prepared["project_id"], "媒体原请求依据不匹配");
    Object receipt;
    const bool restoring = job["protected_media_attempted"].toBool();
    if (restoring) {
        const auto saved = job["protected_media_receipt"].toObject();
        const bool accepted = saved["request_id"] == id && !saved["status"].toString().isEmpty();
        const auto response = pollOriginal(store, endpoint + "/" + id, cancel, boundTransport, progress, accepted);
        if (response.status == 404 && accepted)
            throw ServiceFailure("暂时查不到已受理的原媒体任务，已保留原编号", 202, true,
                {{"code", "ACCEPTED_MEDIA_RECEIPT_UNAVAILABLE"}, {"billing", job["billing"]}});
        if (response.status != 404) receipt = jsonResponse(response);
    }
    if (receipt.isEmpty()) {
        stopped(cancel);
        currentMoneyRequest(request);
        if (beforeSubmit) beforeSubmit();
        VideoSubmission::authorizeRequest(store, job);
        job["submitted"] = true;
        job["external_id"] = id;
        job["protected_media_attempted"] = true;
        save(store, job);
        if (progress) progress("正在提交媒体任务");
        const auto response = send(store, "POST", endpoint + "/submit", json(request), cancel, boundTransport);
        if (response.status >= 400 && response.status < 500 && response.status != 408) {
            const auto rejected = decode(response);
            remember(store, job, rejected);
            job["submitted"] = false;
            save(store, job);
        }
        receipt = jsonResponse(response);
    }
    QElapsedTimer deadline;
    deadline.start();
    QElapsedTimer preparingRetry;
    preparingRetry.start();
    bool reclaimPreparing = restoring;
    bool recoveringError = false;
    for (;;) {
        stopped(cancel);
        need(receipt["request_id"] == id, "媒体服务返回了其他请求的结果");
        remember(store, job, receipt);
        const auto status = receipt["status"].toString();
        if (status == "completed") return downloadCandidates(store, job, receipt, cancel, progress, boundTransport);
        if (status == "error") {
            if (!job.value("protected_media_recovery_requested").toBool()) {
                if (hasFinalFailure(job))
                    throw ServiceFailure(failureMessage(job), 422, false,
                        {{"code", "MEDIA_GENERATION_FAILED"}, {"billing", job["billing"]}});
                throw ServiceFailure("媒体任务未能完成归档，已保留原结果供恢复", 202, true, {{"billing", job["billing"]}});
            }
            // Explicit recovery may ingest an already-paid sealed result; never re-submit generation.
            recoveringError = true;
            job.remove("protected_media_recovery_requested");
            save(store, job);
            Object body;
            if (!job["protected_media_remote_id"].toString().isEmpty()) body["remote_id"] = job["protected_media_remote_id"];
            receipt = jsonResponse(send(store, "POST", endpoint + "/" + id + "/recover", json(body), cancel, boundTransport));
            continue;
        }
        if (!recoveringError && status == "preparing" && receipt["job_id"].toString().isEmpty() &&
            (reclaimPreparing || preparingRetry.elapsed() >= 120000)) {
            currentMoneyRequest(request);
            if (beforeSubmit) beforeSubmit();
            VideoSubmission::authorizeRequest(store, job);
            receipt = jsonResponse(send(store, "POST", endpoint + "/submit", json(request), cancel, boundTransport));
            preparingRetry.restart();
            reclaimPreparing = false;
            continue;
        }
        if (QStringList{"uncertain", "interrupted"}.contains(status)) {
            if (!job["protected_media_recovery_requested"].toBool())
                throw ServiceFailure("媒体任务需要沿原编号恢复查询，当前结果待核对", 202, true, {{"billing", job["billing"]}});
            Object body;
            if (!job["protected_media_remote_id"].toString().isEmpty()) body["remote_id"] = job["protected_media_remote_id"];
            receipt = jsonResponse(send(store, "POST", endpoint + "/" + id + "/recover", json(body), cancel, boundTransport));
            job.remove("protected_media_recovery_requested");
            save(store, job);
            continue;
        }
        need(QStringList{"queued", "running", "preparing"}.contains(status), "媒体任务状态无效，原请求编号已保留");
        if (deadline.elapsed() >= 1800000) throw ServiceFailure("媒体等待超过本轮时限，原任务可继续恢复", 202, true);
        if (progress) progress(status == "queued" ? "媒体任务已排队" : "媒体任务正在处理");
        if (!transport) for (int index = 0; index < 20; ++index) { stopped(cancel); QThread::msleep(50); }
        receipt = jsonResponse(pollOriginal(store, endpoint + "/" + id, cancel, boundTransport, progress, true));
    }
}

bool ProtectedMedia::hasFinalFailure(const Object &job) {
    const auto request = preparedFor(job)["request_id"].toString();
    const auto receipt = job["protected_media_receipt"].toObject();
    const auto state = receipt["job"].toObject();
    return validId(request) && receipt["request_id"] == request && receipt["status"] == "error" &&
        !state["provider_completed"].toBool() && !state["space_blocked"].toBool() &&
        receipt["result"].toObject().isEmpty();
}

QString ProtectedMedia::failureMessage(const Object &job) {
    const auto billing = job["billing"].toObject();
    if (billing["state"] == "released" && billing["reserved_amount_micros"].toDouble(-1) == 0)
        return "媒体生成失败，原任务已结束，费用预留已释放。";
    if (billing["reserved_amount_micros"].toDouble() > 0)
        return "媒体生成失败，原任务已结束，预留费用仍在核对。";
    return "媒体生成失败，原任务已结束。费用状态见费用明细。";
}

Object ProtectedMedia::cancel(Store &store, Object &job, const Cancel &cancel, const Transport &transport) {
    const auto id = job["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
    need(validId(id), "媒体任务编号无效");
    const auto identity = job["protected_media_identity_epoch"].toString();
    sameIdentity(store, identity);
    const auto receipt = jsonResponse(send(store, "POST", apiRoot(preparedFor(job)) + "/" + id + "/cancel", json(Object{}), cancel, transport));
    sameIdentity(store, identity);
    remember(store, job, receipt);
    return receipt;
}


