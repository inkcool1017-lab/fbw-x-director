#include "film-review.h"
#include "engine.h"
#include "access.h"
#include "audio-inspection.h"
#include "native-audio-transcription.h"
#include "native-protected-director.h"
#include "direction-review.h"
#include <QtGui/QImage>
#include <algorithm>
#include <cmath>
#include <windows.h>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
void stopped(const Cancel &cancel) { need(!cancel || !cancel->load(), "成片语义审查已停止，原请求及已完成观察保留"); }
QString fileHash(const QString &path) {
    QFile file(path); need(file.open(QIODevice::ReadOnly), "成片原件无法读取");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    need(hash.addData(&file), "成片原件校验失败");
    return QString::fromLatin1(hash.result().toHex());
}
Object design(const Object &project) {
    auto output = DirectionReview::input(project, {});
    if (project["bible"].toObject()["edit_plan"].isObject()) {
        auto bible = output["bible"].toObject();
        bible["edit_plan"] = project["bible"].toObject()["edit_plan"];
        output["bible"] = bible;
    }
    output.remove("schema");
    output["timeline"] = project["timeline"]; output["analysis"] = project["analysis"];
    Array scenes;
    for (const auto &value : project["scenes"].toArray()) {
        auto scene = value.toObject(), direction = scene["direction"].toObject();
        direction.remove("review");
        if (scene["direction"].isObject()) scene["direction"] = direction;
        scenes.append(scene);
    }
    output["scenes"] = scenes;
    return output;
}
Object coverage(const Object &observation) {
    Array frames;
    QList<double> times;
    for (const auto &value : observation["frames"].toArray()) {
        const auto frame = value.toObject();
        const auto points = frame["layout"] == "contact_sheet" ? frame["sample_times"].toArray() : Array{frame["time_seconds"]};
        for (const auto &point : points) times.append(point.toDouble());
        frames.append(Object{{"id", frame["id"]}, {"sha256", frame["sha256"]}, {"width", frame["width"]},
            {"height", frame["height"]}, {"layout", frame["layout"].toString("single_frame")}, {"sample_times", points}});
    }
    std::sort(times.begin(), times.end()); times.erase(std::unique(times.begin(), times.end()), times.end());
    Array points, intervals;
    double cursor = observation["start"].toDouble();
    for (const auto time : times) {
        points.append(time);
        if (time > cursor) intervals.append(Object{{"start", cursor}, {"end", time}});
        cursor = time;
    }
    const auto end = observation["end"].toDouble();
    if (cursor < end) intervals.append(Object{{"start", cursor}, {"end", end}});
    Object result{{"start", observation["start"]}, {"end", observation["end"]}, {"method", "decoded_frame_samples"},
        {"sampled_time_points", points}, {"unobserved_intervals", intervals}, {"continuous_playback_observed", false}, {"frames", frames}};
    if (!observation["anchor_frames"].toArray().isEmpty()) {
        Array anchors;
        for (const auto &value : observation["anchor_frames"].toArray()) {
            const auto frame = value.toObject();
            anchors.append(Object{{"id", frame["id"]}, {"sha256", frame["sha256"]}, {"width", frame["width"]},
                {"height", frame["height"]}, {"layout", "single_frame"}, {"sample_times", Array{frame["time_seconds"]}},
                {"source_sha256", observation["source_sha256"]}});
        }
        result["anchor_frames"] = anchors;
    }
    if (observation.contains("anchor_selection")) result["anchor_selection"] = observation["anchor_selection"];
    return result;
}
Object pastAnchors(Store &store, const Array &bank, double before, const QString &source) {
    Array eligible;
    QList<int> cited;
    for (const auto &value : bank) {
        const auto item = value.toObject();
        if (item["source_sha256"] != source || item["time_seconds"].toDouble() >= before) continue;
        if (item["cited"].toBool()) cited.append(eligible.size());
        eligible.append(item);
    }
    QList<int> selected;
    auto spaced = [&](const QList<int> &indices, int count) {
        const auto take = qMin(count, int(indices.size()));
        for (int position = 0; position < take; ++position) {
            const auto index = indices[take <= 1 ? 0 : qRound(double(position) * (indices.size() - 1) / (take - 1))];
            if (!selected.contains(index)) selected.append(index);
        }
    };
    spaced(cited, 8);
    QList<int> all;
    for (int index = 0; index < eligible.size(); ++index) all.append(index);
    spaced(all, 16);
    Array frames, omitted;
    QSet<int> supplied;
    QHash<QString, Object> inputs;
    qsizetype bytes = 0;
    for (const auto index : selected) {
        if (frames.size() >= 16) break;
        const auto item = eligible[index].toObject();
        const auto key = item["input_key"].toString();
        if (!inputs.contains(key)) inputs.insert(key, store.setting(key)["request"].toObject()["input"].toObject()["observation"].toObject());
        const auto observation = inputs.value(key);
        need(observation["source_sha256"] == source, "过去成片锚帧与当前原件不一致");
        Object frame;
        for (const auto &value : observation["frames"].toArray())
            if (value.toObject()["id"] == item["frame_id"]) frame = value.toObject();
        const auto encoded = frame["image_url"].toString();
        const auto pixels = QByteArray::fromBase64(encoded.section(',', 1).toLatin1());
        need(!frame.isEmpty() && frame["sha256"] == item["sha256"] && frame["time_seconds"] == item["time_seconds"] &&
            QString::fromLatin1(QCryptographicHash::hash(pixels, QCryptographicHash::Sha256).toHex()) == item["sha256"], "过去锚帧的实际像素或显示时点无法核对");
        if (bytes + encoded.toUtf8().size() > 1024 * 1024) continue;
        bytes += encoded.toUtf8().size();
        frame["id"] = "anchor-" + QString::number(index); frame["source_sha256"] = source;
        frames.append(frame); supplied.insert(index);
    }
    for (int index = 0; index < eligible.size(); ++index)
        if (!supplied.contains(index)) omitted.append(eligible[index].toObject()["time_seconds"]);
    return {{"frames", frames}, {"selection", Object{{"available_samples", eligible.size()}, {"supplied_samples", frames.size()},
        {"unsupplied_time_points", omitted}, {"selection_method", "actual_previous_samples"}}}};
}
Array anchorBank(Store &store, const Array &previous, const Object &input, const Object &result) {
    const auto receipt = store.setting(result["source_receipt_key"].toString());
    const auto inputKey = receipt["request_key"].toString();
    need(!inputKey.isEmpty(), "已完成成片观察缺少加密冻结原像素输入");
    const auto observation = input["observation"].toObject();
    Array output = previous;
    QSet<QString> known, cited;
    for (const auto &value : previous) known.insert(value.toObject()["sha256"].toString() + "/" + QString::number(value.toObject()["time_seconds"].toDouble(), 'g', 17));
    for (const auto &key : {"checks", "findings"})
        for (const auto &value : result[key].toArray())
            for (const auto &reference : value.toObject()["evidence"].toArray())
                if (reference.toObject()["kind"] == "frame") cited.insert(reference.toObject()["frame_id"].toString());
    for (const auto &value : observation["frames"].toArray()) {
        const auto frame = value.toObject();
        const auto identity = frame["sha256"].toString() + "/" + QString::number(frame["time_seconds"].toDouble(), 'g', 17);
        if (known.contains(identity)) continue;
        output.append(Object{{"input_key", inputKey}, {"frame_id", frame["id"]}, {"time_seconds", frame["time_seconds"]},
            {"sha256", frame["sha256"]}, {"source_sha256", observation["source_sha256"]}, {"cited", cited.contains(frame["id"].toString())}});
        known.insert(identity);
    }
    QList<Object> ordered;
    for (const auto &value : output) ordered.append(value.toObject());
    std::sort(ordered.begin(), ordered.end(), [](const Object &a, const Object &b) {
        return a["time_seconds"].toDouble() < b["time_seconds"].toDouble();
    });
    output = {};
    for (const auto &value : ordered) output.append(value);
    return output;
}
Array sampleFrames(const QString &file, const QString &ffmpeg, const Object &source, double start, double end,
                   int count, int frameBudget, const QString &prefix, const Cancel &cancel) {
    QTemporaryDir temporary; need(temporary.isValid(), "无法建立成片抽帧目录");
    const auto origin = source["start_time"].toDouble();
    const auto last = qMax(start, end - 2. / qMax(1., source["fps"].toDouble(30)));
    const auto step = (last - start) / qMax(1, count - 1);
    const auto filter = QString("select='if(isnan(prev_selected_t),1,gte(t,%1+selected_n*%2))',scale='min(1280,iw)':'min(1280,ih)':force_original_aspect_ratio=decrease,showinfo")
        .arg(start + origin, 0, 'f', 9).arg(step, 0, 'f', 9);
    QProcess decoder;
    decoder.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) { arguments->flags |= CREATE_NO_WINDOW; });
    decoder.start(ffmpeg, {"-hide_banner", "-nostdin", "-loglevel", "info", "-copyts", "-ss", QString::number(start, 'f', 9),
        "-t", QString::number(end - start, 'f', 9), "-i", file, "-vf", filter, "-frames:v", QString::number(count),
        "-fps_mode", "vfr", "-an", "-c:v", "png", "-y", temporary.path() + "/frame-%03d.png"});
    need(decoder.waitForStarted(10000), "成片抽帧解码器无法启动");
    QByteArray log;
    QElapsedTimer elapsed; elapsed.start();
    try {
        while (!decoder.waitForFinished(50)) {
            stopped(cancel); log += decoder.readAllStandardError();
            need(log.size() < 2 * 1024 * 1024 && elapsed.elapsed() < 180000, "成片当前窗口抽帧超过本地资源范围");
        }
        log += decoder.readAllStandardError();
        need(decoder.exitStatus() == QProcess::NormalExit && decoder.exitCode() == 0, "成片当前窗口实际抽帧失败");
    } catch (...) { decoder.kill(); decoder.waitForFinished(3000); throw; }
    QList<double> times;
    auto matches = QRegularExpression("pts_time:([0-9.eE+\\-]+)").globalMatch(QString::fromUtf8(log));
    while (matches.hasNext()) times.append(matches.next().captured(1).toDouble() - origin);
    const auto files = QDir(temporary.path()).entryList({"frame-*.png"}, QDir::Files, QDir::Name);
    need(!files.isEmpty() && files.size() == times.size() && files.size() <= count, "成片抽帧缺少可核对的实际显示时点");
    Array frames;
    for (int index = 0; index < files.size(); ++index) {
        stopped(cancel);
        const auto time = times[index];
        if (time < start || time > end) continue;
        need(frames.isEmpty() || time > frames.last().toObject()["time_seconds"].toDouble(), "成片实际显示时点未按序增长");
        QImage pixels(temporary.filePath(files[index])); need(!pixels.isNull(), "成片采样实际像素无法读取");
        QByteArray encoded;
        for (int scale = 0; scale < 4; ++scale) {
            for (const int quality : {90, 80, 70}) {
                encoded.clear(); QBuffer buffer(&encoded); buffer.open(QIODevice::WriteOnly);
                need(pixels.save(&buffer, "JPEG", quality), "成片采样图编码失败");
                if (encoded.size() <= frameBudget) break;
            }
            if (encoded.size() <= frameBudget) break;
            pixels = pixels.scaled(pixels.size() * .85, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        need(encoded.size() <= frameBudget, "成片采样代理图超过视觉入口体积，当前窗口待核验");
        const auto sha = QString::fromLatin1(QCryptographicHash::hash(encoded, QCryptographicHash::Sha256).toHex());
        frames.append(Object{{"id", prefix + "-" + QString::number(index)}, {"sha256", sha}, {"width", pixels.width()},
            {"height", pixels.height()}, {"layout", "single_frame"}, {"time_seconds", time},
            {"image_url", "data:image/jpeg;base64," + QString::fromLatin1(encoded.toBase64())}});
    }
    need(!frames.isEmpty(), "当前窗口未取得范围内的实际采样画面");
    return frames;
}
Object audioObservation(Store &store, Object &job, const Object &medium, const QString &ffmpeg,
                        double start, double end, bool transcribe, const Cancel &cancel) {
    const auto pid = job["project"].toString(), mid = medium["id"].toString();
    auto pcm = inspectAudio(store.mediaPath(mid, pid), ffmpeg, {{"start", start}, {"end", end}}, cancel);
    need(pcm["source_sha256"] == medium["sha256"], "成片音轨与实际原件SHA不一致");
    Object output{{"source_sha256", medium["sha256"]}, {"pcm", pcm}};
    if (transcribe && pcm["status"] != "no_audio_track") {
        try {
            const auto actualEnd = qMin(end, pcm["actual_end"].toDouble(end));
            output["transcription"] = AudioTranscription::run(store, job, mid, ffmpeg,
                {{"start", start}, {"end", actualEnd}, {"normalized_media_duration", pcm["normalized_media_duration"]}}, cancel);
        } catch (const std::exception &error) {
            output["transcription"] = Object{{"status", "unverified"}, {"source_sha256", medium["sha256"]},
                {"error", Access::publicText(QString::fromUtf8(error.what()))}, {"listening", "NOT_LISTENED_NOT_ADOPTED"}};
            stopped(cancel);
        }
    }
    return output;
}
void record(Store &store, Object &job, Object result) {
    const auto pid = job["project"].toString();
    auto reviewId = job.value("film_review_record_id").toString();
    if (reviewId.isEmpty()) { reviewId = uid("review"); job["film_review_record_id"] = reviewId; }
    result["evidence"] = result["error"].toString("实际采样与机器语义依据见窗口回执，未观察维度保留待核验");
    for (int attempt = 0; ; ++attempt) {
        const auto project = store.get(pid);
        auto review = result;
        review["id"] = reviewId; review["kind"] = "film_semantic";
        review["media_id"] = job["payload"].toObject()["media_id"];
        review["inspection_job_id"] = job["id"];
        if (review["design_basis"] != Store::contextHash(project)) {
            review["recorded_status"] = review.value("status"); review["status"] = "stale";
            result["recorded_status"] = result.value("status"); result["status"] = "stale";
        }
        auto reviews = project["reviews"].toArray(); bool found = false;
        for (int index = 0; index < reviews.size(); ++index)
            if (reviews[index].toObject()["id"] == reviewId) { reviews[index] = review; found = true; }
        if (!found) reviews.append(review);
        try { store.save(pid, project["revision"].toInt(), {{"reviews", reviews}}, "账号独立成片语义观察"); break; }
        catch (const Failure &) { if (attempt >= 3) throw; }
    }
    auto partial = job["result"].toObject(); partial["semantic"] = result; job["result"] = partial;
    store.putJob(job);
}
}

