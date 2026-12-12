#include "native-audio-transcription.h"
#include "billing.h"
#include <cmath>

namespace {
QByteArray monoWave(const QByteArray &pcm) {
    QByteArray result;
    QDataStream header(&result, QIODevice::WriteOnly); header.setByteOrder(QDataStream::LittleEndian);
    header.writeRawData("RIFF", 4); header << quint32(pcm.size() + 36); header.writeRawData("WAVEfmt ", 8);
    header << quint32(16) << quint16(1) << quint16(1) << quint32(16000) << quint32(32000) << quint16(2) << quint16(16);
    header.writeRawData("data", 4); header << quint32(pcm.size()); header.writeRawData(pcm.constData(), pcm.size());
    return result;
}
QByteArray audioWave(int seconds, bool stereo) {
    QByteArray pcm;
    QDataStream samples(&pcm, QIODevice::WriteOnly);
    samples.setByteOrder(QDataStream::LittleEndian);
    if (stereo) {
        for (int frame = 0; frame < seconds * 16000; ++frame) {
            const auto value = qint16(2000 * std::sin(frame * 2 * 3.141592653589793 * 440 / 16000.));
            samples << qint16(0) << value;
        }
    } else
        pcm = QByteArray(seconds * 32000, char(0));
    QByteArray result;
    QDataStream header(&result, QIODevice::WriteOnly);
    header.setByteOrder(QDataStream::LittleEndian);
    header.writeRawData("RIFF", 4);
    header << quint32(pcm.size() + 36);
    header.writeRawData("WAVEfmt ", 8);
    header << quint32(16) << quint16(1) << quint16(stereo ? 2 : 1) << quint32(16000)
           << quint32(stereo ? 64000 : 32000) << quint16(stereo ? 4 : 2) << quint16(16);
    header.writeRawData("data", 4);
    header << quint32(pcm.size());
    header.writeRawData(pcm.constData(), pcm.size());
    return result;
}
Object requestBody(const QByteArray &body) {
    return QJsonDocument::fromJson(body).object();
}
ProtectedDirector::Response completed(const Object &request, const QString &text = "测试对白") {
    const auto bytes = QByteArray::fromBase64(request.value("bytes_base64").toString().toLatin1());
    const auto milliseconds = (bytes.size() - 44) / 32;
    const auto seconds = qint64(std::ceil(milliseconds / 1000.));
    const Object bill{{"schema", "desktop-api-cost/1"},
                      {"ledger_ref", request.value("request_id")},
                      {"currency", "CNY"},
                      {"scope", "task"},
                      {"usage_cost_micros", double((seconds * 390000 + 3599) / 3600)},
                      {"actual_charge_micros", QJsonValue()},
                      {"refund_amount_micros", QJsonValue()},
                      {"settlement", "pending_reconciliation"},
                      {"state", "metered"},
                      {"updated", 2}};
    return {200, json(Object{{"status", "completed"},
                             {"request_id", request.value("request_id")},
                             {"text", text},
                             {"duration_ms", double(milliseconds)},
                             {"billing", bill}})};
}
} // namespace

