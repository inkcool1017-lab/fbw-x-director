#include "native-protected-media.h"
#include "access.h"
#include "video-submission.h"
#include "canvas.h"
#include "local-director-media.h"
#include <QtGui/QImage>

namespace {
void need(bool condition, const QString &message) { if (!condition) throw Failure(message); }
QString checksum(const QByteArray &bytes) { return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()); }
QMap<QString, QString> &referenceRegistry() { static QMap<QString, QString> references; return references; }
Object object(const QByteArray &bytes) { return QJsonDocument::fromJson(bytes).object(); }
ProtectedDirector::Response answer(const Object &body, int status = 200) {
    ProtectedDirector::Response result;
    result.status = status;
    result.body = json(body);
    result.contentType = "application/json";
    return result;
}
template<typename Function> void rejected(Function function) {
    bool failed = false;
    try { function(); } catch (const std::exception &) { failed = true; }
    need(failed, "应被拒绝的媒体输入被接受");
}
}

Array protectedMediaTests(const QString &appRoot, const QString &skillRoot) {
    Q_UNUSED(skillRoot);
    referenceRegistry().clear();
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    QTemporaryDir temporary;
    Store store(temporary.path() + "/production");
    store.setSetting("canvas-session", {{"identity_epoch", "fixture-identity-a"}, {"account_id", "fixture-account-a"}});
    const auto project = store.create("受保护媒体隔离协议");
    const auto pid = project["id"].toString();
    const auto imageFile = temporary.path() + "/reference.png";
    QImage pixels(64, 48, QImage::Format_RGBA8888);
    pixels.fill(QColor("#345678"));
    pixels.setPixelColor(17, 23, QColor("#12ab56"));
    need(pixels.save(imageFile), "无法创建隔离像素参考");
    const auto medium = store.ingest(pid, imageFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 48}});
    const Object plan{{"target_id", "manual_video"}, {"purpose", "canvas"}, {"media_type", "video"},
        {"canvas", true}, {"source", "manual_canvas"}, {"shot_ids", Array{}}, {"prompt", "单纯的本地协议测试图案"},
        {"duration", 6}, {"preset", "test-320"}, {"mode", "reference"},
        {"references", Array{Object{{"role", "geometry"}, {"media", medium}}}}};
    QByteArray video;
    test("受保护媒体测试创建可完整解码且超过单段长度的本地视频", [&] {
        const auto videoFile = temporary.path() + "/result.avi";
        QProcess process;
        process.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-f", "lavfi", "-i", "testsrc=size=320x180:rate=5",
            "-t", "6", "-c:v", "rawvideo", "-pix_fmt", "bgr24", "-an", "-y", videoFile});
        need(process.waitForFinished(30000) && process.exitCode() == 0, "本地测试视频未创建");
        video = readBytes(videoFile);
        need(video.size() > 4 * 1024 * 1024, "测试视频没有覆盖分段下载");
    });
    struct Network {
        QByteArray bytes;
        QString id;
        QString etag = "\"media-fixture-version\"";
        QString output = "video";
        QString expectedFirstRole = "composition";
        QString reusedChecksum;
        QString uploadedChecksum;
        QByteArray uploadedBytes;
        int chunkPosts = 0;
        int uploads = 0, quotes = 0, submissions = 0, downloads = 0;
        int reusedReferences = 0, inlineUploads = 0;
        QVector<qint64> offsets;
        QVector<QByteArray> additional;
        QVector<int> candidateDownloads;
        Object submitted;
        int transportVersion = 1, acknowledgements = 0;
        bool expired = false, invalidManifest = false, ackUnknown = false, deferredCost = false;
        QString endpoint() const { return transportVersion == 2 ? "/api/desktop/media/v2" : "/api/desktop/media"; }
        bool wrongRange = false, wrongOrigin = false, uncertainSubmit = false, provideHash = true;
        Object descriptor(int index) const {
            const auto data = index == 0 ? bytes : additional[index - 1];
            Object result{{"media_id", index == 0 ? QString(32, 'c') : QString::number(index).rightJustified(32, '0')},
                {"size", data.size()}, {"mime", output == "image" ? "image/png" : "video/x-msvideo"},
                {"kind", output}, {"etag", index == 0 ? etag : QString("\"candidate-%1\"").arg(index)},
                {"download_path", wrongOrigin ? "https://foreign.example/result" :
                    endpoint() + "/" + id + "/result" + (index == 0 ? QString() : "/" + QString::number(index))}};
            if (provideHash) result["sha256"] = checksum(data);
            if (transportVersion == 2) result["result_id"] = result.value("media_id");
            return result;
        }
        Object receipt() const {
            Object result{{"request_id", id}, {"status", "completed"}, {"job_id", QString(32, 'd')},
                {"billing", Object{{"schema", "desktop-api-cost/1"}, {"scope", "task"}, {"ledger_ref", "fixture-ledger"},
                    {"currency", "CNY"}, {"credential_owner", "publisher"}, {"estimated_amount_micros", 150000},
                    {"reserved_amount_micros", 150000}, {"usage_cost_micros", 150000}, {"actual_charge_micros", QJsonValue()},
                    {"released_amount_micros", 0}, {"refund_amount_micros", QJsonValue()},
                    {"settlement", "pending_reconciliation"}, {"state", "metered"},
                    {"usage", Object{{"credits_consumed", 50}}},
                    {"price_source", Object{{"label", "fixture-provider-price"}, {"version", QString(64, 'a')}, {"fetched_at", 1}}}}},
                {"result", descriptor(0)}};
            if (!additional.isEmpty()) {
                Array candidates;
                for (int index = 0; index < additional.size(); ++index) candidates.append(descriptor(index + 1));
                result["additional_results"] = candidates;
            }
            if (transportVersion == 2) {
                Array manifest;
                for (int index = 0; index <= additional.size(); ++index) {
                    const auto item = descriptor(index); Object selected;
                    for (const auto key : {"result_id", "sha256", "size", "mime", "kind", "etag"}) selected[key] = item[key];
                    manifest.append(selected);
                }
                result["manifest_sha256"] = invalidManifest ? QString(64, '0') : digest(manifest);
            }
            return result;
        }
        ProtectedDirector::Response operator()(const QByteArray &method, const QString &path,
                const QByteArray &body, const ProtectedDirector::Headers &headers) {
            const auto input = object(body);
            if (transportVersion == 2) {
                need(path.startsWith(endpoint() + "/"), "v2请求回退到旧媒体或个人上传路径");
                need(!input.contains("canvas_id") && !input.contains("nodes") && !input.contains("edges") && !input.contains("transport_version"), "v2发送了本机画布或协议内部字段");
            }
            if (path.endsWith("/reference/start")) {
                uploadedChecksum = input["sha256"].toString();
                const auto size = input["size"].toInteger();
                const auto prefix = transportVersion == 2 ? endpoint() + "/reference/" + QString(32, 'f') + "/chunks" : "/api/transfer/" + QString(32, 'b') + "/" + QString(32, 'f');
                Object start{{"upload_id", QString(32, 'f')},
                    {"chunk_size", 4 * 1024 * 1024}, {"chunk_count", (size + 4 * 1024 * 1024 - 1) / (4 * 1024 * 1024)},
                    {"chunk_path_prefix", prefix}, {"finish_path", transportVersion == 2 ? endpoint() + "/reference/" + QString(32, 'f') + "/finish" : prefix + "/finish"}};
                if (transportVersion == 1) start["canvas_id"] = QString(32, 'b');
                return answer(start, 201);
            }
            if (path.startsWith("/api/transfer/") || (transportVersion == 2 && path.contains("/reference/") && !path.endsWith("/start"))) {
                if (path.endsWith("/finish")) {
                    need(checksum(uploadedBytes) == uploadedChecksum, "分块上传改变了实际参考内容");
                    referenceRegistry()[QString(32, 'f')] = uploadedChecksum;
                    return answer({{"id", QString(32, 'f')}, {"kind", "image"}}, 201);
                }
                need(headers.value("Content-Type") == "application/octet-stream" && body.size() <= 4 * 1024 * 1024, "分块没有上传真实二进制或长度超限");
                ++chunkPosts;
                uploadedBytes += body;
                return answer({{"received", true}});
            }
            if (path.endsWith("/ack")) {
                ++acknowledgements;
                need(transportVersion == 2 && input["manifest_sha256"] == receipt()["manifest_sha256"] &&
                    input["items"].toArray().size() == additional.size() + 1, "ACK没有绑定全部已归档实际候选");
                if (ackUnknown) throw ServiceFailure("ACK回执丢失", 0, true);
                Array acknowledged;
                for (const auto &item : input["items"].toArray()) acknowledged.append(Object{{"result_id", item.toObject()["result_id"]}, {"acknowledged", true}});
                return answer({{"request_id", id}, {"manifest_sha256", receipt()["manifest_sha256"]}, {"acknowledged", acknowledged}});
            }
            if (path.endsWith("/reference")) {
                ++uploads;
                if (input.contains("media_id")) {
                    ++reusedReferences;
                    const auto sha = reusedChecksum.isEmpty() ? referenceRegistry().value(input["media_id"].toString(), uploadedChecksum) : reusedChecksum;
                    need(!input.contains("bytes_base64") && !sha.isEmpty(), "已有参考被重复上传或缺少原件依据");
                    if (!reusedChecksum.isEmpty()) referenceRegistry()[input["media_id"].toString()] = reusedChecksum;
                    return answer({{"reference", Object{{"id", input["media_id"]}, {"sha256", sha}, {"kind", "image"}}}});
                }
                ++inlineUploads;
                const auto image = QByteArray::fromBase64(input["bytes_base64"].toString().toLatin1());
                need(checksum(image) == input["sha256"] && QImage::fromData(image).pixelColor(17, 23) == QColor("#12ab56"), "没有上传真实参考像素");
                referenceRegistry()[checksum(image).left(32)] = checksum(image);
                return answer({{"reference", Object{{"id", checksum(image).left(32)}, {"sha256", input["sha256"]}, {"kind", "image"}}}}, 201);
            }
            if (path.endsWith("/quote")) {
                ++quotes;
                id = input["request_id"].toString();
                need(input["source"] == "manual_canvas" && input["references"].toArray().first().toObject()["role"] == expectedFirstRole, "参考职责或手动来源没有保留");
                if (input.contains("mask_media_id")) need(input["mask_media_id"] != input["references"].toArray().first().toObject()["media_id"] &&
                    input["preserve_outside_mask"].toBool(), "真实蒙版没有独立绑定");
                if (deferredCost) return answer({{"request_id", id}, {"quote_hash", "server-signed-fixture"},
                    {"quote", Object{{"currency", QJsonValue()}, {"estimated_amount_micros", QJsonValue()},
                        {"version", 1}, {"price_pending", true}}}});
                return answer({{"request_id", id}, {"quote_hash", "server-signed-fixture"},
                    {"quote", Object{{"currency", "CNY"}, {"estimated_amount_micros", 150000}, {"version", 1},
                        {"pricing_version", QString(64, 'a')}, {"credential_owner", "publisher"}, {"quantity", 1}, {"unit", "request"}}}});
            }
            if (path.endsWith("/submit")) {
                ++submissions;
                submitted = input;
                const bool priceFacts = deferredCost ? input["price_pending"].toBool() && !input.contains("max_amount_micros") :
                    input["currency"] == "CNY" && input["max_amount_micros"] == 150000;
                need(input["quote_hash"] == "server-signed-fixture" && input["quote_version"] == 1 && priceFacts &&
                     !input.contains("max_credits"), "实际提交的费用记录字段错误");
                if (uncertainSubmit) throw ServiceFailure("mock response lost", 0, true);
                return answer(receipt(), 202);
            }
            const auto candidate = QRegularExpression("/result(?:/(\\d+))?$").match(path);
            if (candidate.hasMatch()) {
                if (expired) return answer({{"code", "DESKTOP_TRANSFER_EXPIRED"}, {"error", "临时结果已过期，原任务与账本保留，无需重新生成"}, {"regenerate", false}}, 410);
                const int index = candidate.captured(1).isEmpty() ? 0 : candidate.captured(1).toInt();
                need(index >= 0 && index <= additional.size(), "下载了服务未提供的候选");
                const auto data = index == 0 ? bytes : additional[index - 1];
                const auto candidateEtag = descriptor(index)["etag"].toString();
                ++downloads;
                candidateDownloads.append(index);
                need(method == "GET" && headers.value("If-Match") == candidateEtag.toUtf8(), "下载未绑定原结果版本");
                const auto range = QRegularExpression("^bytes=(\\d+)-(\\d+)$").match(QString::fromLatin1(headers.value("Range")));
                need(range.hasMatch(), "下载缺少明确范围");
                const auto start = range.captured(1).toLongLong(), end = range.captured(2).toLongLong();
                need(end - start + 1 <= 4 * 1024 * 1024, "下载超过单段限制");
                offsets.append(start);
                ProtectedDirector::Response response;
                response.status = 206;
                response.body = data.mid(start, end - start + 1);
                response.contentRange = "bytes " + QByteArray::number(wrongRange ? start + 1 : start) + "-" + QByteArray::number(end) + "/" + QByteArray::number(data.size());
                response.contentType = output == "image" ? "image/png" : "video/x-msvideo";
                response.headers = {{"etag", candidateEtag.toUtf8()}, {"content-length", QByteArray::number(response.body.size())}};
                return response;
            }
            if (path.endsWith("/cancel")) { auto result = receipt(); result["status"] = "interrupted"; return answer(result); }
            return answer(receipt());
        }
    };
    int targetSequence = 0;
    // Every new mock video follows the real native proposal/presentation/human-consent path.
    // No test-only production bypass: all catalog rows and media references live in this temporary Store.
    auto enqueueFixture = [&](const QString &projectId, const QString &kind, Object payload) {
        auto prepared = payload.value("protected_media").toObject();
        if (prepared.value("output") == "video") {
            const auto input = payload.value("plan").toObject();
            const auto target = prepared.value("target_id").toString(), route = prepared.value("model_id").toString();
            auto state = store.canvas(projectId); auto document = state.value("document").toObject();
            if (document.isEmpty()) document = CanvasCore::fresh("临时媒体协议费用范围");
            auto nodes = document.value("nodes").toArray();
            nodes.append(Object{{"id", target}, {"type", "video"}, {"x", 0}, {"y", 0}, {"data", Object{
                {"text", "临时原生范围，不访问供应商"}, {"provider_model", route}, {"preset", prepared.value("preset")}, {"seconds", prepared.value("seconds")}}}});
            document["nodes"] = nodes;
            store.saveCanvas(projectId, state.value("revision").toInt(), {{"document", document}, {"local_media", state.value("local_media").toObject()}});
            Array exactReferences;
            for (const auto &v : prepared.value("local_references").toArray()) {
                const auto actual = store.medium(v.toObject()["media"].toObject()["id"].toString(), projectId);
                if (actual["kind"] == "video" || actual["kind"] == "audio") exactReferences.append(Object{
                    {"kind", actual["kind"]}, {"sha256", actual["sha256"]}, {"duration", actual["duration"]}, {"estimated_amount_micros", 0}});
            }
            auto cache = store.setting("desktop-media-catalog"); auto models = cache.value("models").toArray(); Array retained;
            for (const auto &v : models) if (v.toObject()["id"] != route) retained.append(v);
            const Object mockRow{{"preset", prepared.value("preset")}, {"seconds", prepared.value("seconds")}, {"estimated_amount_micros", 150000}};
            const Object mockPrice{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')},
                {"reference_image_amount_micros", 0}, {"reference_quotes", exactReferences}, {"prices", Array{mockRow}}};
            retained.append(Object{{"id", route}, {"name", "Mock native video"},
                {"family", input.value("video_model_selection").toObject().value("family").toString("wan3")}, 
                {"output", "video"}, {"configured", true}, {"price", mockPrice}});
            cache["models"] = retained; cache["identity_epoch"] = store.setting("canvas-session")["identity_epoch"]; store.setSetting("desktop-media-catalog", cache);
            VideoSubmission::propose(store, projectId, Array{target}, "本机mock单条视频，准确目录估算上限0.15元");
            VideoSubmission::markPresented(store, projectId, VideoSubmission::proposals(store, projectId));
            VideoSubmission::consume(store, projectId, "可以，提交吧", uid("mock_native_user"));
            if (!prepared.contains("pricing_version")) prepared["pricing_version"] = QString(64, 'a');
            payload["protected_media"] = prepared;
        }
        return store.enqueue(projectId, kind, payload);
    };
    auto job = [&] {
        auto input = plan;
        input["target_id"] = QString("manual_video_%1").arg(++targetSequence);
        return enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-video", 1)}});
    };
    auto imageJob = [&] {
        auto input = plan;
        input["target_id"] = QString("manual_image_%1").arg(++targetSequence);
        input["media_type"] = "image";
        return enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-image", 1)}});
    };
    QImage otherPixels = pixels;
    otherPixels.setPixelColor(5, 5, QColor("#fa8213"));
    QByteArray otherImage;
    QBuffer otherBuffer(&otherImage);
    need(otherBuffer.open(QIODevice::WriteOnly) && otherPixels.save(&otherBuffer, "PNG"), "无法准备不同像素的候选图片");
    otherBuffer.close();
    test("标准媒体目录缓存只保留公开描述且读取缓存零网络", [&] {
        int calls = 0;
        const auto result = ProtectedMedia::catalog(store, {}, [&](const QByteArray &, const QString &, const QByteArray &, const ProtectedDirector::Headers &) {
            ++calls;
            return answer({{"models", Array{Object{{"id", "mock-video"}, {"name", "Video"}, {"output", "video"},
                {"base_url", "private"}, {"credential", "private"}, {"configured", true}, {"availability", "permission_unverified"},
                {"availability_reason", "等待实际受理确认 https://private.invalid/endpoint"},
                {"price", Object{{"currency", "CNY"}, {"estimated_amount_micros", 150000}, {"pricing_version", QString(64, 'a')}}}},
                Object{{"id", "permission-missing"}, {"output", "video"}, {"configured", false},
                    {"availability", "configured_permission_missing"}, {"unavailable_reason", "当前凭据尚未开通此模型线路"},
                    {"availability_reason", Object{{"credential", "private-object-sentinel"}}}}}}});
        });
        const auto unverified = result.first().toObject(), missing = result.last().toObject();
        need(calls == 1 && !unverified.contains("credential") && !unverified.contains("base_url") && ProtectedMedia::cachedCatalog(store) == result, "公开目录或缓存不符");
        need(unverified["availability"] == "permission_unverified" && unverified["configured"] == true &&
            unverified["availability_reason"].toString().contains("等待实际受理确认") && !json(result).contains("private.invalid") &&
            missing["availability"] == "configured_permission_missing" && missing["configured"] == false &&
            missing["unavailable_reason"] == "当前凭据尚未开通此模型线路" && !missing.contains("availability_reason") &&
            !json(result).contains("private-object-sentinel"), "权限未知被提升为可生成、不可用状态丢失或透传了私有状态结构");
    });
    test("本机导演可沿普通账号使用受保护媒体目录，无须另配媒体凭据", [&] {
        Store isolated(temporary.path() + "/local-director-shared-media");
        isolated.setSetting("canvas-session", {{"identity_epoch", "local-director-fixture"}, {"account_id", "shared-owner"}});
        isolated.setSetting("local-director", {{"enabled", true}, {"account_id", "shared-owner"}});
        const Array models{Object{{"id", "shared-video"}, {"output", "video"}, {"configured", true}}};
        int calls = 0;
        const auto catalog = ProtectedMedia::catalog(isolated, {},
            [&](const QByteArray &method, const QString &path, const QByteArray &, const ProtectedDirector::Headers &) {
                need(method == "GET" && path == "/api/desktop/media/catalog", "媒体目录读取用了其他服务路径");
                ++calls;
                return answer({{"models", models}});
            });
        need(calls == 1 && catalog == models && ProtectedMedia::cachedCatalog(isolated) == models &&
             LocalDirectorMedia::binding(isolated, "shared-video").isEmpty(),
             "本机导演将共享媒体误绑定到本机供应商");
    });
    test("Wan首尾帧实际上传请求保留两帧角色和媒体顺序", [&] {
        const auto tailFile = temporary.path() + "/tail-frame.png";
        writeBytes(tailFile, otherImage);
        const auto tail = store.ingest(pid, tailFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 48}});
        auto input = plan;
        input["target_id"] = "ordered_frames"; input["mode"] = "image";
        input["references"] = Array{Object{{"role", "first_frame"}, {"media", tail}}, Object{{"role", "last_frame"}, {"media", medium}}};
        auto item = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-video", 1)}});
        Network network{video}; network.expectedFirstRole = "first_frame";
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        const auto refs = network.submitted["references"].toArray();
        need(refs.size() == 2 && refs[0].toObject()["role"] == "first_frame" && refs[1].toObject()["role"] == "last_frame" &&
            refs[0].toObject()["media_id"] == checksum(otherImage).left(32) &&
            refs[1].toObject()["media_id"] == medium["sha256"].toString().left(32), "实际提交请求更改了首尾帧角色或图片顺序");
    });
    test("实际参考像素上传及视频Range下载保留原任务与真实账单", [&] {
        auto item = job(); Network network{video};
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.uploads == 1 && network.submissions == 1 && network.downloads == 2 && readBytes(result["file"].toString()) == video, "参考或分段视频未完整回收");
        const auto billing = item["billing"].toObject();
        need(item["submitted"].toBool() && result["sha256"] == checksum(video) &&
             billing["actual_charge_micros"].isNull() && billing["refund_amount_micros"].isNull() &&
             billing["usage"].toObject()["credits_consumed"] == 50 && billing["currency"] == "CNY" &&
             billing["usage_cost_micros"] == 150000, "任务或API费用状态被错误转换");
        QProcess decodeVideo;
        decodeVideo.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-i", result["file"].toString(), "-f", "null", "-"});
        need(decodeVideo.waitForFinished(30000) && decodeVideo.exitCode() == 0, "下载后的视频未通过完整解码");
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == 1 && network.downloads == 2, "再次恢复重复生成或重复下载");
    });
    test("响应丢失后使用相同请求键查询且不重复提交", [&] {
        auto item = job(); Network network{video}; network.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        const auto savedRequest = item["protected_media_request"].toObject();
        need(item["submitted"].toBool() && !item["external_id"].toString().isEmpty(), "不确定提交未保存原号");
        network.uncertainSubmit = false;
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == 1 && network.quotes == 1 && item["protected_media_request"] == savedRequest, "恢复改变请求或重复收费提交");
    });
    test("已付费error仅显式恢复沿原key取回一次且绝不重新提交", [&] {
        for (const int transportVersion : {1, 2}) for (const auto &outcome : QStringList{"completed", "error", "preparing", "http_error"}) {
            auto item = imageJob();
            if (transportVersion == 2) {
                auto payload = item["payload"].toObject(), prepared = payload["protected_media"].toObject();
                prepared["transport_version"] = 2; payload["protected_media"] = prepared; item["payload"] = payload;
            }
            Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = transportVersion;
            const auto originalId = item["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
            const auto taskPath = network.endpoint() + "/" + originalId;
            int recoveries = 0, queries = 0;
            QStringList operations;
            auto failedReceipt = [&] {
                auto receipt = network.receipt(); receipt["status"] = "error"; receipt.remove("result");
                return receipt;
            };
            auto transport = [&](const QByteArray &method, const QString &path, const QByteArray &body,
                    const ProtectedDirector::Headers &headers) {
                operations.append(QString::fromLatin1(method) + " " + path);
                if (path == taskPath + "/recover") {
                    ++recoveries;
                    need(method == "POST" && recoveries == 1 && queries >= 2 &&
                        object(body) == Object{{"remote_id", "paid-provider-fixture"}}, "恢复未先查原key、重复调用或改变原服务商任务依据");
                    need(!item.contains("protected_media_recovery_requested") &&
                        !store.job(item["id"].toString()).contains("protected_media_recovery_requested"), "恢复授权没有在请求前消费并落盘");
                    if (outcome == "http_error") return answer({{"error", "sealed result still unavailable"}}, 422);
                    if (outcome == "error") return answer(failedReceipt());
                    auto receipt = network.receipt();
                    if (outcome == "preparing") { receipt["status"] = "preparing"; receipt.remove("job_id"); receipt.remove("result"); }
                    return answer(receipt);
                }
                if (method == "GET" && path == taskPath) {
                    ++queries;
                    return answer(recoveries == 0 || outcome == "error" || outcome == "http_error" ? failedReceipt() : network.receipt());
                }
                const auto response = network(method, path, body, headers);
                return path == network.endpoint() + "/submit" ? answer(failedReceipt(), 202) : response;
            };
            rejected([&] { ProtectedMedia::run(store, item, {}, {}, transport); });
            const auto originalRequest = item["protected_media_request"].toObject();
            const QJsonValue originalQuote = item["protected_media_receipt"].toObject()["quote"];
            need(recoveries == 0 && queries == 0 && network.submissions == 1 && network.downloads == 0 &&
                item["protected_media_receipt"].toObject()["status"] == "error", "首次提交error自动恢复或丢失失败回执");
            rejected([&] { ProtectedMedia::run(store, item, {}, {}, transport); });
            need(queries == 1 && recoveries == 0 && network.submissions == 1, "无显式授权的error触发恢复或重新提交");
            item["protected_media_remote_id"] = "paid-provider-fixture";
            item["protected_media_recovery_requested"] = true; store.putJob(item);
            operations.clear();
            if (outcome == "error" || outcome == "http_error") {
                bool caught = false;
                try { ProtectedMedia::run(store, item, {}, {}, transport); }
                catch (const ServiceFailure &failure) { caught = failure.status == 422 && !failure.uncertain; }
                need(caught && operations == QStringList{"GET " + taskPath, "POST " + taskPath + "/recover"} && network.downloads == 0,
                    "恢复仍error未立即失败或循环查询恢复");
                rejected([&] { ProtectedMedia::run(store, item, {}, {}, transport); });
                need(recoveries == 1, "失败恢复消费后再次执行仍自动调用recover");
            } else {
                const auto result = ProtectedMedia::run(store, item, {}, {}, transport);
                need(operations.size() >= 3 && operations[0] == "GET " + taskPath && operations[1] == "POST " + taskPath + "/recover" &&
                    readBytes(result["file"].toString()) == network.bytes && !QImage(result["file"].toString()).isNull() &&
                    result["request_id"] == originalId && network.downloads == 1, "显式恢复没有先查原key并下载可解码原结果");
            }
            const auto persisted = store.job(item["id"].toString());
            need(recoveries == 1 && network.submissions == 1 && network.quotes == 1 && network.id == originalId &&
                item["external_id"] == originalId && item["protected_media_request"] == originalRequest &&
                persisted["protected_media_request"] == originalRequest && item["protected_media_receipt"].toObject()["quote"] == originalQuote &&
                !item.contains("protected_media_recovery_requested") && !persisted.contains("protected_media_recovery_requested"),
                "显式恢复更换原ID报价、重复收费提交或未持久化消费授权");
        }
    });
    test("同账号已生成的大参考按原件SHA复用而不重复上传像素", [&] {
        QImage large(1600, 1200, QImage::Format_RGBA8888);
        quint32 random = 1234567;
        for (int y = 0; y < large.height(); ++y) {
            auto row = reinterpret_cast<quint32 *>(large.scanLine(y));
            for (int x = 0; x < large.width(); ++x) {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                row[x] = random | 0xff000000;
            }
        }
        const auto path = temporary.path() + "/large-reference.png";
        need(large.save(path), "大参考测试文件无法保存");
        const auto data = readBytes(path);
        const auto sha = checksum(data);
        need(data.size() > 4 * 1024 * 1024, "大参考测试没有覆盖上传边界");
        const auto remoteImage = store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"},
            {"width", large.width()}, {"height", large.height()}, {"server_media_id", QString(32, 'e')}, {"server_source_sha256", sha}});
        auto input = plan;
        input["target_id"] = "large_remote_reference";
        input["references"] = Array{Object{{"role", "geometry"}, {"media", remoteImage}}};
        auto item = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-video", 1)}});
        Network network{video}; network.reusedChecksum = sha;
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.uploads == 1 && network.submitted["references"].toArray().first().toObject()["media_id"] == QString(32, 'e'), "大参考未复用原账号媒体");
        large.setPixelColor(0, 0, QColor("#123456"));
        const auto secondPath = temporary.path() + "/new-large-reference.png";
        need(large.save(secondPath), "新大参考测试无法保存");
        const auto fresh = store.ingest(pid, secondPath, {{"kind", "image"}, {"mime", "image/png"},
            {"width", large.width()}, {"height", large.height()}});
        input["target_id"] = "large_binary_reference";
        input["references"] = Array{Object{{"role", "geometry"}, {"media", fresh}}};
        auto chunked = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-video", 1)}});
        Network binary{video};
        ProtectedMedia::run(store, chunked, {}, {}, std::ref(binary));
        need(binary.chunkPosts == 2 && binary.uploadedBytes == readBytes(secondPath), "分块上传未保留大图原件字节");
    });
    test("服务器参考按账号归属复用且仅明确丢失时回传本机原件", [&] {
        const auto sha = checksum(readBytes(imageFile));
        const auto identity = store.setting("canvas-session");
        auto referenceJob = [&](const QString &owner) {
            Object metadata{{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 48},
                {"server_media_id", QString(32, 'e')}, {"server_source_sha256", sha}};
            if (!owner.isEmpty()) metadata["server_owner_scope"] = owner;
            const auto reference = store.ingest(pid, imageFile, metadata);
            auto input = plan;
            input["media_type"] = "image";
            input["target_id"] = QString("scoped_reference_%1").arg(++targetSequence);
            input["references"] = Array{Object{{"role", "geometry"}, {"media", reference}}};
            return enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-image", 1)}});
        };
        auto own = referenceJob(identity["account_id"].toString());
        Network ownNetwork{readBytes(imageFile)}; ownNetwork.output = "image"; ownNetwork.reusedChecksum = sha;
        ProtectedMedia::run(store, own, {}, {}, std::ref(ownNetwork));
        need(ownNetwork.reusedReferences == 1 && ownNetwork.inlineUploads == 0, "同账号原件没有免重复上传");
        store.setSetting("canvas-session", {{"identity_epoch", "fixture-new-reference-owner"}, {"account_id", "fixture-other-reference-owner"}});
        auto imported = referenceJob(identity["account_id"].toString());
        Network importedNetwork{readBytes(imageFile)}; importedNetwork.output = "image";
        ProtectedMedia::run(store, imported, {}, {}, std::ref(importedNetwork));
        need(importedNetwork.reusedReferences == 0 && importedNetwork.inlineUploads == 1,
             "新账号探测了其他账号参考或没有上传本机原件");
        const auto otherCacheKey = "protected-media-reference-" + digest(Object{{"owner", "fixture-other-reference-owner"}, {"project", pid}, {"sha256", sha}});
        need(!store.setting(otherCacheKey)["id"].toString().isEmpty(), "新账号成功上传后未持久化按SHA隔离的参考缓存");
        store.setSetting("canvas-session", {{"identity_epoch", "fixture-other-owner-relogin"}, {"account_id", "fixture-other-reference-owner"}});
        auto subsequent = referenceJob(identity["account_id"].toString());
        Network subsequentNetwork{readBytes(imageFile)}; subsequentNetwork.output = "image";
        ProtectedMedia::run(store, subsequent, {}, {}, std::ref(subsequentNetwork));
        need(subsequentNetwork.reusedReferences == 1 && subsequentNetwork.inlineUploads == 0,
             QString("导入原件在新账号的后续任务重复上传了像素 · remote=%1 inline=%2")
                .arg(subsequentNetwork.reusedReferences).arg(subsequentNetwork.inlineUploads));
        const auto sourceId = imported["payload"].toObject()["plan"].toObject()["references"].toArray().first().toObject()["media"].toObject()["id"].toString();
        need(store.medium(sourceId, pid)["server_owner_scope"] == identity["account_id"] &&
             store.setting(otherCacheKey)["identity_epoch"] == "fixture-other-owner-relogin",
             "新账号复用覆盖了原始来源或没有更新已验证的当前身份");
        store.setSetting("canvas-session", identity);
        for (const int status : {404, 410, 401, 403}) {
            const auto cacheKey = "protected-media-reference-" + digest(Object{{"owner", identity["account_id"]}, {"project", pid}, {"sha256", sha}});
            store.setSetting(cacheKey, {});
            auto item = referenceJob({}); Network network{readBytes(imageFile)}; network.output = "image";
            int remoteChecks = 0;
            auto transport = [&](const QByteArray &method, const QString &path, const QByteArray &body,
                    const ProtectedDirector::Headers &headers) {
                if (path.endsWith("/reference") && object(body).contains("media_id")) {
                    ++remoteChecks;
                    return answer({{"error", "fixture reference unavailable"}}, status);
                }
                return network(method, path, body, headers);
            };
            if (status == 404 || status == 410) {
                ProtectedMedia::run(store, item, {}, {}, transport);
                need(remoteChecks == 1 && network.inlineUploads == 1 && network.submissions == 1,
                     "已丢失的旧参考未按原像素上传");
            } else {
                rejected([&] { ProtectedMedia::run(store, item, {}, {}, transport); });
                need(remoteChecks == 1 && network.inlineUploads == 0 && network.submissions == 0,
                     "认证或权限失败后执行了上传回退");
            }
        }
        store.setSetting("protected-media-reference-" + digest(Object{{"owner", identity["account_id"]}, {"project", pid}, {"sha256", sha}}), {});
        auto mismatch = referenceJob({}); Network mismatchNetwork{readBytes(imageFile)}; mismatchNetwork.output = "image";
        mismatchNetwork.reusedChecksum = QString(64, '0');
        rejected([&] { ProtectedMedia::run(store, mismatch, {}, {}, std::ref(mismatchNetwork)); });
        need(mismatchNetwork.inlineUploads == 0 && mismatchNetwork.submissions == 0, "参考SHA不符后执行了上传回退");
    });
    test("分段下载停止后从已落盘字节续传", [&] {
        auto item = job(); Network network{video}; auto stop = std::make_shared<std::atomic_bool>(false);
        rejected([&] { ProtectedMedia::run(store, item, stop, [&](const QString &message) {
            if (message.startsWith("正在取回生成结果")) stop->store(true);
        }, std::ref(network)); });
        need(item["protected_media_download"].toObject()["bytes"].toInteger() == 4 * 1024 * 1024, "停止未保留完整下载段");
        stop->store(false);
        const auto result = ProtectedMedia::run(store, item, stop, {}, std::ref(network));
        need(network.offsets == QVector<qint64>{0, 4 * 1024 * 1024} && readBytes(result["file"].toString()) == video, "续传重复或遗漏已保存片段");
    });
    test("服务准备中断且尚无任务号时沿原完整请求重取准备租约", [&] {
        auto item = job(); Network network{video}; network.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        const auto original = item["protected_media_request"].toObject();
        network.uncertainSubmit = false;
        bool firstQuery = true;
        const auto result = ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                const QByteArray &body, const ProtectedDirector::Headers &headers) {
            if (method == "GET" && !path.endsWith("/result") && firstQuery) {
                firstQuery = false;
                return answer({{"request_id", original["request_id"]}, {"status", "preparing"}, {"job_id", QJsonValue()}});
            }
            if (path.endsWith("/submit")) need(object(body) == original, "准备恢复改变了原报价或输入");
            return network(method, path, body, headers);
        });
        need(network.submissions == 2 && network.quotes == 1 && readBytes(result["file"].toString()) == video,
             "没有用原key恢复准备阶段");
    });
    test("实际PNG蒙版与原图独立上传并绑定到受保护请求", [&] {
        QImage mask(64, 48, QImage::Format_RGBA8888);
        mask.fill(QColor(255, 255, 255, 128));
        mask.setPixelColor(17, 23, QColor("#12ab56"));
        const auto maskFile = temporary.path() + "/mask.png";
        need(mask.save(maskFile), "测试蒙版无法保存");
        const auto maskMedia = store.ingest(pid, maskFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 48}});
        auto input = plan;
        input["target_id"] = "masked_reference";
        input["media_type"] = "image";
        input["mask"] = maskMedia;
        input["preserve_outside_mask"] = true;
        auto item = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-image", 1)}});
        Network network{readBytes(imageFile)}; network.output = "image";
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.uploads == 2 && network.submitted.contains("mask_media_id") && result["preserve_outside_mask_applied"].toBool(), "蒙版请求或后处理标识遗漏");
        input["target_id"] = "masked_reference_v2";
        auto temporaryMask = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-image")}});
        Network temporaryNetwork{readBytes(imageFile)}; temporaryNetwork.output = "image"; temporaryNetwork.transportVersion = 2;
        const auto temporaryResult = ProtectedMedia::run(store, temporaryMask, {}, {}, std::ref(temporaryNetwork));
        need(temporaryNetwork.uploads == 2 && temporaryNetwork.submitted.contains("mask_media_id") &&
            temporaryResult["preserve_outside_mask_applied"].toBool(), "v2临时上传没有保留实际蒙版和边界后处理合同");
        input["target_id"] = "masked_multiple_unexpected";
        auto unexpected = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-image", 1)}});
        Network multiple{readBytes(imageFile)}; multiple.output = "image"; multiple.additional = {otherImage};
        rejected([&] { ProtectedMedia::run(store, unexpected, {}, {}, std::ref(multiple)); });
        need(multiple.downloads == 0, "未知的蒙版多候选路径被误报为已保护结果");
    });
    test("单次请求的主图和两张附加候选全部独立回收且仅保留一份费用", [&] {
        auto item = imageJob(); Network network{readBytes(imageFile)}; network.output = "image";
        network.provideHash = false;
        network.additional = {otherImage, readBytes(imageFile)};
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        const auto candidates = result["items"].toArray();
        need(candidates.size() == 3 && item["protected_media_candidate_items"].toArray().size() == 3 &&
             item["protected_media_results"].toArray().size() == 3 && network.quotes == 1 && network.submissions == 1 &&
             network.candidateDownloads == QVector<int>{0, 1, 2}, "候选遗漏或按图片重复提交计费");
        QSet<QString> files, ids;
        for (int index = 0; index < candidates.size(); ++index) {
            const auto candidate = candidates[index].toObject();
            files.insert(candidate["file"].toString()); ids.insert(candidate["media_id"].toString());
            need(candidate["candidate_index"] == index && !candidate.contains("billing") &&
                 checksum(readBytes(candidate["file"].toString())) == candidate["sha256"] &&
                 !QImage(candidate["file"].toString()).isNull(), "候选原件、独立哈希或解码不符");
        }
        need(files.size() == 3 && ids.size() == 3 && result["file"] == candidates.first().toObject()["file"] &&
             result["billing"] == item["billing"], "主图兼容入口或单请求费用回执不符");
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == 1 && network.downloads == 3, "多图恢复重复提交或重复下载已完成原件");
    });
    test("附加大图中断后逐候选续传并保留先前完整主图", [&] {
        auto item = imageJob(); Network network{readBytes(imageFile)}; network.output = "image";
        network.provideHash = false;
        network.additional = {readBytes(temporary.path() + "/new-large-reference.png"), otherImage};
        need(network.additional.first().size() > 4 * 1024 * 1024, "候选续传缺少实际大图");
        const auto stop = std::make_shared<std::atomic_bool>(false);
        rejected([&] { ProtectedMedia::run(store, item, stop, [&](const QString &message) {
            if (message.startsWith("正在取回生成结果") && message.contains("候选 2")) stop->store(true);
        }, std::ref(network)); });
        need(item["protected_media_candidate_items"].toArray().size() == 1 &&
             item["protected_media_downloads"].toObject()[QString::number(1).rightJustified(32, '0')].toObject()["bytes"].toInteger() == 4 * 1024 * 1024,
             "候选中断丢失了完整主图或附加图断点");
        stop->store(false);
        const auto result = ProtectedMedia::run(store, item, stop, {}, std::ref(network));
        need(result["items"].toArray().size() == 3 && network.candidateDownloads == QVector<int>{0, 1, 1, 2} &&
             network.offsets == QVector<qint64>{0, 0, 4 * 1024 * 1024, 0} && network.submissions == 1 && network.quotes == 1,
             "候选恢复未保留原请求或重复取回已完成主图");
    });
    test("同请求的候选版本变化会保留原集合并拒绝替换", [&] {
        auto item = imageJob(); Network network{readBytes(imageFile)}; network.output = "image"; network.additional = {otherImage};
        const auto first = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        const auto manifest = item["protected_media_results"].toArray();
        const auto downloads = network.downloads;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                const QByteArray &body, const ProtectedDirector::Headers &headers) {
            auto response = network(method, path, body, headers);
            if (method == "GET" && !path.contains("/result")) {
                auto receipt = object(response.body); auto extra = receipt["additional_results"].toArray();
                auto candidate = extra[0].toObject(); candidate["etag"] = "\"changed-result\""; extra[0] = candidate;
                receipt["additional_results"] = extra; response = answer(receipt);
            }
            return response;
        }); });
        need(item["protected_media_results"].toArray() == manifest && network.downloads == downloads && network.submissions == 1 &&
             checksum(readBytes(first["file"].toString())) == first["sha256"], "候选版本变化覆盖了原件或产生额外提交");
    });
    test("附加候选损坏时完整主图仍保留且整项不会误报成功", [&] {
        auto item = imageJob(); Network network{readBytes(imageFile)}; network.output = "image";
        network.additional = {QByteArray("invalid image bytes with a valid transport checksum")};
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        const auto completed = item["protected_media_candidate_items"].toArray();
        need(completed.size() == 1 && !QImage(completed.first().toObject()["file"].toString()).isNull() &&
             !item["protected_media_downloads"].toObject()[QString::number(1).rightJustified(32, '0')].toObject()["complete"].toBool() &&
             network.submissions == 1, "损坏的附加图被当作成功或使完整主图丢失");
    });
    test("多图中途换账号拒绝续传且原账号显式恢复沿用同一任务", [&] {
        auto item = imageJob(); Network network{readBytes(imageFile)}; network.output = "image"; network.additional = {otherImage};
        const auto identity = store.setting("canvas-session");
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                const QByteArray &body, const ProtectedDirector::Headers &headers) {
            auto response = network(method, path, body, headers);
            if (path.endsWith("/result/1")) store.setSetting("canvas-session",
                {{"identity_epoch", "multi-image-other"}, {"account_id", "multi-image-other-owner"}});
            return response;
        }); });
        need(item["protected_media_candidate_items"].toArray().size() == 1, "跨账号中断丢失完整主图");
        const auto downloads = network.downloads;
        item["protected_media_recovery_requested"] = true;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        need(network.downloads == downloads && network.submissions == 1, "不同账号执行了原任务恢复");
        store.setSetting("canvas-session", {{"identity_epoch", "multi-image-original-relogin"}, {"account_id", identity["account_id"]}});
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(result["items"].toArray().size() == 2 && network.quotes == 1 && network.submissions == 1,
             "原账号多图恢复改变请求或重复计费");
        store.setSetting("canvas-session", identity);
    });
    test("错误下载来源和分段长度不能提交本机完整结果", [&] {
        auto foreign = job(); Network first{video}; first.wrongOrigin = true;
        rejected([&] { ProtectedMedia::run(store, foreign, {}, {}, std::ref(first)); });
        need(first.downloads == 0, "对其他来源发送了下载请求");
        auto wrong = job(); Network second{video}; second.wrongRange = true;
        rejected([&] { ProtectedMedia::run(store, wrong, {}, {}, std::ref(second)); });
        need(!wrong["protected_media_download"].toObject()["complete"].toBool(), "错误范围被标记完整");
    });
    test("旧目录的费用信息不阻断原任务，提交使用本次真实报价", [&] {
        const Object variants{{"quote_version", 2}, {"pricing_version", QString(64, 'b')},
            {"currency", "USD"}, {"max_amount_micros", 149999}};
        for (auto variant = variants.begin(); variant != variants.end(); ++variant) {
            auto item = job(), payload = item["payload"].toObject(), input = payload["protected_media"].toObject();
            input["currency"] = "CNY";
            input[variant.key()] = variant.value();
            payload["protected_media"] = input; item["payload"] = payload;
            Network network{video};
            const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
            const auto submitted = item.value("protected_media_request").toObject();
            need(!result.isEmpty() && network.submissions == 1 && network.quotes == 1 &&
                submitted.value("currency") == "CNY" && submitted.value("quote_version") == 1 &&
                submitted.value("max_amount_micros") == 150000 && submitted.value("request_id") == input.value("request_id"),
                "旧报价影响制作或没有记录本次实际报价");
        }
    });
    test("费用待核对时沿原任务提交并下载成片", [&] {
        auto item = job(); Network network{video}; network.deferredCost = true;
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(!result.isEmpty() && network.quotes == 1 && network.submissions == 1 && network.downloads > 0 &&
             network.submitted["price_pending"].toBool() && !network.submitted.contains("currency"),
             "费用暂不可查阻断了制作，或把未知费用伪装成已知");
    });
    test("非JSON报价保留HTTP诊断且原始回执仅写入DPAPI", [&] {
        const Array variants{Object{{"status", 400}, {"body", "<html>private-receipt-marker</html>"}},
            Object{{"status", 502}, {"body", ""}}, Object{{"status", 200}, {"body", "<html>private-receipt-marker</html>"}},
            Object{{"status", 200}, {"body", "[]"}}};
        for (const auto &entry : variants) {
            const auto variant = entry.toObject();
            auto item = job(); Network network{video};
            const QJsonValue originalId = item["payload"].toObject()["protected_media"].toObject()["request_id"];
            bool caught = false;
            try {
                ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                        const QByteArray &body, const ProtectedDirector::Headers &headers) {
                    if (!path.endsWith("/quote")) return network(method, path, body, headers);
                    ProtectedDirector::Response response;
                    response.status = variant["status"].toInt();
                    response.body = variant["body"].toString().toUtf8();
                    response.contentType = "text/html; charset=utf-8";
                    return response;
                });
            } catch (const ServiceFailure &failure) {
                caught = true;
                const auto diagnostic = failure.diagnostic;
                need(failure.status == variant["status"].toInt() && diagnostic["http_status"].toInt() == failure.status &&
                    diagnostic["content_type"] == "text/html" && diagnostic["response_bytes"].toInteger() ==
                        variant["body"].toString().toUtf8().size() && diagnostic["code"] == "MEDIA_RESPONSE_INVALID_JSON" &&
                    diagnostic["error_status"] == "invalid_response" && diagnostic["operation"] == "quote" &&
                    diagnostic["private_receipt_saved"].toBool(), "报价失败丢失HTTP状态或安全诊断");
                need(!json(diagnostic).contains("private-receipt-marker") &&
                    !QString::fromUtf8(failure.what()).contains("private-receipt-marker"), "原始回执泄漏到公开错误");
                const Object raw{{"method", "POST"}, {"path", "/api/desktop/media/quote"},
                    {"http_status", failure.status}, {"content_type", "text/html; charset=utf-8"},
                    {"body_base64", QString::fromLatin1(variant["body"].toString().toUtf8().toBase64())}};
                const auto encrypted = readBytes(store.root() + "/diagnostics/protected-media/" + digest(raw) + ".dpapi");
                need(encrypted.startsWith("FBWX-DPAPI-1\n") && !encrypted.contains("private-receipt-marker") &&
                    object(Access::unprotect(encrypted)) == raw, "异常回执没有仅加密保存原文");
                need(Access::publicValue(Object{{"service_diagnostic", diagnostic}}).toObject().isEmpty(),
                    "服务诊断进入普通客户端或Agent公开结果");
            }
            need(caught && network.submissions == 0 && !item["submitted"].toBool() &&
                !item["protected_media_attempted"].toBool() && item["protected_media_request"].toObject().isEmpty() &&
                item["payload"].toObject()["protected_media"].toObject()["request_id"] == originalId,
                "异常报价仍提交生成或丢失原任务编号");
        }
    });
    test("JSON报价错误保留HTTP业务代码与真实账单", [&] {
        for (const auto status : {402, 503}) {
            auto item = job(); Network network{video};
            bool caught = false;
            try {
                ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                        const QByteArray &body, const ProtectedDirector::Headers &headers) {
                    if (!path.endsWith("/quote")) return network(method, path, body, headers);
                    return answer({{"error", "服务未受理本次请求"}, {"code", "API_BUDGET_EXCEEDED"},
                        {"error_status", "provider_unavailable"}, {"billing", Object{{"actual_charge_micros", QJsonValue()}}}}, status);
                });
            } catch (const ServiceFailure &failure) {
                caught = true;
                need(failure.status == status && failure.uncertain == (status == 503) &&
                    failure.diagnostic["code"] == "API_BUDGET_EXCEEDED" &&
                    failure.diagnostic["error_status"] == "provider_unavailable" &&
                    failure.diagnostic["content_type"] == "application/json" &&
                    failure.diagnostic["billing"].toObject().contains("actual_charge_micros"),
                    "JSON错误的业务码状态或账单被覆盖");
            }
            need(caught && network.submissions == 0, "JSON报价错误后仍提交生成");
        }
    });
    test("报价网关失败后恢复原任务只在取得有效报价后提交一次", [&] {
        auto item = job(); Network network{video};
        const QJsonValue originalId = item["payload"].toObject()["protected_media"].toObject()["request_id"];
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                const QByteArray &body, const ProtectedDirector::Headers &headers) {
            if (!path.endsWith("/quote")) return network(method, path, body, headers);
            ProtectedDirector::Response response;
            response.status = 502;
            response.contentType = "text/html";
            return response;
        }); });
        need(network.submissions == 0, "无有效报价时实际提交");
        const auto result = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == 1 && network.quotes == 1 && network.id == originalId.toString() &&
            readBytes(result["file"].toString()) == video, "报价恢复换了原编号或重复提交");
    });
    test("提交返回非JSON时保留原key并先查询而不重复提交", [&] {
        for (const auto status : {400, 502, 200}) {
            auto item = job(); Network network{video};
            bool caught = false;
            try {
                ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                        const QByteArray &body, const ProtectedDirector::Headers &headers) {
                    auto response = network(method, path, body, headers);
                    if (path.endsWith("/submit")) {
                        response.status = status;
                        response.body = "<html>unverified-submit-receipt</html>";
                        response.contentType = "text/html";
                    }
                    return response;
                });
            } catch (const ServiceFailure &failure) {
                caught = failure.status == status && failure.diagnostic["operation"] == "submit";
            }
            const auto original = item["protected_media_request"].toObject();
            need(caught && item["submitted"].toBool() && item["protected_media_attempted"].toBool() &&
                item["external_id"] == original["request_id"] && network.submissions == 1,
                "未知提交回执清除了原受理标记");
            bool queriedOriginal = false;
            const auto result = ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                    const QByteArray &body, const ProtectedDirector::Headers &headers) {
                if (method == "GET" && path == "/api/desktop/media/" + original["request_id"].toString())
                    queriedOriginal = true;
                return network(method, path, body, headers);
            });
            need(queriedOriginal && network.submissions == 1 && network.quotes == 1 &&
                item["protected_media_request"] == original && readBytes(result["file"].toString()) == video,
                "未知提交恢复前未查原key或再次计费提交");
        }
    });
    test("未知或无效API原价不能被补零或当作积分提交", [&] {
        const Array variants{Object{{"currency", ""}}, Object{{"estimated_amount_micros", QJsonValue()}},
            Object{{"estimated_amount_micros", -1}}, Object{{"estimated_amount_micros", 1.5}},
            Object{{"estimated_amount_micros", "150000"}}, Object{{"estimated_amount_micros", 9007199254740992.0}}};
        for (const auto &variant : variants) {
            auto item = job(); Network network{video};
            rejected([&] { ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                    const QByteArray &body, const ProtectedDirector::Headers &headers) {
                auto response = network(method, path, body, headers);
                if (path.endsWith("/quote")) {
                    auto receipt = object(response.body), price = receipt["quote"].toObject();
                    const auto replacement = variant.toObject();
                    for (auto value = replacement.begin(); value != replacement.end(); ++value) price[value.key()] = value.value();
                    receipt["quote"] = price;
                    response = answer(receipt);
                }
                return response;
            }); });
            need(network.submissions == 0, "未知或无效原价实际被提交");
        }
    });
    test("旧积分上限不会转换为货币且已完成原任务仍能恢复", [&] {
        auto pending = job(), payload = pending["payload"].toObject(), input = payload["protected_media"].toObject();
        input["max_credits"] = 50;
        payload["protected_media"] = input; pending["payload"] = payload;
        Network rejectedNetwork{video};
        rejected([&] { ProtectedMedia::run(store, pending, {}, {}, std::ref(rejectedNetwork)); });
        need(rejectedNetwork.quotes == 0 && rejectedNetwork.submissions == 0, "旧积分被转换为新货币额度");
        auto completed = job(); Network recoveredNetwork{video}; recoveredNetwork.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, completed, {}, {}, std::ref(recoveredNetwork)); });
        auto legacy = completed["protected_media_request"].toObject();
        legacy.remove("currency"); legacy.remove("max_amount_micros"); legacy["max_credits"] = 50;
        completed["protected_media_request"] = legacy;
        recoveredNetwork.uncertainSubmit = false;
        const auto result = ProtectedMedia::run(store, completed, {}, {}, std::ref(recoveredNetwork));
        need(recoveredNetwork.submissions == 1 && readBytes(result["file"].toString()) == video,
             "旧已提交任务恢复时产生了新的收费请求");
    });
    test("账号切换会拦截迟回目录与原任务跨账号恢复", [&] {
        const auto identity = store.setting("canvas-session");
        auto item = job(); Network network{video}; network.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        const auto original = item["protected_media_request"].toObject();
        int calls = 0;
        store.setSetting("desktop-media-catalog", {});
        rejected([&] { ProtectedMedia::catalog(store, {}, [&](const QByteArray &, const QString &, const QByteArray &,
                const ProtectedDirector::Headers &) {
            ++calls;
            store.setSetting("canvas-session", {{"identity_epoch", "fixture-identity-b"}, {"account_id", "fixture-account-b"}});
            return answer({{"models", Array{Object{{"id", "old-account-model"}, {"output", "video"}}}}});
        }); });
        need(calls == 1 && ProtectedMedia::cachedCatalog(store).isEmpty(), "旧账号目录迟回后恢复了可见模型");
        network.uncertainSubmit = false;
        const auto priorSubmissions = network.submissions;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        need(network.submissions == priorSubmissions && item["protected_media_request"] == original,
             "原任务被新账号重复提交或输入改变");
        store.setSetting("canvas-session", {{"identity_epoch", "fixture-identity-a-relogin"}, {"account_id", "fixture-account-a"}});
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        item["protected_media_recovery_requested"] = true;
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == priorSubmissions, "恢复原账号产生了新的收费提交");
        store.setSetting("canvas-session", identity);
    });
    test("排队身份在首次执行前已改变时不能改用新账号提交", [&] {
        auto item = job(), payload = item["payload"].toObject(), input = payload["protected_media"].toObject();
        input["identity_epoch"] = "fixture-identity-before-logout";
        input["account_id"] = "fixture-account-before-logout";
        payload["protected_media"] = input; item["payload"] = payload;
        Network network{video};
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        need(network.uploads == 0 && network.quotes == 0 && network.submissions == 0,
             "排队的旧账号任务在新账号执行了网络步骤");
    });
    test("Wan视音引用只采用本机已登记来源和时长且其他模型不透传", [&] {
        const auto audioFile = temporary.path() + "/reference.wav";
        QProcess process;
        process.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:duration=1",
            "-ar", "16000", "-ac", "1", "-c:a", "pcm_s16le", "-y", audioFile});
        const bool audioCreated = process.waitForFinished(30000) && process.exitCode() == 0;
        need(audioCreated,
             "本地音频引用夹具创建失败 " + QString::fromUtf8(process.readAllStandardError()));
        const auto clipFile = temporary.path() + "/reference.mp4";
        process.start(appRoot + "/tools/ffmpeg.exe", {"-v", "error", "-i", temporary.path() + "/result.avi",
            "-c:v", "mpeg4", "-q:v", "5", "-pix_fmt", "yuv420p", "-an", "-y", clipFile});
        const bool clipCreated = process.waitForFinished(30000) && process.exitCode() == 0;
        need(clipCreated,
             "本地视频引用夹具创建失败 " + QString::fromUtf8(process.readAllStandardError()));
        const auto clip = store.ingest(pid, clipFile, {{"kind", "video"}, {"mime", "video/mp4"},
            {"duration", 6}, {"source_url", "https://reference.invalid/video?signature=fixture%2Fvalue"}});
        for (const auto &variant : QStringList{"wan3", "sd2.5", "wan3-local", "wan3-v2"}) {
            const QString family = variant.startsWith("wan3") ? "wan3" : "sd2.5";
            const bool localAudio = variant == "wan3-local";
            const bool temporaryProtocol = variant == "wan3-v2";
            const auto audio = store.ingest(pid, audioFile, {{"kind", "audio"}, {"mime", "audio/wav"}, {"duration", 1},
                {"source_url", localAudio ? "" : "https://reference.invalid/audio?signature=fixture%2Fvalue"}});
            auto suppliedClip = clip, suppliedAudio = audio;
            suppliedClip["source_url"] = "https://override.invalid/video"; suppliedClip["duration"] = 999;
            suppliedAudio["source_url"] = "https://override.invalid/audio"; suppliedAudio["duration"] = 999;
            auto input = plan;
            input["target_id"] = "wan_reference_" + variant;
            input["video_model_selection"] = Object{{"family", family}, {"selection_id", "fixture-selection"}};
            input["references"] = Array{Object{{"role", "geometry"}, {"media", suppliedClip}},
                Object{{"role", "general"}, {"media", suppliedAudio}}, Object{{"role", "general"}, {"media", medium}}};
            auto item = enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, "mock-" + family, temporaryProtocol ? 2 : 1)}});
            Network network{video}; network.transportVersion = temporaryProtocol ? 2 : 1;
            ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &method, const QString &path,
                    const QByteArray &body, const ProtectedDirector::Headers &headers) {
                const auto request = object(body);
                if (path.endsWith("/reference") && request.contains("bytes_base64")) {
                    const auto bytes = QByteArray::fromBase64(request["bytes_base64"].toString().toLatin1());
                    if (bytes == readBytes(audioFile) || bytes == readBytes(clipFile)) {
                        const auto sha = checksum(bytes), id = sha.left(32);
                        need(request["sha256"] == sha, "视音引用字节或SHA被改写");
                        referenceRegistry()[id] = sha;
                        return answer({{"reference", Object{{"id", id}, {"sha256", sha},
                            {"kind", bytes == readBytes(audioFile) ? "audio" : "video"}}}}, 201);
                    }
                }
                return network(method, path, body, headers);
            });
            const auto references = network.submitted["references"].toArray();
            need(references.size() == 3, "视音引用被遗漏");
            for (int index = 0; index < references.size(); ++index) {
                const auto binding = references[index].toObject();
                if (family == "wan3" && index < 2) {
                    const auto actual = index == 0 ? clip : audio;
                    need((temporaryProtocol || (index == 1 && localAudio) ? !binding.contains("source_url") : binding["source_url"] == actual["source_url"]) &&
                         binding["duration"] == actual["duration"],
                         "Wan引用使用了Agent覆盖的来源或时长");
                } else need(!binding.contains("source_url") && !binding.contains("duration"), "非Wan视音路径透传了来源或时长");
            }
        }
    });
    auto v2Job = [&](bool image = true, Array references = {}) {
        auto input = plan;
        input["target_id"] = QString("temporary_%1").arg(++targetSequence);
        input["media_type"] = image ? "image" : "video";
        if (!references.isEmpty()) input["references"] = references;
        return enqueueFixture(pid, "generation", {{"plan", input}, {"protected_media", ProtectedMedia::prepare(pid, input, image ? "mock-image" : "mock-video")}});
    };
    test("本地传输v2新任务仅发送平面生成合同并保持真实引用顺序", [&] {
        Array references;
        for (int index = 0; index < 7; ++index) references.append(Object{{"role", index == 0 ? "geometry" : "character"}, {"media", medium}});
        auto item = v2Job(false, references); Network network{video}; network.transportVersion = 2;
        const auto delivered = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(item["payload"].toObject()["protected_media"].toObject()["transport_version"] == 2 && network.submissions == 1 &&
            delivered["items"].toArray().size() == 1 && network.submitted["references"].toArray().size() == 7 &&
            network.submitted["references"].toArray().first().toObject()["role"] == "composition", "v2版本或有序参考丢失");
        need(!network.submitted.contains("canvas_id") && !network.submitted.contains("nodes") && !network.submitted.contains("edges") &&
             !network.submitted.contains("local_references") && network.acknowledgements == 0, "未归档先ACK或上传了本地画布主数据");
        for (const auto &invalid : Array{QJsonValue("2"), QJsonValue(), QJsonValue(1.5), QJsonValue(3)}) {
            auto malformed = item, payload = malformed["payload"].toObject(), prepared = payload["protected_media"].toObject();
            prepared["transport_version"] = invalid; payload["protected_media"] = prepared; malformed["payload"] = payload;
            int requests = 0;
            rejected([&] { ProtectedMedia::run(store, malformed, {}, {}, [&](const QByteArray &, const QString &, const QByteArray &, const ProtectedDirector::Headers &) {
                ++requests; return answer({});
            }); });
            need(requests == 0, "无效协议版本被回退并触发旧服务请求");
        }
    });
    test("本地传输v2大图原字节分块只走专用临时路径", [&] {
        QImage large(1400, 1400, QImage::Format_RGB32);
        quint32 value = 17;
        for (int y = 0; y < large.height(); ++y) for (int x = 0; x < large.width(); ++x) {
            value = value * 1664525u + 1013904223u; large.setPixel(x, y, 0xff000000u | (value & 0x00ffffffu));
        }
        const auto path = temporary.path() + "/v2-large.png"; need(large.save(path), "临时分块夹具写入失败");
        const auto bytes = readBytes(path); need(bytes.size() > 4 * 1024 * 1024, "临时大图未覆盖分块");
        const auto local = store.ingest(pid, path, {{"kind", "image"}, {"mime", "image/png"}, {"width", 1400}, {"height", 1400}});
        auto item = v2Job(true, Array{Object{{"role", "geometry"}, {"media", local}}});
        Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = 2;
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.chunkPosts == 2 && network.uploadedBytes == bytes && network.submissions == 1, "v2原始大图未完整分块或重复生成");
    });
    test("本地传输v2原请求不确定后仅查询原号并保留v1原body", [&] {
        auto item = v2Job(); Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = 2; network.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        const auto body = json(item["protected_media_request"]);
        network.uncertainSubmit = false;
        ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        need(network.submissions == 1 && json(item["protected_media_request"]) == body, "v2未知请求重新提交或改写原body");
        auto legacy = imageJob(); Network old{readBytes(imageFile)}; old.output = "image"; old.uncertainSubmit = true;
        rejected([&] { ProtectedMedia::run(store, legacy, {}, {}, std::ref(old)); });
        const auto original = json(legacy["protected_media_request"]);
        old.uncertainSubmit = false; ProtectedMedia::run(store, legacy, {}, {}, std::ref(old));
        need(!legacy["payload"].toObject()["protected_media"].toObject().contains("transport_version") &&
            json(legacy["protected_media_request"]) == original && old.submissions == 1, "旧无版任务迁移协议或改变恢复请求");
    });
    test("本地传输v2清单摘要坏或缺SHA时下载前拒绝且不ACK", [&] {
        for (bool missing : {false, true}) {
            auto item = v2Job(); Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = 2;
            network.invalidManifest = !missing; network.provideHash = !missing;
            rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
            need(network.downloads == 0 && network.acknowledgements == 0 && network.submissions == 1, "无效临时清单仍下载或确认清理");
        }
    });
    test("本地传输v2缓存过期保留原任务已完成及费用且从不重新生成", [&] {
        auto item = v2Job(); Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = 2; network.expired = true;
        bool expired = false;
        try { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); }
        catch (const ServiceFailure &failure) { expired = failure.status == 410 && failure.diagnostic["code"] == "DESKTOP_TRANSFER_EXPIRED"; }
        need(expired && network.submissions == 1 && item["protected_media_receipt"].toObject()["status"] == "completed" &&
            item["billing"].toObject()["usage_cost_micros"] == 150000, "临时过期被误作重新生成或丢失完成/费用事实");
        rejected([&] { ProtectedMedia::run(store, item, {}, {}, std::ref(network)); });
        need(network.submissions == 1, "缓存过期恢复重复提交供应商任务");
    });
    test("本地传输v2服务尚未部署时明确升级且不回退网站画布", [&] {
        for (const bool html : {false, true}) {
            auto item = v2Job(); int freshCalls = 0; bool explained = false;
            try { ProtectedMedia::run(store, item, {}, {}, [&](const QByteArray &, const QString &path, const QByteArray &body, const ProtectedDirector::Headers &) {
                need(path.startsWith("/api/desktop/media/v2/"), "旧服务触发隐式回退");
                if (!object(body).contains("media_id")) ++freshCalls;
                auto response = answer({{"error", "not found"}}, 404);
                if (html) { response.body = "<html>not found</html>"; response.contentType = "text/html"; }
                return response;
            }); } catch (const ServiceFailure &failure) { explained = QString::fromUtf8(failure.what()).contains("升级服务端"); }
            need(explained && freshCalls == 1 && !item.value("submitted").toBool(), "旧服务未给明确升级提示或仍进行生成提交");
        }
    });
    test("本地传输v2确认仅在本机归档后且ACK未知不改变作品状态", [&] {
        auto item = v2Job(); Network network{readBytes(imageFile)}; network.output = "image"; network.transportVersion = 2;
        const auto downloaded = ProtectedMedia::run(store, item, {}, {}, std::ref(network));
        item["protected_media_ack_pending"] = true;
        ProtectedMedia::acknowledge(store, item, {}, std::ref(network));
        need(network.acknowledgements == 0 && item["protected_media_ack_pending"] == true, "本机未归档仍发ACK");
        const auto archiveFile = temporary.path() + "/decoded-local-result.png";
        writeBytes(archiveFile, readBytes(downloaded["file"].toString()));
        const auto local = store.ingest(pid, archiveFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 48}});
        const Object result{{"media", Array{local}}, {"target_id", "temporary"}};
        item["retrieved_media"] = Object{{QString(32, 'c'), Object{{"media_id", local["id"]}, {"source_sha256", local["sha256"]}}}};
        ProtectedMedia::recordLocalDelivery(store, item, result);
        network.ackUnknown = true;
        ProtectedMedia::acknowledge(store, item, {}, std::ref(network));
        need(item["protected_media_ack_pending"] == true && item["result"].toObject() == result &&
            ProtectedMedia::archivedResult(store, item) == result && network.submissions == 1, "ACK未知使已归档作品失败或丢失本机成果");
        network.ackUnknown = false; ProtectedMedia::acknowledge(store, item, {}, std::ref(network));
        need(item["protected_media_ack_pending"] == false && network.acknowledgements == 2 && network.submissions == 1 &&
            item["protected_media_ack_request"].toObject()["items"].toArray().first().toObject()["sha256"] == local["sha256"], "ACK未沿原清单幂等恢复");
        const auto snapshot = json(item["protected_media_local_delivery"]);
        auto stop = std::make_shared<std::atomic_bool>(true);
        rejected([&] { ProtectedMedia::archivedResult(store, item, stop); });
        need(json(item["protected_media_local_delivery"]) == snapshot && !item.contains("protected_media_local_delivery_warning"), "取消核对被误记成媒体损坏");
        store.setSetting("canvas-session", {{"identity_epoch", "different-account"}, {"account_id", "different-owner"}});
        item["protected_media_ack_pending"] = true; ProtectedMedia::acknowledge(store, item, {}, std::ref(network));
        need(network.acknowledgements == 2 && item["protected_media_ack_pending"] == true, "另一账号确认了旧作品清理");
        store.setSetting("canvas-session", {{"identity_epoch", "same-owner-relogin"}, {"account_id", "fixture-account-a"}});
        item["protected_media_recovery_requested"] = true;
        ProtectedMedia::acknowledge(store, item, {}, std::ref(network));
        need(network.acknowledgements == 3 && item["protected_media_ack_pending"] == false, "原账号显式恢复无法确认原本机交付");
        store.setSetting("canvas-session", {{"identity_epoch", "fixture-identity-a"}, {"account_id", "fixture-account-a"}});
    });
    test("未登录或跨源请求在网络提交前拒绝", [&] {
        rejected([&] { ProtectedDirector::request(store, "GET", "https://foreign.example/api/desktop/media", {}, {}); });
        rejected([&] { ProtectedDirector::request(store, "GET", "/api/desktop/media/catalog", {}, {}); });
        rejected([&] { ProtectedDirector::request(store, "GET", "/api/desktop/%2e%2e/private", {}, {}); });
    });
    for (const auto &check : protectedHttpTests()) checks.append(check);
    Array v2Checks;
    for (const auto &check : checks) if (check.toObject()["name"].toString().startsWith("本地传输v2")) v2Checks.append(check);
    writeBytes(appRoot + "/acceptance/media-transport-v2-tests.json", json(Object{{"schema", "media-transport-v2-tests/1"}, {"checks", v2Checks}}, true));
    return checks;
}
