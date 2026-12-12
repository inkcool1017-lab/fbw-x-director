#include "media-protocol.h"
#include "local-director-media.h"
#include "access.h"
#include "canvas-providers.h"
#include "local-production-grant.h"
#include <cmath>

namespace LocalDirectorMedia {
namespace {
constexpr auto settingsKey = "local-director-media";
constexpr auto vendorOriginSha256 = "3234d7bbb649beeebeceb5319ffcd7e58c3b09f758bbcaf8a0785aa5ad0f242a";
constexpr auto generationPath = "/v8/videos/generations";
void need(bool check, const QString &message) { if (!check) throw Failure(message); }
void running(const Cancel &cancel) { need(!cancel || !cancel->load(), "制作已暂停，原任务状态已保留"); }
QString sha256(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
bool validTaskId(const QString &id) {
    return QRegularExpression("^[a-zA-Z0-9][a-zA-Z0-9_.:-]{0,199}$").match(id).hasMatch();
}

Object session(Store &store) {
    const auto value = store.setting("canvas-session");
    need(!value["account_id"].toString().isEmpty() && !value["identity_epoch"].toString().isEmpty(),
         "请先登录绑定制作工具的账号");
    return value;
}

bool validRoute(const Object &model) {
    const auto protocol = MediaProtocol::canonical(model["protocol"].toString());
    const auto credential = model["credential"].toString();
    const auto origin = model["base_url"].toString();
    const bool validOrigin = sha256(origin.toUtf8()) == vendorOriginSha256 ||
        (Access::offlineTest() && origin == "https://media.example.invalid");
    return QRegularExpression("^[a-zA-Z0-9_-]{1,80}$").match(model["id"].toString()).hasMatch()
        && !model["name"].toString().trimmed().isEmpty() && model["name"].toString().size() <= 100
        && validOrigin && !credential.isEmpty() && credential.size() <= 4096
        && !credential.contains(QRegularExpression("[\\x00-\\x20\\x7f]"))
        && !model["presets"].toArray().isEmpty() && model["formats"].toArray().contains("provider")
        && ((protocol == "gateway-image" && model["output"] == "image")
            || (protocol == "gateway-video" && model["output"] == "video" && model["family"] == "wan3" && model["model"] == "wan3.0"));
}

Object route(Store &store, const QString &id) {
    need(Access::developmentBuild() || Access::offlineTest(), "历史直连任务请核对原订单，勿重复提交");
    const auto owner = session(store).value("account_id");
    const auto grant = LocalProductionGrant::active(store);
    const auto profile = grant.isEmpty() ? store.setting(settingsKey) :
        Object{{"account_id", grant["account_id"]}, {"models", grant["media"]}};
    need(owner == profile["account_id"], "当前账号尚未配置直连媒体工具");
    for (const auto &entry : profile["models"].toArray()) {
        const auto candidate = entry.toObject();
        if (candidate["id"] == id && validRoute(candidate)) return candidate;
    }
    throw Failure("当前制作线路没有对应的本机凭据与规格");
}

QString profileBasis(const Object &model) {
    auto publicProfile = model;
    publicProfile.remove("credential");
    publicProfile.remove("price");
    return digest(publicProfile);
}

QJsonValue estimate(const Object &model, const Object &prepared) {
    const auto pricing = model["price"].toObject();
    if (!QStringList{"CNY", "USD"}.contains(pricing.value("currency").toString())) return {};
    QJsonValue amount;
    for (const auto &value : pricing["prices"].toArray()) {
        const auto line = value.toObject();
        if (line["preset"] != prepared["preset"] || line["seconds"].toInt() != prepared["seconds"].toInt()) continue;
        const auto quote = line["estimated_amount_micros"];
        const double number = quote.toDouble(-1);
        if (!quote.isDouble() || number < 0 || number > 9007199254740991. || std::floor(number) != number ||
            (amount.isDouble() && amount != quote)) return {};
        amount = quote;
    }
    return amount;
}

Object parse(const QByteArray &data) {
    const auto parsed = QJsonDocument::fromJson(data);
    need(parsed.isObject(), "供应商没有返回可核对的原任务回执");
    return parsed.object();
}

Array references(Store &store, const QString &project, const Array &items) {
    Array result;
    qsizetype bytes = 0;
    for (const auto &value : items) {
        const auto expected = value.toObject()["media"].toObject();
        const auto id = expected["id"].toString();
        const auto actual = store.medium(id, project);
        need(actual["kind"] == "image" && actual["sha256"] == expected["sha256"], "本机绑定的参考图已改变");
        const auto path = store.mediaPath(id, project);
        const auto size = QFileInfo(path).size();
        bytes += size;
        need(size > 0 && size <= 16 * 1024 * 1024 && bytes <= 64 * 1024 * 1024, "直连参考图大小超过供应商限制");
        const auto content = readBytes(path);
        need(sha256(content) == expected["sha256"], "生成前核对发现参考图已修改");
        const auto mime = QMimeDatabase().mimeTypeForData(content).name();
        need(QStringList{"image/png", "image/jpeg", "image/webp"}.contains(mime), "直连参考素材必须是 PNG、JPEG 或 WebP");
        result.append(Object{{"mime", mime}, {"bytes", QString::fromLatin1(content.toBase64())}});
    }
    return result;
}

Object wanResult(const Object &response, const QString &previousId) {
    const auto code = response["code"];
    if (!code.isUndefined() && code != 0 && code != 200 && code != "0" && code != "200" &&
        code.toString().compare("success", Qt::CaseInsensitive) != 0) {
        const int status = code.toInt(code.toString().toInt());
        const bool definitive = status >= 400 && status < 500 && status != 408 && status != 409;
        throw ServiceFailure(status == 402 ? "视频供应商余额不足，原请求未受理" : "视频供应商未返回可核对的回执",
                             status, !definitive);
    }
    const auto data = response["data"].isObject() ? response["data"].toObject() : response;
    need(!data["error"].isObject() && !data["error"].isString() && data["success"] != false,
         "供应商没有返回可核对的原任务回执");
    const auto id = data["task_id"].toString(data["id"].toString(previousId));
    need(validTaskId(id) && (previousId.isEmpty() || previousId == id), "Wan3 回执与原任务号不匹配");
    const auto status = data["status"].toString().toUpper();
    if (QStringList{"FAILURE", "FAILED", "ERROR", "CANCELLED", "CANCELED"}.contains(status))
        return {{"id", id}, {"status", "failed"}};
    if (QStringList{"SUCCESS", "SUCCEEDED", "COMPLETED"}.contains(status)) {
        const auto url = data["url"].toString(data["metadata"].toObject()["url"].toString());
        if (!url.isEmpty()) return {{"id", id}, {"status", "completed"}, {"url", url}};
    }
    const auto progress = data["progress"];
    auto progressText = progress.toString();
    if (progressText.endsWith('%')) progressText.chop(1);
    bool parsed = false;
    const auto percent = progress.isDouble() ? progress.toDouble() : progressText.toDouble(&parsed);
    Object result{{"id", id}, {"status", "pending"}};
    if (progress.isDouble() || parsed) result["progress"] = int(qBound(0.0, percent, 99.0));
    return result;
}

void pause(int ms, const Cancel &cancel) {
    for (int elapsed = 0; elapsed < ms; elapsed += 50) {
        running(cancel);
        QThread::msleep(50);
    }
}
}

Array catalog(Store &store) {
    if (!Access::developmentBuild() && !Access::offlineTest()) return {};
    const auto grant = LocalProductionGrant::active(store);
    const auto profile = grant.isEmpty() ? store.setting(settingsKey) :
        Object{{"account_id", grant["account_id"]}, {"models", grant["media"]}};
    const auto account = store.setting("canvas-session");
    if (account["account_id"].toString().isEmpty() || account["identity_epoch"].toString().isEmpty() ||
        profile["account_id"] != account["account_id"]) return {};
    Array result;
    for (const auto &entry : profile["models"].toArray()) {
        const auto model = entry.toObject();
        if (!validRoute(model)) continue;
        Object item{{"configured", true}};
        for (const auto field : {"id", "name", "output", "family", "default_for", "presets", "formats", "seconds", "max_references", "capabilities", "price"})
            if (model.contains(field)) item[field] = Access::publicValue(model[field]);
        result.append(item);
    }
    return result;
}

void validateProfiles(const Array &models) {
    need(!models.isEmpty() && models.size() <= 12, "本机媒体配置应包含一至十二条线路");
    QSet<QString> ids;
    for (const auto &entry : models) {
        const auto model = entry.toObject();
        const auto id = model["id"].toString();
        need(validRoute(model) && !ids.contains(id), "本机媒体线路、模型或凭据无效");
        ids.insert(id);
    }
}

void configure(Store &store, const Array &models) {
    need(Access::developerTools(), "媒体直连配置需要已核验的开发权限");
    validateProfiles(models);
    const auto account = session(store);
    const auto previous = store.setting(settingsKey);
    need(store.compareSetSetting(settingsKey, previous, {{"account_id", account["account_id"]}, {"models", models}},
        [&] { return store.setting("canvas-session") == account; }), "账号或媒体配置已更新，请重新核对选中的配置");
}

bool isLocal(const Object &job) { return job["payload"].toObject()["local_media"].isObject(); }

Object binding(Store &store, const QString &id) {
    if (catalog(store).isEmpty()) return {};
    const auto model = route(store, id);
    return {{"owner", session(store)["account_id"]}, {"route", id}, {"profile_basis", profileBasis(model)}};
}

Array run(Store &store, Object &job, const Cancel &cancel, const Progress &progress, const Wire &wire) {
    need(!wire || Access::offlineTest(), "模拟媒体线路仅用于离线验收");
    const auto payload = job["payload"].toObject(), bound = payload["local_media"].toObject();
    const auto plan = payload["plan"].toObject(), prepared = payload["protected_media"].toObject();
    const auto pid = job["project"].toString(), requestId = prepared["request_id"].toString();
    const auto id = bound["route"].toString();
    const auto owner = bound["owner"];
    const auto sameOwner = [&] { need(session(store)["account_id"] == owner, "原素材任务属于另一账号"); };
    sameOwner();
    const auto routeModel = route(store, id);
    need(bound["profile_basis"] == profileBasis(routeModel) && plan["model_route"] == id &&
         prepared["model_id"] == id && prepared["project_id"] == pid &&
         QRegularExpression("^[a-f0-9]{32}$").match(requestId).hasMatch(), "本机模型线路已改变，原任务已保留");
    const bool video = routeModel["output"] == "video";
    const auto origin = routeModel["base_url"].toString();
    need(prepared["output"] == routeModel["output"] && plan["mask"].toObject().isEmpty(), "本机媒体类型或蒙版不支持");
    const auto send = [&](const QUrl &url, const QByteArray &body, bool authenticated) {
        running(cancel);
        sameOwner();
        const auto credential = authenticated ? routeModel["credential"].toString().toUtf8() : QByteArray{};
        return wire ? wire(url, body, authenticated) : httpRequest(url, body, credential, cancel, {},
            authenticated ? "application/json" : "application/octet-stream", body.isNull() ? 60000 : 180000,
            body.isNull() ? QByteArray{} : requestId.toUtf8());
    };
    auto supplier = job["provider_result"].toObject();
    if (supplier.isEmpty() && job["external_id"].toString().isEmpty()) {
        need(!job["submitted"].toBool(), "原提交受理情况待核对，已保留原请求编号");
        const auto amount = estimate(routeModel, prepared);
        if (video) {
            const auto mode = prepared["mode"].toString();
            const auto refs = prepared["local_references"].toArray();
            need(mode == "auto" || mode.isEmpty() || (mode == "text" && refs.isEmpty()) ||
                 (mode == "reference" && !refs.isEmpty()), "当前 Wan3 直连支持文生视频与图片参考生视频");
            for (const auto &ref : refs) {
                const auto item = ref.toObject();
                const auto role = item["role"];
                const auto roles = item["roles"].toArray();
                need(role != "first_frame" && role != "last_frame" && !roles.contains("first_frame") && !roles.contains("last_frame"),
                     "停用首尾帧续接，请使用角色或场景参考图");
            }
        }
        const auto refs = references(store, pid, prepared["local_references"].toArray());
        const Object data{{"preset", prepared["preset"]}, {"seconds", prepared["seconds"]}, {"output_format", "provider"}};
        const auto spec = CanvasProviders::prepare(routeModel, {{"type", prepared["output"]}, {"data", data}},
            prepared["local_references"].toArray(), prepared["prompt"].toString());
        const auto request = CanvasProviders::request(routeModel, spec, refs);
        sameOwner();
        running(cancel);
        job["protected_media_account_id"] = owner;
        job["submission_id"] = requestId;
        job["submitted"] = true;
        job["billing"] = Object{{"schema", "desktop-api-cost/1"},
                {"state", "uncertain"}, {"settlement", "pending_provider_receipt"},
                {"estimated_amount_micros", amount}, {"model_name", routeModel["name"]},
                {"currency", routeModel.value("price").toObject().value("currency")},
                {"credential_owner", "user"}, {"ledger_ref", requestId}};
        store.putJob(job);
        progress(video ? "正在直连提交视频" : "正在直连提交资产图");
        try {
            const auto response = parse(send(QUrl(origin + request["path"].toString()), json(request["body"]), true));
            supplier = video ? wanResult(response, {}) : CanvasProviders::interpret(routeModel, response);
        } catch (const ServiceFailure &error) {
            if (!error.uncertain && QList<int>{400, 401, 402, 403, 404, 422, 429}.contains(error.status)) {
                job["submitted"] = false;
                auto bill = job["billing"].toObject();
                if (!bill.isEmpty()) {
                    bill["settlement"] = "not_dispatched";
                    bill["state"] = "released";
                    job["billing"] = bill;
                }
                store.putJob(job);
            }
            throw;
        }
        if (video) job["external_id"] = supplier["id"];
        job["provider_result"] = supplier;
        job["protected_media_receipt"] = Object{{"request_id", requestId},
            {"status", video ? (supplier["status"] == "failed" ? QJsonValue("error") : supplier["status"]) : QJsonValue("completed")},
            {"job", Object{{"state", video ? supplier["status"] : QJsonValue("completed")}}}};
        store.putJob(job);
    }
    if (video) {
        const auto remote = job["external_id"].toString();
        need(validTaskId(remote), "缺少可查询的原 Wan3 任务号");
        const QUrl statusUrl(origin + generationPath + "/" + remote);
        QElapsedTimer time;
        time.start();
        int failures = 0;
        while (supplier["status"] != "completed" && supplier["status"] != "failed") {
            need(time.elapsed() < 30 * 60 * 1000, "供应商仍在处理，原任务号已保留");
            try { supplier = wanResult(parse(send(statusUrl, {}, true)), remote); failures = 0; }
            catch (const ServiceFailure &error) {
                if (error.status != 0 && error.status != 408 && error.status != 429 && error.status < 500) throw;
                ++failures;
            }
            job["provider_result"] = supplier;
            job["protected_media_receipt"] = Object{{"request_id", requestId},
                {"status", supplier["status"] == "failed" ? QJsonValue("error") : supplier["status"]},
                {"job", Object{{"state", supplier["status"]}}}};
            store.putJob(job);
            if (supplier["status"] == "completed" || supplier["status"] == "failed") break;
            if (failures > 0) progress("供应商查询暂时中断，正在恢复原任务");
            else if (supplier["progress"].isDouble()) progress(QString("供应商正在生成 · %1%").arg(supplier["progress"].toInt()));
            else progress("供应商正在生成，保留原任务号");
            if (!wire) pause(qMin(30000, 2000 + failures * 2000), cancel);
        }
        if (supplier["status"] == "failed")
            throw ServiceFailure("供应商已确认原视频任务失败", 400, false, {{"code", "LOCAL_MEDIA_PROVIDER_FAILED"}});
    }
    auto outputs = supplier["results"].toArray();
    if (outputs.isEmpty()) outputs.append(supplier);
    Array expected;
    for (qsizetype index = 0; index < outputs.size(); ++index)
        expected.append(Object{{"media_id", requestId + "-" + QString::number(index)}});
    job["protected_media_results"] = expected;
    store.putJob(job);
    Array result;
    for (qsizetype index = 0; index < outputs.size(); ++index) {
        const auto item = outputs.at(index).toObject();
        const auto candidateId = requestId + "-" + QString::number(index);
        const auto path = QDir(store.root()).filePath("work/direct-" + candidateId + (video ? ".mp4" : ".png"));
        auto saved = job["protected_media_candidate_items"].toArray();
        Object previous;
        for (const auto &candidate : saved) if (candidate.toObject()["media_id"] == candidateId) previous = candidate.toObject();
        if (!previous.isEmpty() && previous["file"] == path && QFileInfo::exists(path) &&
            sha256(readBytes(path)) == previous["sha256"]) {
            result.append(previous);
            continue;
        }
        progress("正在取回原任务的媒体文件");
        QByteArray bytes;
        if (item["base64"].isString())
            bytes = QByteArray::fromBase64(item["base64"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        else {
            const auto download = [&](const QString &address) {
                const QUrl url(address, QUrl::StrictMode);
                need(url.isValid() && url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty(),
                     "供应商结果缺少可验证的下载地址");
                return send(url, {}, false);
            };
            try { bytes = download(item["url"].toString()); }
            catch (const ServiceFailure &error) {
                if (!video || (error.status != 403 && error.status != 404)) throw;
                const auto task = job["external_id"].toString();
                const auto refreshed = wanResult(parse(send(QUrl(origin + generationPath + "/" + task), {}, true)), task);
                need(refreshed["status"] == "completed", "等待供应商更新原任务的下载地址");
                job["provider_result"] = refreshed;
                store.putJob(job);
                bytes = download(refreshed["url"].toString());
            }
        }
        need(!bytes.isEmpty(), "供应商返回了空媒体文件");
        const Object candidate{{"media_id", candidateId}, {"candidate_index", index}, {"file", path}, {"sha256", sha256(bytes)}};
        if (!previous.isEmpty()) need(previous["sha256"] == candidate["sha256"], "供应商返回的原候选内容已变化");
        writeBytes(path, bytes);
        if (previous.isEmpty()) {
            saved.append(candidate);
            job["protected_media_candidate_items"] = saved;
        }
        auto downloads = job["protected_media_downloads"].toObject();
        downloads[candidateId] = Object{{"media_id", candidateId}, {"complete", true}, {"size", bytes.size()},
            {"sha256", candidate["sha256"]}};
        job["protected_media_downloads"] = downloads;
        store.putJob(job);
        result.append(candidate);
    }
    return result;
}
}
