#include "native-audio-transcription.h"
#include "native-protected-director.h"
#include "access.h"
#include "audio-inspection.h"
#include <cmath>

namespace {
constexpr int sampleRate = 16000;
constexpr int bytesPerSecond = sampleRate * 2;
constexpr int maximumSeconds = 120;
const QString endpoint = "/api/desktop/audio/transcribe";

void need(bool valid, const QString &message) {
    if (!valid)
        throw Failure(message);
}
void stopped(const Cancel &cancel) {
    need(!cancel || !cancel->load(), "对白转写已停止，原请求及已完成区间已保存");
}
void sameIdentity(Store &store, const QString &identity) {
    if (store.setting("canvas-session").value("identity_epoch") != identity)
        throw ServiceFailure("账号会话已变化，请回到原账号恢复音轨检查", 409, false);
}
void save(Store &store, const Object &job) {
    if (!job.value("id").toString().isEmpty())
        store.putJob(job);
}
QString fileHash(const QString &path, const Cancel &cancel) {
    QFile file(path);
    need(file.open(QIODevice::ReadOnly), "对白转写无法读取媒体原件");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        stopped(cancel);
        const auto block = file.read(1024 * 1024);
        need(!block.isEmpty() || file.error() == QFileDevice::NoError, "对白转写媒体校验失败");
        hash.addData(block);
    }
    return QString::fromLatin1(hash.result().toHex());
}
QByteArray wave(const QString &path, const QString &ffmpeg, double start, double duration,
                const QString &channel, const Cancel &cancel, bool legacy = false) {
    QProcess process;
    auto decode = audioDecodeWindow(start, start + duration, sampleRate);
    if (legacy) {
        decode.seekStart = start; decode.duration = duration;
        decode.filter = QString("aresample=16000:async=1:first_pts=0,atrim=start=%1:end=%2,asetpts=PTS-STARTPTS")
                            .arg(start, 0, 'f', 6).arg(start + duration, 0, 'f', 6);
    }
    auto align = decode.filter;
    if (channel != "mix")
        align += channel == "left" ? ",pan=mono|c0=c0" : ",pan=mono|c0=c1";
    process.start(ffmpeg, {"-hide_banner",
                           "-nostdin",
                           "-loglevel",
                           "error",
                           "-xerror",
                           "-copyts",
                           "-start_at_zero",
                           "-ss",
                           QString::number(decode.seekStart, 'f', 6),
                           "-i",
                           path,
                           "-t",
                           QString::number(decode.duration, 'f', 6),
                           "-map",
                           "0:a:0",
                           "-vn",
                           "-ac",
                           "1",
                           "-ar",
                           QString::number(sampleRate),
                           "-af",
                           align,
                           "-c:a",
                           "pcm_s16le",
                           "-f",
                           "s16le",
                           "pipe:1"});
    need(process.waitForStarted(10000), "对白转写音轨提取无法启动");
    QByteArray pcm;
    QElapsedTimer timer;
    timer.start();
    auto consume = [&] {
        pcm += process.readAllStandardOutput();
        process.readAllStandardError();
        need(pcm.size() <= maximumSeconds * bytesPerSecond + bytesPerSecond,
             "对白转写提取区间超过单次传输范围");
    };
    try {
        while (process.state() != QProcess::NotRunning) {
            stopped(cancel);
            need(timer.elapsed() < 180000, "对白转写音轨提取超时");
            process.waitForReadyRead(50);
            consume();
        }
        consume();
        need(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && !pcm.isEmpty() &&
                 pcm.size() % 2 == 0,
             "对白转写音轨未完整解码");
        need(std::abs(pcm.size() / double(bytesPerSecond) - duration) <= .05,
             "对白转写实际提取时长与检查区间不一致");
    } catch (...) {
        process.kill();
        process.waitForFinished(3000);
        throw;
    }
    QByteArray result;
    QDataStream stream(&result, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(pcm.size() + 36);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate) << quint32(bytesPerSecond)
           << quint16(2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(pcm.size());
    stream.writeRawData(pcm.constData(), pcm.size());
    return result;
}
Object parse(const ProtectedDirector::Response &response) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(response.body, &error);
    need(error.error == QJsonParseError::NoError && document.isObject(),
         "对白转写服务回执不完整，原请求已保留");
    return document.object();
}
} // namespace