Array audioTranscriptionTests(const QString &ffmpeg) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &body) {
        try {
            body();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &error) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", error.what()}});
        }
    };
    auto need = [](bool value, const QString &message) {
        if (!value)
            throw Failure(message);
    };
    QTemporaryDir temporary;
    Store store(temporary.path() + "/production");
    const auto project = store.create("对白转写隔离测试");
    const auto projectId = project.value("id").toString();
    const Object session{{"identity_epoch", "audio-fixture-identity"}, {"account_id", "audio-fixture-owner"}};
    store.setSetting("canvas-session", session);
    const auto source = temporary.path() + "/right-channel.wav";
    writeBytes(source, audioWave(2, true));
    const auto medium = store.ingest(projectId, source, probeMedia(source, ffmpeg));
    const auto mediaId = medium.value("id").toString();
    auto newJob = [&] { return store.enqueue(projectId, "agent", {{"text", "本机隔离对白转写协议测试"}}); };
    test("对白转写使用实际单声道PCM并绑定原件SHA和人民币费用", [&] {
        auto job = newJob();
        int calls = 0;
        const auto result = AudioTranscription::run(
            store, job, mediaId, ffmpeg, {}, {},
            [&](const QByteArray &method, const QString &path, const QByteArray &body, const Cancel &) {
                ++calls;
                const auto request = requestBody(body);
                const auto wav = QByteArray::fromBase64(request.value("bytes_base64").toString().toLatin1());
                need(method == "POST" && path == "/api/desktop/audio/transcribe" && wav.startsWith("RIFF") &&
                         wav.mid(8, 4) == "WAVE" && quint8(wav[22]) == 1 && quint8(wav[34]) == 16,
                     "未提交真实PCM16单声道WAV");
                need(request.value("sha256") ==
                         QString::fromLatin1(
                             QCryptographicHash::hash(wav, QCryptographicHash::Sha256).toHex()),
                     "WAV字节摘要不一致");
                bool hasSignal = false;
                for (int offset = 44; offset < wav.size(); ++offset)
                    hasSignal = hasSignal || wav[offset] != 0;
                need(hasSignal, "仅右声道的实际声音被丢失");
                return completed(request);
            });
        need(calls == 1 && result.value("text") == "测试对白" &&
                 result.value("source_sha256") == medium.value("sha256") &&
                 result.value("listening") == "NOT_LISTENED_NOT_ADOPTED",
             "转写、原件绑定或听检范围错误");
        const auto total =
            Billing::summarize(project, Array{job}).value("totals").toObject().value("CNY").toObject();
        need(total.value("metered").toDouble() == 217 && !total.contains("charged"),
             "转写费用被冒充实际扣款");
        AudioTranscription::run(store, job, mediaId, ffmpeg, {}, {},
                                [&](const QByteArray &, const QString &, const QByteArray &, const Cancel &) {
                                    ++calls;
                                    throw Failure("已完成转写错误地重复调用API");
                                    return ProtectedDirector::Response{};
                                });
        need(calls == 1 && job.value("service_usage").toArray().size() == 1, "缓存转写重复计量");
    });
    test("对白转写pending沿同一原请求轮询", [&] {
        auto job = newJob();
        int calls = 0;
        QByteArray first;
        AudioTranscription::run(
            store, job, mediaId, ffmpeg, {}, {},
            [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                ++calls;
                if (first.isEmpty())
                    first = body;
                need(body == first, "pending改变了请求正文或费用键");
                const auto request = requestBody(body);
                if (calls == 1)
                    return ProtectedDirector::Response{
                        202,
                        json(Object{{"request_id", request.value("request_id")}, {"status", "pending"}})};
                return completed(request);
            });
        need(calls == 2 && job.value("audio_transcription_requests").toObject().size() == 1,
             "pending未复用原请求");
    });
    test("对白转写unknown保留原键并支持显式恢复", [&] {
        auto job = newJob();
        QString firstKey;
        QByteArray firstBody;
        int calls = 0;
        AudioTranscription::Transport transport = [&](const QByteArray &, const QString &,
                                                      const QByteArray &body, const Cancel &) {
            ++calls;
            const auto request = requestBody(body);
            const auto key = request.value("request_id").toString();
            if (firstKey.isEmpty())
                firstKey = key;
            if (firstBody.isEmpty()) firstBody = body;
            need(key == firstKey && body == firstBody, "恢复使用了新付费请求键或改变原WAV正文");
            if (calls == 1)
                return ProtectedDirector::Response{200,
                                                   json(Object{{"request_id", key}, {"status", "unknown"}})};
            return completed(request);
        };
        bool uncertain = false;
        try {
            AudioTranscription::run(store, job, mediaId, ffmpeg, {}, {}, transport);
        } catch (const ServiceFailure &error) {
            uncertain = error.uncertain;
        }
        need(uncertain && calls == 1, "unknown被自动重新提交");
        job = store.job(job.value("id").toString());
        AudioTranscription::run(store, job, mediaId, temporary.path() + "/unavailable-after-freeze.exe", {}, {}, transport);
        need(calls == 2 && job.value("audio_transcription_requests").toObject().size() == 1,
             "显式恢复没有保留原键");
    });
    test("AAC非零起点转写保留首音且旧版本未知请求沿原WAV原键恢复", [&] {
        Array commands;
        auto run = [&](const QStringList &arguments) {
            commands.append(QJsonArray::fromStringList(arguments));
            QProcess process; process.start(ffmpeg, QStringList{"-y", "-hide_banner", "-loglevel", "error"} + arguments);
            need(process.waitForStarted(10000) && process.waitForFinished(30000) && process.exitCode() == 0,
                 "转写AAC合成回归处理失败");
            return process.readAllStandardOutput();
        };
        const auto encoded = temporary.path() + "/asr-aac.m4a";
        run({"-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=6", "-c:a", "aac", encoded});
        const auto aac = store.ingest(projectId, encoded, probeMedia(encoded, ffmpeg));
        const auto evidencePath = QDir::cleanPath(QFileInfo(ffmpeg).absolutePath() + "/../acceptance/audio-seek-evidence");
        Array observations; bool matched = true;
        for (double start : {.55, 3.55}) {
            const auto filter = QString("aresample=16000:async=1:first_pts=0,atrim=start=%1:end=%2,asetpts=PTS-STARTPTS")
                .arg(start, 0, 'f', 6).arg(start + .1, 0, 'f', 6);
            const auto reference = monoWave(run({"-copyts", "-start_at_zero", "-i", encoded, "-map", "0:a:0", "-vn", "-ac", "1", "-ar", "16000",
                "-af", filter, "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"}));
            auto job = newJob(); QByteArray actual;
            AudioTranscription::run(store, job, aac["id"].toString(), ffmpeg, {{"start", start}, {"end", start + .1}}, {},
                [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                    const auto request = requestBody(body); actual = QByteArray::fromBase64(request["bytes_base64"].toString().toLatin1());
                    return completed(request);
                });
            QDataStream measured(actual.mid(44)), baseline(reference.mid(44));
            measured.setByteOrder(QDataStream::LittleEndian); baseline.setByteOrder(QDataStream::LittleEndian);
            int maximumDelta = 0; double measuredEnergy = 0, baselineEnergy = 0;
            for (int sample = 0; sample < qMin(actual.size(), reference.size()) / 2 - 22; ++sample) {
                qint16 value, expected; measured >> value; baseline >> expected;
                maximumDelta = qMax(maximumDelta, std::abs(int(value) - int(expected)));
                measuredEnergy += double(value) * value; baselineEnergy += double(expected) * expected;
            }
            const auto gainDelta = 10 * std::log10(measuredEnergy / baselineEnergy);
            matched &= actual.size() == 3244 && actual.size() == reference.size() && maximumDelta <= 1 && std::abs(gainDelta) < .001;
            const auto suffix = QString::number(start, 'f', 2);
            writeBytes(evidencePath + "/actual-asr-" + suffix + ".wav", actual);
            writeBytes(evidencePath + "/continuous-asr-reference-" + suffix + ".wav", reference);
            observations.append(Object{{"start", start}, {"actual_wav_sha256", QString::fromLatin1(QCryptographicHash::hash(actual, QCryptographicHash::Sha256).toHex())},
                {"continuous_reference_sha256", QString::fromLatin1(QCryptographicHash::hash(reference, QCryptographicHash::Sha256).toHex())}, {"exact_equal", actual == reference},
                {"maximum_pcm16_sample_delta", maximumDelta}, {"gain_delta_db", gainDelta}});
        }
        const double start = .55, end = .65;
        const auto legacyFilter = QString("aresample=16000:async=1:first_pts=0,atrim=start=%1:end=%2,asetpts=PTS-STARTPTS")
            .arg(start, 0, 'f', 6).arg(end, 0, 'f', 6);
        const auto legacy = monoWave(run({"-copyts", "-start_at_zero", "-ss", "0.550000", "-i", encoded, "-t", "0.100000", "-map", "0:a:0", "-vn",
            "-ac", "1", "-ar", "16000", "-af", legacyFilter, "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"}));
        const auto hash = QString::fromLatin1(QCryptographicHash::hash(legacy, QCryptographicHash::Sha256).toHex());
        const auto key = digest(Object{{"schema", "audio-transcription-request/1"}, {"project", projectId}, {"owner", session["account_id"]},
            {"source", aac["sha256"]}, {"audio", hash}, {"start", start}, {"end", end}}).left(32);
        auto old = newJob(); old["audio_transcription_owner"] = session["account_id"];
        old["audio_transcription_requests"] = Object{{key, Object{{"request_id", key}, {"source_sha256", aac["sha256"]}, {"audio_sha256", hash},
            {"start", start}, {"end", end}, {"owner", session["account_id"]}, {"status", "unknown"}}}};
        store.putJob(old); bool original = false;
        AudioTranscription::run(store, old, aac["id"].toString(), ffmpeg, {{"start", start}, {"end", end}}, {},
            [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                const auto request = requestBody(body);
                original = request["request_id"] == key && request["sha256"] == hash &&
                    QByteArray::fromBase64(request["bytes_base64"].toString().toLatin1()) == legacy;
                return completed(request);
            });
        const auto path = QDir::cleanPath(QFileInfo(ffmpeg).absolutePath() + "/../acceptance/audio-seek-evidence");
        writeBytes(path + "/asr-continuous.m4a", readBytes(encoded)); writeBytes(path + "/legacy-frozen-window.wav", legacy);
        writeBytes(path + "/asr-window-comparison.json", json(Object{{"synthetic", true}, {"windows", observations}, {"legacy_original_body_restored", original},
            {"actual_test_processes", commands}}, true));
        need(matched && original && old["audio_transcription_requests"].toObject().size() == 1,
             "新提取窗口丢首音或升级重建了旧未知转写请求");
    });
    test("对白转写错误覆盖时长不会被缓存成已完成", [&] {
        auto job = newJob();
        bool rejected = false;
        try {
            AudioTranscription::run(
                store, job, mediaId, ffmpeg, {}, {},
                [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                    auto response = completed(requestBody(body));
                    auto value = requestBody(response.body);
                    value["duration_ms"] = 100;
                    response.body = json(value);
                    return response;
                });
        } catch (const Failure &) {
            rejected = true;
        }
        const auto requests = job.value("audio_transcription_requests").toObject();
        need(rejected && requests.size() == 1 &&
                 requests.begin().value().toObject().value("status") == "unverified",
             "不完整覆盖被保存为完成");
    });
    test("对白转写超过120秒自动分段且每段独立计量", [&] {
        const auto longFile = temporary.path() + "/long.wav";
        writeBytes(longFile, audioWave(130, false));
        const auto longMedia = store.ingest(projectId, longFile, probeMedia(longFile, ffmpeg));
        auto job = newJob();
        QSet<QString> keys;
        const auto result = AudioTranscription::run(
            store, job, longMedia.value("id").toString(), ffmpeg, {}, {},
            [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                const auto request = requestBody(body);
                const auto wav = QByteArray::fromBase64(request.value("bytes_base64").toString().toLatin1());
                need(wav.size() <= 120 * 32000 + 44, "ASR单段超过120秒");
                keys.insert(request.value("request_id").toString());
                return completed(request, "");
            });
        need(keys.size() == 2 && result.value("segments").toArray().size() == 2 &&
                 result.value("segments").toArray()[1].toObject().value("start") == 120 &&
                 job.value("service_usage").toArray().size() == 2,
             "长音轨分段或独立计量错误");
    });
    test("对白转写停止和跨账号均不会创建新付费请求", [&] {
        auto job = newJob();
        int calls = 0;
        auto transport = [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
            ++calls;
            return completed(requestBody(body));
        };
        bool stopped = false;
        try {
            AudioTranscription::run(store, job, mediaId, ffmpeg, {}, std::make_shared<std::atomic_bool>(true),
                                    transport);
        } catch (const Failure &) {
            stopped = true;
        }
        need(stopped && calls == 0, "停止后仍提交转写");
        job["audio_transcription_owner"] = "different-owner";
        bool denied = false;
        try {
            AudioTranscription::run(store, job, mediaId, ffmpeg, {}, {}, transport);
        } catch (const ServiceFailure &error) {
            denied = error.status == 409;
        }
        need(denied && calls == 0, "旧账号任务改用新账号付费");
    });
    test("对白转写身份迟回不会写入旧响应", [&] {
        auto job = newJob();
        bool denied = false;
        try {
            AudioTranscription::run(
                store, job, mediaId, ffmpeg, {}, {},
                [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
                    auto changed = session;
                    changed["identity_epoch"] = "new-identity";
                    store.setSetting("canvas-session", changed);
                    return completed(requestBody(body));
                });
        } catch (const ServiceFailure &error) {
            denied = error.status == 409;
        }
        need(denied && job.value("service_usage").toArray().isEmpty(), "迟回转写混入当前账号任务");
        store.setSetting("canvas-session", session);
    });
    test("对白转写拒绝原件变化和异常区间", [&] {
        int calls = 0;
        auto transport = [&](const QByteArray &, const QString &, const QByteArray &body, const Cancel &) {
            ++calls;
            return completed(requestBody(body));
        };
        for (const auto &options : QList<Object>{{{"start", -1}}, {{"end", 3}}, {{"start", "bad"}}}) {
            auto job = newJob();
            bool rejected = false;
            try {
                AudioTranscription::run(store, job, mediaId, ffmpeg, options, {}, transport);
            } catch (const Failure &) {
                rejected = true;
            }
            need(rejected, "异常音轨区间被接受");
        }
        writeBytes(store.mediaPath(mediaId, projectId), "changed-source");
        auto job = newJob();
        bool rejected = false;
        try {
            AudioTranscription::run(store, job, mediaId, ffmpeg, {}, {}, transport);
        } catch (const Failure &) {
            rejected = true;
        }
        need(rejected && calls == 0, "错误原件或区间触发API费用");
    });
    return checks;
}