QString FilmReview::protocol() { return "film-review/2"; }
Object FilmReview::metadata(const Object &input) { return coverage(input["observation"].toObject()); }

Object FilmReview::validate(const Object &input, const Object &result) {
    const auto observation = input["observation"].toObject(), binding = result["binding"].toObject();
    need(result["schema"] == "film-review-result/1" && QStringList{"needs_repair", "observations_recorded"}.contains(result["status"].toString()),
         "成片语义回执结构不完整");
    need(binding["project_id"] == input["current_project"].toObject()["id"] && binding["media_id"] == observation["media_id"] &&
        binding["source_sha256"] == observation["source_sha256"] && binding["design_basis"] == observation["design_basis"] &&
        binding["observation_basis"] == digest(input), "成片语义回执与原件、设计或实际输入不匹配");
    const auto expected = coverage(observation), actual = result["coverage"].toObject();
    for (auto field = expected.begin(); field != expected.end(); ++field)
        need(actual[field.key()] == field.value(), "成片语义回执改变了实际采样范围或未观察区间");
    if (input.contains("benchmark_observation")) {
        const auto benchmark = input["benchmark_observation"].toObject(), actualBenchmark = actual["benchmark"].toObject();
        const auto referenceBinding = binding["benchmark"].toObject();
        const auto referenceBasis = digest(Object{{"media_id", benchmark["media_id"]}, {"source_sha256", benchmark["source_sha256"]},
            {"start", benchmark["start"]}, {"end", benchmark["end"]}, {"purpose", benchmark["purpose"]},
            {"form", benchmark["form"].toString()}, {"source", benchmark["source"].toString()}});
        need(referenceBinding["media_id"] == benchmark["media_id"] && referenceBinding["source_sha256"] == benchmark["source_sha256"] &&
            referenceBinding["start"] == benchmark["start"] && referenceBinding["end"] == benchmark["end"] &&
            referenceBinding["reference_basis"] == referenceBasis, "实际原片对照来源与回执不匹配");
        const auto referenceCoverage = coverage(benchmark);
        const auto actualCoverage = actualBenchmark["coverage"].toObject();
        for (const auto &field : {"sampled_time_points", "unobserved_intervals", "continuous_playback_observed"})
            need(referenceCoverage[field] == actualCoverage[field], "实际原片对照采样范围被改写");
        need(referenceCoverage["frames"] == actualBenchmark["frames"], "实际原片对照的派生帧被改写");
    }
    const auto unavailable = result["unobserved_dimensions"].toObject();
    for (const auto &dimension : {"normal_speed", "adoption", "scene_av_acceptance", "episode_av_acceptance", "full_motion"})
        need(unavailable[dimension] == "unverified", "成片采样语义回执越权签署完整视听采用");
    need(unavailable["listening"] == "NOT_LISTENED_NOT_ADOPTED", "成片采样及转写被冒充实际听检");
    QStringList dimensions{"source_coverage", "action_knowledge", "cut_causality", "transcript_consistency", "audio_measurements"};
    if (!observation["anchor_frames"].toArray().isEmpty()) dimensions.append("cross_window_continuity");
    QSet<QString> seen;
    for (const auto &value : result["checks"].toArray()) {
        const auto check = value.toObject(); const auto key = check["check_id"].toString();
        need((dimensions.contains(key) || (input.contains("benchmark_observation") && key == "relative_quality")) && !seen.contains(key) &&
            QStringList{"passed", "failed", "unverified"}.contains(check["status"].toString()) && !check["observed"].toString().trimmed().isEmpty() &&
            check["evidence"].isArray() && check["repair"].isString(), "成片语义回执缺少逐项证据或返修字段");
        if (check["status"] == "failed") need(!check["repair"].toString().trimmed().isEmpty(), "成片语义问题缺少可执行返修说明");
        if (key == "cross_window_continuity" && check["status"] != "unverified") {
            QSet<QString> kinds;
            for (const auto &reference : check["evidence"].toArray()) kinds.insert(reference.toObject()["kind"].toString());
            need(kinds.contains("frame") && kinds.contains("anchor_frame") && kinds.contains("source"), "跨窗判断缺少当前、过去实际像素或原稿依据");
        }
        seen.insert(key);
    }
    need(seen.size() == dimensions.size() + int(input.contains("benchmark_observation")), "成片语义回执缺少当前检查维度");
    return result;
}