Object AudioTranscription::run(Store &store, Object &job, const QString &mediaId, const QString &ffmpeg,
                               const Object &options, const Cancel &cancel, const Transport &transport) {
    stopped(cancel);
    const auto projectId = job.value("project").toString();
    const auto medium = store.medium(mediaId, projectId);
    need(QStringList{"audio", "video"}.contains(medium.value("kind").toString()),
         "对白转写需要本项目音频或视频");
    const auto session = store.setting("canvas-session");
    const auto identity = session.value("identity_epoch").toString();
    const auto owner = session.value("account_id").toString();
    need(!identity.isEmpty() && !owner.isEmpty(), "请先登录后进行对白转写");
    if (job.contains("audio_transcription_owner") && job.value("audio_transcription_owner") != owner)
        throw ServiceFailure("对白转写属于原账号，请登录原账号后恢复", 409, false);
    job["audio_transcription_owner"] = owner;
    const auto file = store.mediaPath(mediaId, projectId);
    const auto original = QFileInfo(file);
    const auto originalSize = original.size();
    const auto originalModified = original.lastModified();
    const auto sourceHash = fileHash(file, cancel);
    need(sourceHash == medium.value("sha256"), "对白转写媒体原件已变化，请重新检查当前素材");
    for (const auto field : {"start", "end"})
        need(!options.contains(field) || options.value(field).isDouble(), "对白转写区间需为数字");
    const auto duration =
        options.value("normalized_media_duration").toDouble(medium.value("duration").toDouble());
    const auto start = options.value("start").toDouble();
    const auto end = options.value("end").toDouble(duration);
    need(std::isfinite(start) && std::isfinite(end) && start >= 0 && end > start && end <= duration + .001,
         "对白转写区间需位于实际媒体时长内");
    const auto channel = options.value("channel_policy").toString("mix");
    need(QStringList{"mix", "left", "right"}.contains(channel), "对白转写声道选择无效");
    Array segments;
    QStringList text;
    for (double from = start; from < end - .000001;) {
        stopped(cancel);
        sameIdentity(store, identity);
        const auto to = qMin(end, from + maximumSeconds);
        auto requests = job.value("audio_transcription_requests").toObject();
        QStringList candidates;
        for (auto item = requests.begin(); item != requests.end(); ++item) {
            const auto saved = item.value().toObject();
            if (saved.value("source_sha256") == sourceHash && saved.value("owner") == owner &&
                saved.value("start") == from && saved.value("end") == to &&
                (!saved.contains("channel_policy") || saved.value("channel_policy") == channel))
                candidates.append(item.key());
        }
        QByteArray pcm;
        Object request, entry;
        QString key;
        for (const auto &candidate : candidates) {
            const auto saved = requests.value(candidate).toObject();
            if (saved.value("frozen_request_key").toString().isEmpty()) continue;
            need(key.isEmpty(), "同一区间有多份已保存转写请求，请核对原记录");
            const auto frozen = store.setting(saved.value("frozen_request_key").toString());
            request = frozen.value("request").toObject();
            need(frozen.value("owner") == owner && frozen.value("source_sha256") == sourceHash &&
                frozen.value("start") == from && frozen.value("end") == to && frozen.value("channel_policy") == channel &&
                digest(request) == saved.value("request_sha256") && request.value("request_id") == candidate &&
                request.value("project_id") == projectId, "原转写请求的账号或冻结正文无法核对");
            key = candidate; entry = saved;
            pcm = QByteArray::fromBase64(request.value("bytes_base64").toString().toLatin1());
        }
        if (key.isEmpty()) {
            // Legacy requests were identified by their exact decoded WAV. Keep
            // that extractor for recovery and verify its saved hash before any
            // dispatch. New windows use bounded preroll and freeze the bytes.
            pcm = wave(file, ffmpeg, from, to - from, channel, cancel, !candidates.isEmpty());
        }
        const auto current = QFileInfo(file);
        need(current.size() == originalSize && current.lastModified() == originalModified,
             "对白转写期间媒体原件发生变化");
        const auto audioHash =
            QString::fromLatin1(QCryptographicHash::hash(pcm, QCryptographicHash::Sha256).toHex());
        if (key.isEmpty() && !candidates.isEmpty()) {
            for (const auto &candidate : candidates)
                if (requests.value(candidate).toObject().value("audio_sha256") == audioHash) {
                    need(key.isEmpty(), "同一区间的旧转写请求无法唯一核对");
                    key = candidate; entry = requests.value(candidate).toObject();
                }
            need(!key.isEmpty(), "旧转写原WAV摘要无法核对，已保留原请求与费用，未另建请求");
        }
        if (key.isEmpty()) key = digest(Object{{"schema", "audio-transcription-request/1"},
                                       {"project", projectId},
                                       {"owner", owner},
                                       {"source", sourceHash},
                                       {"audio", audioHash},
                                       {"start", from},
                                       {"end", to}})
                             .left(32);
        if (request.isEmpty()) request = Object{{"project_id", projectId},
                             {"request_id", key},
                             {"sha256", audioHash},
                             {"bytes_base64", QString::fromLatin1(pcm.toBase64())}};
        if (entry.isEmpty()) {
            entry = {{"request_id", key},
                     {"source_sha256", sourceHash},
                     {"audio_sha256", audioHash},
                     {"start", from},
                     {"end", to},
                     {"owner", owner},
                     {"status", "prepared"}};
        }
        need(entry.value("source_sha256") == sourceHash && entry.value("audio_sha256") == audioHash &&
                 entry.value("owner") == owner && entry.value("start") == from && entry.value("end") == to &&
                 !pcm.isEmpty() && request.value("sha256") == audioHash,
             "对白转写的已保存请求与当前音轨区间不一致");
        if (entry.value("frozen_request_key").toString().isEmpty()) {
            const auto frozenKey = "audio-transcription-request-" + key;
            const Object frozen{{"owner", owner}, {"source_sha256", sourceHash}, {"start", from}, {"end", to},
                {"channel_policy", channel}, {"request", request}};
            const auto previous = store.setting(frozenKey);
            need(previous.isEmpty() || previous == frozen, "原转写冻结请求同期变化，未改写原正文");
            if (previous.isEmpty()) store.setSetting(frozenKey, frozen);
            entry["frozen_request_key"] = frozenKey; entry["request_sha256"] = digest(request); entry["channel_policy"] = channel;
            requests[key] = entry; job["audio_transcription_requests"] = requests; save(store, job);
        }
        QElapsedTimer waiting;
        waiting.start();
        while (entry.value("status") != "completed") {
            stopped(cancel);
            sameIdentity(store, identity);
            const auto response =
                transport ? transport("POST", endpoint, json(request), cancel)
                          : ProtectedDirector::request(store, "POST", endpoint, json(request), cancel);
            sameIdentity(store, identity);
            const auto received = parse(response);
            need(response.status >= 200 && (response.status >= 400 || response.status < 300),
                 "对白转写服务返回了无效状态，原请求已保留");
            need(response.status >= 400 ? received.value("request_id").toString(key) == key
                                        : received.value("request_id") == key,
                 "对白转写回执与原请求不一致");
            for (const auto field : {"status", "text", "duration_ms", "billing", "provider_request_id"})
                if (received.contains(field))
                    entry[field] = received[field];
            const bool validCompletion =
                entry.value("status") != "completed" ||
                (entry.value("text").isString() && entry.value("duration_ms").isDouble() &&
                 std::abs(entry.value("duration_ms").toDouble() -
                          (pcm.size() - 44) * 1000. / bytesPerSecond) <= 50);
            if (!validCompletion)
                entry["status"] = "unverified";
            requests[key] = entry;
            job["audio_transcription_requests"] = requests;
            if (received.value("billing").isObject()) {
                ProtectedDirector::mergeUsage(job, Array{Object{{"run_id", key},
                                                                {"seq", 0},
                                                                {"role", "audio_transcription"},
                                                                {"model_label", "对白转写"},
                                                                {"billing", received["billing"]}}});
            }
            save(store, job);
            need(validCompletion, "对白转写结果的文字或覆盖时长无法核对");
            if (response.status >= 400)
                throw ServiceFailure(
                    Access::publicText(received.value("error").toString("对白转写尚未完成，原请求已保留")),
                    response.status, response.status >= 500, {{"billing", received.value("billing")}});
            const auto status = entry.value("status").toString();
            if (status == "completed")
                break;
            if (status != "pending" || waiting.elapsed() > 180000)
                throw ServiceFailure("对白转写结果待核对，请沿原请求恢复", 202, true, {{"request_id", key}});
            for (int tick = 0; tick < 5; ++tick) {
                stopped(cancel);
                QThread::msleep(50);
            }
        }
        need(entry.value("text").isString() && entry.value("duration_ms").isDouble() &&
                 std::abs(entry.value("duration_ms").toDouble() -
                          (pcm.size() - 44) * 1000. / bytesPerSecond) <= 50,
             "已保存的对白转写回执与音轨覆盖不一致");
        segments.append(Object{{"start", from},
                               {"end", to},
                               {"text", entry.value("text")},
                               {"actual_end", from + (pcm.size() - 44) / double(bytesPerSecond)},
                               {"request_id", key},
                               {"source_sha256", sourceHash},
                               {"audio_sha256", audioHash}});
        text.append(entry.value("text").toString());
        from = to;
    }
    return {{"schema", "fbwx-audio-transcription/1"},
            {"status", "completed"},
            {"media_id", mediaId},
            {"source_sha256", sourceHash},
            {"start", start},
            {"end", end},
            {"text", text.join('\n')},
            {"segments", segments},
            {"segment_timing", "source_audio_windows"},
            {"capabilities", Object{{"transcript", true}, {"speaker_diarization", false},
                {"word_timestamps", false}, {"sound_event_review", false}}},
            {"channel_policy", channel},
            {"listening", "NOT_LISTENED_NOT_ADOPTED"}};
}