Array FilmReview::states(const Object &project, const Array &media) {
    Array output;
    QHash<QString, QString> hashes;
    for (const auto &item : media) hashes.insert(item.toObject()["id"].toString(), item.toObject()["sha256"].toString());
    for (const auto &value : project["reviews"].toArray()) {
        auto review = value.toObject(); if (review["kind"] != "film_semantic") continue;
        bool sameSource = hashes.value(review["media_id"].toString()) == review["source_sha256"].toString() && !review["source_sha256"].toString().isEmpty();
        for (const auto &window : review["windows"].toArray()) {
            const auto reference = window.toObject()["binding"].toObject()["benchmark"].toObject();
            if (!reference.isEmpty()) sameSource &= hashes.value(reference["media_id"].toString()) == reference["source_sha256"].toString();
        }
        if (!sameSource || review["design_basis"] != Store::contextHash(project) || review["observation_protocol"] != FilmReview::protocol()) {
            review["recorded_status"] = review.value("status"); review["status"] = "stale";
        }
        output.append(review);
    }
    return output;
}

Object Engine::reviewFilm(Store &store, Object &job, const Cancel &cancel, const Progress &progress) {
    const auto pid = job["project"].toString();
    const auto args = job["payload"].toObject();
    const auto medium = store.medium(args["media_id"].toString(), pid);
    const auto file = store.mediaPath(medium["id"].toString(), pid);
    const bool recovering = !job.value("film_review_pending").toObject().isEmpty();
    need(medium["kind"] == "video" && (recovering || fileHash(file) == medium["sha256"]), "成片语义审查需要当前原件SHA匹配的视频素材");
    auto state = job.value("film_review_state").toObject();
    const auto session = store.setting("canvas-session");
    const auto owner = session["account_id"].toString();
    if (!state.isEmpty() && state.value("owner").toString().isEmpty() && !job.value("film_review_dispatched").toBool()) {
        state["owner"] = owner; job["film_review_state"] = state; store.putJob(job);
    }
    if (!state.isEmpty()) need(state["owner"] == owner, "原成片语义审查属于原账号，请登录原账号后恢复");
    if (state.isEmpty()) {
        const auto source = probeMedia(file, ffmpeg(), cancel);
        const auto duration = source["duration"].toDouble(), start = args["start"].toDouble(), end = args["end"].toDouble(duration);
        need(std::isfinite(start) && std::isfinite(end) && start >= 0 && end > start && end <= duration,
             "成片语义审查区间需位于实际视频内");
        const auto project = store.get(pid), projected = design(project);
        state = {{"owner", owner}, {"design_basis", Store::contextHash(project)}, {"source_sha256", medium["sha256"]}, {"observation_protocol", FilmReview::protocol()},
            {"design", projected}, {"current_project", Object{{"id", pid}, {"spec", project["spec"]}, {"bible", projected["bible"]}}},
            {"source", source}, {"start", start}, {"end", end}, {"next_window", start}, {"windows", Array{}}, {"run_id", uid("film")}};
        job["film_review_state"] = state; store.putJob(job);
    }
    Array windows = state["windows"].toArray();
    Object summary{{"schema", "film-semantic-observations/1"}, {"status", "unverified"}, {"media_id", medium["id"]},
        {"source_sha256", medium["sha256"]}, {"design_basis", state["design_basis"]}, {"windows", windows},
        {"observation_protocol", state["observation_protocol"].toString("film-review/legacy")},
        {"route", "account_independent_film_review"}, {"billing_policy", "按账号原币账本计费"},
        {"normal_speed", "unverified"}, {"listening", "NOT_LISTENED_NOT_ADOPTED"}, {"adoption", "unverified"}};
    try {
        while (state["next_window"].toDouble() < state["end"].toDouble() - .000001) {
            stopped(cancel);
            need(store.setting("canvas-session")["account_id"].toString() == owner, "成片审查账号已变化，原请求保留");
            const auto from = state["next_window"].toDouble();
            auto pending = job.value("film_review_pending").toObject();
            if (pending.isEmpty()) {
                need(Store::contextHash(store.get(pid)) == state["design_basis"], "设计或剪辑已变化，已取得观察保留，其余旧窗口尚未提交，请检查当前版本");
                const bool compare = !args["reference_media_id"].toString().isEmpty();
                Object reference, referenceSource;
                QString referenceFile;
                double referenceStart = 0, referenceEnd = 0;
                if (compare) {
                    reference = store.medium(args["reference_media_id"].toString(), pid);
                    referenceFile = store.mediaPath(reference["id"].toString(), pid);
                    need(reference["kind"] == "video" && fileHash(referenceFile) == reference["sha256"], "对照原片需为当前项目实际视频且SHA一致");
                    referenceSource = probeMedia(referenceFile, ffmpeg(), cancel);
                    referenceStart = args["reference_start"].toDouble(); referenceEnd = args["reference_end"].toDouble(referenceSource["duration"].toDouble());
                    need(referenceStart >= 0 && referenceEnd > referenceStart && referenceEnd <= referenceSource["duration"].toDouble(), "对照片段区间需位于实际参考原片内");
                }
                Array ranges;
                for (const auto &value : state["design"].toObject()["timeline"].toArray()) {
                    const auto clip = value.toObject(); if (clip["track"] != "video") continue;
                    const auto sourceId = clip["media_id"].toString(); if (sourceId.isEmpty()) continue;
                    const auto source = store.medium(sourceId, pid);
                    ranges.append(Object{{"media_id", sourceId}, {"source_sha256", source["sha256"]}, {"in", clip["in"]},
                        {"out", clip["out"]}, {"timeline_start", clip["start"]}, {"shot_id", clip["shot_id"]}});
                }
                const auto globalStart = state["start"].toDouble(), globalEnd = state["end"].toDouble();
                const auto span = globalEnd - globalStart;
                auto to = qMin(globalEnd, from + 30.);
                Object input;
                for (;;) {
                    const auto observedStart = qMax(globalStart, from - .5);
                    if (progress) progress("抽取成片实际像素 · " + QString::number(observedStart, 'f', 2) + "–" + QString::number(to, 'f', 2) + "秒");
                    const auto maximumFrames = compare ? 32 : 48;
                    const auto count = qBound(2, int(std::ceil(maximumFrames * (to - observedStart) / qMin(30., span))), maximumFrames);
                    Object observation{{"schema", "film-review-input/1"}, {"media_id", medium["id"]}, {"source_sha256", medium["sha256"]},
                        {"design_basis", state["design_basis"]}, {"duration", state["source"].toObject()["duration"]}, {"start", observedStart}, {"end", to},
                        {"frames", sampleFrames(file, ffmpeg(), state["source"].toObject(), observedStart, to, count, 512 * 1024, "output", cancel)},
                        {"adopted_ranges", ranges}};
                    const auto anchors = pastAnchors(store, state["anchor_bank"].toArray(), observedStart, medium["sha256"].toString());
                    observation["anchor_frames"] = anchors["frames"]; observation["anchor_selection"] = anchors["selection"];
                    input = {{"stage", "P6"}, {"current_project", state["current_project"]}, {"design", state["design"]}, {"observation", observation}};
                    if (compare) {
                        const auto referenceSpan = referenceEnd - referenceStart;
                        const auto start = qMax(referenceStart, referenceStart + referenceSpan * (from - globalStart) / span - .5);
                        const auto end = referenceStart + referenceSpan * (to - globalStart) / span;
                        const auto count = qBound(2, int(std::ceil(32 * (end - start) / referenceSpan)), 32);
                        input["benchmark_observation"] = Object{{"schema", "film-review-benchmark/1"}, {"media_id", reference["id"]},
                            {"source_sha256", reference["sha256"]}, {"duration", referenceSource["duration"]}, {"start", start}, {"end", end},
                            {"purpose", "比较各自实际样本中观看、动作知情、剪辑与声音信息的呈现。两段时间独立，分窗只为传输，不假定情节或动作同步。"},
                            {"frames", sampleFrames(referenceFile, ffmpeg(), referenceSource, start, end, count, 512 * 1024, "reference", cancel)}};
                    }
                    qsizetype inlineBytes = 0, images = 0;
                    for (const auto &key : {"observation", "benchmark_observation"})
                        for (const auto &field : {"frames", "anchor_frames"})
                            for (const auto &frame : input.value(key).toObject()[field].toArray()) { inlineBytes += frame.toObject()["image_url"].toString().toUtf8().size(); ++images; }
                    if (images <= 64 && inlineBytes <= 4 * 1024 * 1024 && json(input).size() <= 5 * 1024 * 1024) break;
                    need(to - from > .03125, "当前设计文字或单个细节采样超出服务实际体积，当前窗口保留待核验");
                    to = from + (to - from) / 2;
                }
                auto observation = input["observation"].toObject();
                observation["audio"] = audioObservation(store, job, medium, ffmpeg(), observation["start"].toDouble(), observation["end"].toDouble(), args["transcribe"].toBool(), cancel);
                input["observation"] = observation;
                if (compare) {
                    auto benchmark = input["benchmark_observation"].toObject();
                    benchmark["audio"] = audioObservation(store, job, reference, ffmpeg(), benchmark["start"].toDouble(), benchmark["end"].toDouble(), args["transcribe"].toBool(), cancel);
                    input["benchmark_observation"] = benchmark;
                }
                need(json(input).size() <= 6 * 1024 * 1024 - 64 * 1024, "当前成片窗口超过服务实际传输体积，请缩短检查范围或精简无关设计材料");
                need(fileHash(file) == medium["sha256"], "生成观察输入时原片已变化，尚未提交当前窗口");
                pending = {{"run_id", state["run_id"].toString() + "-" + QString::number(windows.size())}, {"input", input}};
                job["film_review_pending"] = pending; store.putJob(job);
            }
            const auto observation = pending["input"].toObject()["observation"].toObject();
            summary["current_observation"] = Object{{"source_sha256", observation["source_sha256"]},
                {"coverage", coverage(observation)}, {"audio", observation["audio"]}};
            summary["phase"] = "pending";
            record(store, job, summary);
            need(!owner.isEmpty() && !session["identity_epoch"].toString().isEmpty(), "请先登录账号后使用独立成片语义审查，已有技术与音轨证据保留");
            if (progress) progress("账号独立成片语义审查 · 按原币账本计费 · 等待原请求");
            const auto input = pending["input"].toObject();
            need(store.setting("canvas-session")["account_id"].toString() == owner, "成片审查账号已变化，原请求保留，请沿原账号恢复");
            job["film_review_dispatched"] = true; store.putJob(job);
            const auto response = ProtectedDirector::review(store, pending["run_id"].toString(), "film_review", input, cancel, protectedTransport_);
            ProtectedDirector::mergeUsage(job, response["service_usage"].toArray());
            job["film_review_terminal_receipt"] = response["source_receipt_key"];
            job.remove("film_review_pending"); store.putJob(job);
            const auto parsed = QJsonDocument::fromJson(response["content"].toString().toUtf8());
            need(parsed.isObject(), "成片语义回执JSON不完整");
            auto result = FilmReview::validate(input, parsed.object());
            result["source_receipt_key"] = response["source_receipt_key"];
            state["anchor_bank"] = anchorBank(store, state["anchor_bank"].toArray(), input, result);
            windows.append(result); state["windows"] = windows; state["next_window"] = observation["end"];
            job["film_review_state"] = state; job.remove("film_review_pending"); store.putJob(job);
            summary["windows"] = windows; summary["phase"] = "running";
            if (state["observation_protocol"] != FilmReview::protocol()) {
                summary["status"] = "stale"; summary["phase"] = "complete";
                summary["error"] = "原成片观察协议已更新，旧请求已回收并保留，当前版本需重新观察";
                record(store, job, summary); return job["result"].toObject()["semantic"].toObject();
            }
            bool changedSource = !QFileInfo::exists(file) || fileHash(file) != medium["sha256"];
            if (input.contains("benchmark_observation")) {
                const auto benchmark = input["benchmark_observation"].toObject();
                const auto referencePath = store.mediaPath(benchmark["media_id"].toString(), pid);
                changedSource |= !QFileInfo::exists(referencePath) || fileHash(referencePath) != benchmark["source_sha256"];
            }
            if (changedSource) {
                summary["status"] = "stale"; summary["phase"] = "complete";
                summary["error"] = "原片或对照原件已变化，已回收的原请求观察保留，其余窗口尚未提交";
                record(store, job, summary);
                return job["result"].toObject()["semantic"].toObject();
            }
            record(store, job, summary);
        }
        need(fileHash(file) == medium["sha256"], "成片审查期间原件已变化，原观察保留为待核对");
        bool failed = false;
        for (const auto &window : windows) failed |= window.toObject()["status"] == "needs_repair";
        summary["status"] = failed ? "needs_repair" : "observations_recorded";
        summary["phase"] = "complete";
    } catch (const std::exception &error) {
        if (const auto failure = dynamic_cast<const ServiceFailure *>(&error)) {
            ProtectedDirector::mergeUsage(job, failure->diagnostic["service_usage"].toArray());
            if (!failure->uncertain && QStringList{"completed", "unverified", "failed", "rejected"}.contains(failure->diagnostic["status"].toString())) {
                job["film_review_terminal_receipt"] = failure->diagnostic["source_receipt_key"];
                job.remove("film_review_pending");
            }
        }
        summary["error"] = Access::publicText(QString::fromUtf8(error.what()));
        summary["phase"] = job.value("film_review_pending").toObject().isEmpty() ? "complete" : "pending";
        record(store, job, summary);
        throw;
    }
    record(store, job, summary);
    return job["result"].toObject()["semantic"].toObject();
}
