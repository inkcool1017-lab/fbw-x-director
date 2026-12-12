#include "edit-plan.h"
#include "engine.h"
#include "audio-inspection.h"
#include "asset-inspection.h"
#include "model-selection.h"
#include <QtGui/QImage>
#include <QtGui/QFontMetrics>
#include <windows.h>
#include <cmath>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
Object find(const Array &items, const QString &id) {
    for (const auto &value : items) if (value.toObject()["id"] == id) return value.toObject();
    return {};
}
void rejected(const std::function<void()> &body, const QString &contains = {}) {
    try { body(); } catch (const std::exception &error) {
        need(contains.isEmpty() || QString::fromUtf8(error.what()).contains(contains),
             "失败未准确指出问题 · " + QString::fromUtf8(error.what()));
        return;
    }
    throw Failure("异常原片绑定或不完整计划未被拒绝");
}
void process(const QString &exe, const QStringList &arguments, Array *commands = nullptr) {
    if (commands) commands->append(Object{{"executable", exe}, {"arguments", QJsonArray::fromStringList(QStringList{"-y", "-hide_banner", "-loglevel", "error"} + arguments)}});
    QProcess task;
    task.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
    task.start(exe, QStringList{"-y", "-hide_banner", "-loglevel", "error"} + arguments);
    need(task.waitForStarted(10000) && task.waitForFinished(60000) && task.exitStatus() == QProcess::NormalExit && task.exitCode() == 0,
         "本地剪辑回归媒体处理失败 · " + QString::fromUtf8(task.readAllStandardError()).right(600));
}
Object compareRms(const Object &reference, const Object &actual, int windowCount = 20) {
    const auto expected = reference["windows"].toArray(), measured = actual["windows"].toArray();
    bool matching = expected.size() == windowCount && expected.size() == measured.size() &&
        reference["analysis_channels"] == actual["analysis_channels"] && reference["sample_rate"] == actual["sample_rate"] &&
        reference["decoded_frames"] == actual["decoded_frames"];
    double maximum = 0; Array windows;
    for (int i = 0; i < qMin(expected.size(), measured.size()); ++i) {
        const auto before = expected[i].toObject(), after = measured[i].toObject();
        const double delta = after["rms_dbfs"].toDouble() - before["rms_dbfs"].toDouble();
        maximum = qMax(maximum, std::abs(delta));
        matching &= std::abs(before["start"].toDouble() - after["start"].toDouble()) < .00001;
        windows.append(Object{{"start", after["start"]}, {"end", after["end"]}, {"reference_rms_dbfs", before["rms_dbfs"]},
            {"actual_rms_dbfs", after["rms_dbfs"]}, {"gain_delta_db", delta}});
    }
    // Compare equivalent decoded channel/layout/rate. A silent or doubled
    // interval must fail even though mono-to-stereo rematrixing is legitimate.
    matching &= maximum < .2;
    return {{"matching", matching}, {"maximum_abs_gain_delta_db", maximum}, {"allowed_gain_delta_db", .2}, {"windows", windows}};
}
QImage frame(const QString &exe, const QString &file, const QString &path, double time) {
    process(exe, {"-ss", QString::number(time), "-i", file, "-frames:v", "1", path});
    QImage image(path); need(!image.isNull(), "实际导出帧无法解码"); return image;
}
}

Array editPlanTests(const QString &ffmpeg) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &body) {
        try { body(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    QTemporaryDir directory;
    Store store(directory.path() + "/native");
    const auto original = directory.path() + "/four-colour.mp4";
    const auto voice = directory.path() + "/tone.wav";
    QString originalSha;
    const auto evidenceRoot = QDir::cleanPath(QFileInfo(ffmpeg).absolutePath() + "/../acceptance/edit-plan-evidence");
    Array commands;
    auto preserve = [&](const QString &name, const QString &path) { writeBytes(evidenceRoot + "/" + name, readBytes(path)); };
    auto evidence = [&](const QString &name, const Object &value) { writeBytes(evidenceRoot + "/" + name, json(value, true)); };
    test("剪辑计划回归使用真实四色视频和本地音轨原件", [&] {
        process(ffmpeg, {"-f", "lavfi", "-i", "color=red:s=320x180:r=24:d=1", "-f", "lavfi", "-i", "color=green:s=320x180:r=24:d=1",
            "-f", "lavfi", "-i", "color=blue:s=320x180:r=24:d=1", "-f", "lavfi", "-i", "color=yellow:s=320x180:r=24:d=1",
            "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=4",
            "-filter_complex", "[0:v][1:v][2:v][3:v]concat=n=4:v=1:a=0[v]", "-map", "[v]", "-map", "4:a", "-c:a", "aac", "-c:v", "mpeg4",
            "-q:v", "4", "-pix_fmt", "yuv420p", "-threads", "2", original}, &commands);
        process(ffmpeg, {"-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=4", "-c:a", "pcm_s16le", voice}, &commands);
        const auto actual = probeMedia(original, ffmpeg);
        need(actual["kind"] == "video" && std::abs(actual["duration"].toDouble() - 4) < .01, "合成原片实际时长不符");
        process(ffmpeg, {"-v", "error", "-i", original, "-f", "null", "-"});
        originalSha = QString::fromLatin1(QCryptographicHash::hash(readBytes(original), QCryptographicHash::Sha256).toHex());
        preserve("synthetic-four-colour-original.mp4", original); preserve("synthetic-mono-dialogue.wav", voice);
        evidence("source-provenance.json", {{"synthetic_fixture", true}, {"source_sha256", originalSha}, {"source_metadata", actual},
            {"ffmpeg_sha256", QString::fromLatin1(QCryptographicHash::hash(readBytes(ffmpeg), QCryptographicHash::Sha256).toHex())}, {"actual_test_processes", commands}});
    });
    auto fixture = [&] {
        need(!originalSha.isEmpty(), "缺少真实视频回归原件");
        auto project = store.create("结构化剪辑本地回归", "本例只验证本地合成视频、题卡像素与真实区间，不代表视听艺术验收。");
        const auto pid = project["id"].toString();
        project = ModelSelection::choose(store, pid, project["revision"].toInt(), "sd2.5", {}, {{"actor", "user_interface"}});
        auto spec = project["spec"].toObject(); spec["width"] = 320; spec["height"] = 180; spec["fps"] = 24;
        const auto media = store.ingest(pid, original, probeMedia(original, ffmpeg));
        const auto audio = store.ingest(pid, voice, probeMedia(voice, ffmpeg));
        const auto binding = [&](double in, double out) { return Object{{"media_id", media["id"]}, {"in", in}, {"out", out}}; };
        auto bible = project["bible"].toObject();
        bible["edit_plan"] = Object{{"schema", "direction-edit-plan/1"}, {"clips", Array{
            Object{{"id", "T01"}, {"kind", "title"}, {"duration", .5}, {"text", "雨檐下\n本地题卡"}},
            Object{{"id", "C01"}, {"kind", "shot"}, {"shot_id", "S01"}, {"scene_id", "SC01"}, {"duration", 1}, {"source_binding", binding(1, 2)}},
            Object{{"id", "C02"}, {"kind", "shot"}, {"shot_id", "S02"}, {"scene_id", "SC01"}, {"duration", 1}, {"source_binding", binding(2, 3)}},
            Object{{"id", "B01"}, {"kind", "black"}, {"duration", .5}}
        }}};
        return store.save(pid, project["revision"].toInt(), {{"spec", spec}, {"bible", bible},
            {"scenes", Array{Object{{"id", "SC01"}, {"title", "四色合成回归"}, {"duration", 2}}}},
            {"shots", Array{Object{{"id", "S01"}, {"scene_id", "SC01"}, {"duration", 1}}, Object{{"id", "S02"}, {"scene_id", "SC01"}, {"duration", 1}}}},
            {"timeline", Array{Object{{"id", "voice"}, {"track", "effects"}, {"media_id", audio["id"]}, {"start", 0}, {"in", 0}, {"out", 4}, {"volume", .2}},
                Object{{"id", "caption"}, {"track", "subtitle"}, {"start", .5}, {"in", 0}, {"out", 1}, {"text", "原字幕保留"}}}}}, "合成隔离测试夹具");
    };
    auto mutate = [&](Object project, const std::function<void(Array &)> &change) {
        auto bible = project["bible"].toObject(), plan = bible["edit_plan"].toObject(); auto clips = plan["clips"].toArray();
        change(clips); plan["clips"] = clips; bible["edit_plan"] = plan;
        return store.save(project["id"].toString(), project["revision"].toInt(), {{"bible", bible}}, "本地剪辑边界回归");
    };
    Object assembledProject; QString exported;
    test("同一画布原片按明确逐镜入出点组接并保留题卡黑场原钟", [&] {
        auto project = fixture(); const auto result = store.assembleCut(project["id"].toString());
        assembledProject = result["project"].toObject(); const auto timeline = assembledProject["timeline"].toArray();
        need(result["status"] == "assembled" && result["missing_bindings"].toArray().isEmpty() && result["planned_duration"].toDouble() == 3 && timeline.size() == 6,
             "实际计划或声音字幕未完整保留");
        const auto first = timeline[1].toObject(), second = timeline[2].toObject();
        need(first["media_id"] == second["media_id"] && first["in"].toDouble() == 1 && second["in"].toDouble() == 2 &&
             first["start"].toDouble() == .5 && second["start"].toDouble() == 1.5 && timeline[3].toObject()["start"].toDouble() == 2.5,
             "同组原片被错误从0开始或原计划时间改变");
        need(assembledProject["assets"].toArray().isEmpty(), "不应靠虚构footage资产串联画布原片");
        need(timeline[4] == project["timeline"].toArray()[0] && timeline[5] == project["timeline"].toArray()[1], "原有非视频声音或字幕被改写");
        EditPlan::requireComplete(store, assembledProject);
    });
    test("题卡中文为实际非黑像素且黑场保持纯黑图像", [&] {
        need(!assembledProject.isEmpty(), "缺少已组接测试时间轴");
        const auto timeline = assembledProject["timeline"].toArray();
        const QImage title(store.mediaPath(timeline[0].toObject()["media_id"].toString())), black(store.mediaPath(timeline[3].toObject()["media_id"].toString()));
        need(title.size() == QSize(320, 180) && black.size() == title.size(), "图文或黑场非实际项目像素尺寸");
        QFont font("Resource Han Rounded CN"); need(QFontMetrics(font).inFont(QChar(0x96e8)), "题卡字体缺少汉字字形");
        int white = 0;
        for (int y = 0; y < title.height(); ++y) for (int x = 0; x < title.width(); ++x) {
            if (qGray(title.pixel(x, y)) > 180) ++white;
            need(qGray(black.pixel(x, y)) == 0, "计划黑场包含非黑像素");
        }
        preserve("actual-chinese-title.png", store.mediaPath(timeline[0].toObject()["media_id"].toString()));
        preserve("actual-black-card.png", store.mediaPath(timeline[3].toObject()["media_id"].toString()));
        need(white > 100 && qGray(title.pixel(0, 0)) == 0, "题卡文字未实际画入像素或被裁出画幅");
    });
    test("重复组接引用和图文媒体幂等且不会伪造审查通过", [&] {
        need(!assembledProject.isEmpty(), "缺少已组接测试时间轴");
        const auto pid = assembledProject["id"].toString(); const auto mediaBefore = store.media(pid); const auto before = assembledProject;
        const auto result = store.assembleCut(pid); assembledProject = result["project"].toObject();
        need(assembledProject == before && store.media(pid) == mediaBefore, "重复组接追加了重复媒体、片段或无意义版本");
        need(assembledProject["reviews"].toArray().isEmpty() && !result["source_review_states"].toArray().isEmpty(), "组接粗剪伪造了艺术审查记录");
        for (const auto &value : result["source_review_states"].toArray()) need(!value.toObject()["ready"].toBool(), "未审原片被自动签成通过");
        rejected([&] { exportFilm(store, assembledProject, ffmpeg, true, std::make_shared<std::atomic_bool>(false), [](const QString &) {}); }, "审查");
    });
    test("计划实际导出全时长解码保留中文题卡组内offset和尾黑场", [&] {
        need(!assembledProject.isEmpty(), "缺少已组接测试时间轴");
        const auto result = exportFilm(store, assembledProject, ffmpeg, false, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        exported = store.root() + "/exports/" + result["directory"].toString() + "/" + result["video"].toString();
        const auto actual = probeMedia(exported, ffmpeg);
        need(result["report"].toObject()["decoded"].toBool() && std::abs(actual["duration"].toDouble() - 3) <= 1.0 / 24 + .01,
             "保留4秒原音轨使3秒计划被错误延长，或尾黑场被缩短");
        const auto title = frame(ffmpeg, exported, directory.path() + "/export-title.png", .25);
        const auto green = frame(ffmpeg, exported, directory.path() + "/export-green.png", .75).pixelColor(160, 90);
        const auto blue = frame(ffmpeg, exported, directory.path() + "/export-blue.png", 1.75).pixelColor(160, 90);
        const auto black = frame(ffmpeg, exported, directory.path() + "/export-black.png", 2.75);
        need(green.green() > green.red() + 40 && green.green() > green.blue() + 40 && blue.blue() > blue.red() + 80 && blue.blue() > blue.green() + 80,
             "实际出片未使用同组原片的明确绿色/蓝色区间");
        int bright = 0; for (int y = 0; y < title.height(); ++y) for (int x = 0; x < title.width(); ++x) if (qGray(title.pixel(x, y)) > 150) ++bright;
        preserve("actual-title-offset-black-review.mp4", exported);
        preserve("actual-export-title-frame.png", directory.path() + "/export-title.png");
        evidence("title-export-report.json", result["report"].toObject());
        need(bright > 100 && qGray(black.pixel(160, 90)) < 10 && readBytes(exported).size() > 1000, "中文题卡或尾黑场没有进入实际导出");
        need(QString::fromLatin1(QCryptographicHash::hash(readBytes(original), QCryptographicHash::Sha256).toHex()) == originalSha,
             "组接或导出改写了原视频");
    });
    test("非整帧计划按累计边界执行10加9加10帧而非逐段四舍五入截尾", [&] {
        auto project = fixture(); const auto pid = project["id"].toString();
        auto bible = project["bible"].toObject();
        const QJsonValue medium = bible["edit_plan"].toObject()["clips"].toArray()[1].toObject()["source_binding"].toObject()["media_id"];
        Array clips, shots;
        for (int i = 0; i < 3; ++i) {
            const auto id = QString("S0%1").arg(i + 1);
            shots.append(Object{{"id", id}, {"scene_id", "SC01"}, {"duration", .4}});
            clips.append(Object{{"id", "C-" + id}, {"kind", "shot"}, {"scene_id", "SC01"}, {"shot_id", id}, {"duration", .4},
                {"source_binding", Object{{"media_id", medium}, {"in", i}, {"out", i + .4}}}});
        }
        bible["edit_plan"] = Object{{"schema", "direction-edit-plan/1"}, {"clips", clips}};
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}, {"shots", shots},
            {"scenes", Array{Object{{"id", "SC01"}, {"title", "累计帧量化本地回归"}, {"duration", 1.2}}}}, {"timeline", Array{}}}, "累计帧执行回归");
        project = store.assembleCut(pid)["project"].toObject(); const QJsonValue planned = project["timeline"];
        const auto result = exportFilm(store, project, ffmpeg, false, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        const auto file = store.root() + "/exports/" + result["directory"].toString() + "/" + result["video"].toString();
        const auto raw = directory.path() + "/quantized.rgb";
        process(ffmpeg, {"-i", file, "-map", "0:v:0", "-an", "-pix_fmt", "rgb24", "-fps_mode", "passthrough", "-f", "rawvideo", raw});
        const auto bytes = readBytes(raw); const qsizetype frameSize = 320 * 180 * 3;
        need(bytes.size() == frameSize * 29, "实际全解码帧数不是累计29帧");
        for (int i = 0; i < 29; ++i) {
            const auto pixel = bytes.constData() + i * frameSize + (90 * 320 + 160) * 3;
            const int red = uchar(pixel[0]), green = uchar(pixel[1]), blue = uchar(pixel[2]);
            need(i < 10 ? red > green + 80 && red > blue + 80 : i < 19 ? green > red + 40 && green > blue + 40 : blue > red + 80 && blue > green + 80,
                 "内部实际切点未在累计第10及19帧 · frame " + QString::number(i));
        }
        const auto execution = result["report"].toObject()["edit_plan_execution"].toObject(); const auto ranges = execution["clips"].toArray();
        need(execution["frame_count"].toInt() == 29 && execution["sound_clock"] == "original_plan_seconds" &&
             ranges.size() == 3 && ranges[0].toObject()["frame_count"].toInt() == 10 && ranges[1].toObject()["frame_count"].toInt() == 9 &&
             ranges[2].toObject()["frame_count"].toInt() == 10 && store.get(pid)["timeline"] == planned &&
             std::abs(execution["planned_duration"].toDouble() - 1.2) < .0001, "执行报告或保留的设计原钟/原片范围错误");
        const auto actual = probeMedia(file, ffmpeg); need(actual["audio"].toBool(), "实际摄影原片声音在单次混合链路丢失");
        process(ffmpeg, {"-v", "error", "-i", file, "-f", "null", "-"});
    });
    test("J和L剪辑保留连续独立对白并遵守显式静音和既有摄影音量", [&] {
        auto project = fixture(); const auto pid = project["id"].toString();
        auto bible = project["bible"].toObject(); const QJsonValue source = bible["edit_plan"].toObject()["clips"].toArray()[1].toObject()["source_binding"].toObject()["media_id"];
        Array clips, shots;
        for (int i = 0; i < 2; ++i) {
            const auto id = QString("S0%1").arg(i + 1); shots.append(Object{{"id", id}, {"scene_id", "SC01"}, {"duration", .6}});
            Object binding{{"media_id", source}, {"in", i}, {"out", i + .6}};
            if (i == 1) { binding["mute"] = true; binding["volume"] = .8; }
            clips.append(Object{{"id", "C-" + id}, {"kind", "shot"}, {"scene_id", "SC01"}, {"shot_id", id}, {"duration", .6}, {"source_binding", binding}});
        }
        bible["edit_plan"] = Object{{"schema", "direction-edit-plan/1"}, {"clips", clips}};
        const auto tone = store.ingest(pid, voice, probeMedia(voice, ffmpeg));
        const Object dialogue{{"id", "continuous-dialogue"}, {"track", "dialogue"}, {"media_id", tone["id"]}, {"start", 0}, {"in", 0}, {"out", 1.2}, {"volume", 1}};
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}, {"shots", shots},
            {"scenes", Array{Object{{"id", "SC01"}, {"title", "对白继续而画面转听者"}, {"duration", 1.2}}}}, {"timeline", Array{dialogue}}}, "J/L真实合成回归");
        project = store.assembleCut(pid)["project"].toObject(); auto timeline = project["timeline"].toArray();
        auto first = timeline[0].toObject(); first["volume"] = 0; timeline[0] = first;
        project = store.save(pid, project["revision"].toInt(), {{"timeline", timeline}}, "真实用户已静音摄影原声");
        project = store.assembleCut(pid)["project"].toObject(); timeline = project["timeline"].toArray();
        need(timeline[0].toObject()["volume"].toDouble(-1) == 0 && timeline[1].toObject()["volume"].toDouble(-1) == 0 && timeline[2].toObject() == dialogue,
             "组接覆盖了原音静音、重复了独立对白或改写了其时点");
        const auto result = exportFilm(store, project, ffmpeg, false, std::make_shared<std::atomic_bool>(false), [](const QString &) {});
        const auto file = store.root() + "/exports/" + result["directory"].toString() + "/" + result["video"].toString();
        const Object options{{"start", .1}, {"end", 1.1}, {"window_ms", 50}};
        const auto measured = inspectAudio(file, ffmpeg, options);
        const auto referenceAac = directory.path() + "/dialogue-reference.m4a";
        const auto referencePcm = directory.path() + "/dialogue-reference.wav";
        const QString referenceFilter = "[1:a]atrim=start=0:end=1.2,asetpts=PTS-STARTPTS,volume=1,adelay=0:all=1[a1];[0:a][a1]amix=inputs=2:duration=first:normalize=0[mix]";
        const QString length = QString::number(29.0 / 24, 'g', 12);
        auto reference = [&](const QString &codec, const QString &path) {
            process(ffmpeg, {"-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo", "-i", voice, "-filter_complex", referenceFilter,
                "-map", "[mix]", "-t", length, "-c:a", codec, path}, &commands);
        };
        reference("aac", referenceAac); reference("pcm_s16le", referencePcm);
        const auto baseline = inspectAudio(referenceAac, ffmpeg, options);
        const auto comparison = compareRms(baseline, measured);
        const Object cutOptions{{"start", .55}, {"end", .65}, {"window_ms", 10}};
        const auto cutComparison = compareRms(inspectAudio(referenceAac, ffmpeg, cutOptions), inspectAudio(file, ffmpeg, cutOptions), 10);
        const auto missing = directory.path() + "/dialogue-negative-gap.wav", doubled = directory.path() + "/dialogue-negative-doubled.wav";
        process(ffmpeg, {"-i", referencePcm, "-af", "volume=0:enable='between(t,0.55,0.65)'", "-c:a", "pcm_s16le", missing}, &commands);
        process(ffmpeg, {"-i", referencePcm, "-af", "volume=2", "-c:a", "pcm_s16le", doubled}, &commands);
        const auto missingComparison = compareRms(baseline, inspectAudio(missing, ffmpeg, options));
        const auto doubledComparison = compareRms(baseline, inspectAudio(doubled, ffmpeg, options));
        const auto rawReference = directory.path() + "/reference-16k-stereo.f32", rawActual = directory.path() + "/actual-16k-stereo.f32";
        const QStringList decodeArgs{"-af", "atrim=start=0.1:end=1.1,asetpts=PTS-STARTPTS", "-ar", "16000", "-ac", "2", "-c:a", "pcm_f32le", "-f", "f32le"};
        process(ffmpeg, QStringList{"-i", referenceAac} + decodeArgs + QStringList{rawReference}, &commands);
        process(ffmpeg, QStringList{"-i", file} + decodeArgs + QStringList{rawActual}, &commands);
        preserve("actual-jl-cut.mp4", file); preserve("same-channel-reference.m4a", referenceAac); preserve("same-channel-reference.wav", referencePcm);
        preserve("negative-dialogue-gap.wav", missing); preserve("negative-dialogue-doubled.wav", doubled);
        preserve("reference-16k-stereo.f32", rawReference); preserve("actual-16k-stereo.f32", rawActual);
        evidence("jl-pcm-comparison.json", {{"synthetic_fixture", true}, {"source", inspectAudio(voice, ffmpeg, options)},
            {"same_channel_reference", baseline}, {"actual_export", measured}, {"comparison", comparison}, {"cut_neighbourhood_10ms", cutComparison},
            {"negative_gap", missingComparison}, {"negative_doubled", doubledComparison}, {"actual_test_processes", commands},
            {"decoded_pcm_exact_equal", readBytes(rawReference) == readBytes(rawActual)}, {"timeline", timeline}, {"export_report", result["report"]},
            {"earlier_failure", "第7轮以单声道未映射的约-21dB绝对阈值判断立体声约-24dB输出，基准不等价；该轮临时媒体已删除，保留其失败报告，不宣称原件逐样本复核。"}});
        need(cutComparison["matching"].toBool(), "对白在切点前中后10毫秒PCM窗口与等价参考不符");
        need(comparison["matching"].toBool(), "对白与同通道同采样率实际参考不符 · 最大窗口增益差 " + QString::number(comparison["maximum_abs_gain_delta_db"].toDouble()));
        need(!missingComparison["matching"].toBool() && !doubledComparison["matching"].toBool(), "实际断音或叠声负例未被同基准检查检出");
        const auto before = store.media(pid);
        for (const auto &change : QList<Object>{{{"volume", 1.5}}, {{"volume", "0.5"}}, {{"mute", "true"}}}) {
            project = mutate(store.get(pid), [&](Array &items) { auto clip = items[0].toObject(), binding = clip["source_binding"].toObject();
                for (auto it = change.begin(); it != change.end(); ++it) binding[it.key()] = it.value(); clip["source_binding"] = binding; items[0] = clip; });
            rejected([&] { store.assembleCut(pid); }, "source_binding");
        }
        need(store.media(pid) == before, "无效音量输入意外生成了新媒体");
    });
    test("缺少组原片范围保留计划时槽并阻止不完整导出", [&] {
        auto project = mutate(fixture(), [](Array &clips) { auto clip = clips[1].toObject(); clip.remove("source_binding"); clips[1] = clip; });
        const auto result = store.assembleCut(project["id"].toString()); project = result["project"].toObject();
        const auto missing = result["missing_bindings"].toArray(), timeline = project["timeline"].toArray();
        need(result["status"] == "missing_bindings" && missing.size() == 1 && missing[0].toObject()["clip_id"] == "C01" &&
             missing[0].toObject()["start"].toDouble() == .5 && missing[0].toObject()["end"].toDouble() == 1.5 &&
             timeline[1].toObject()["shot_id"] == "S02" && timeline[1].toObject()["start"].toDouble() == 1.5 && result["plan_slots"].toArray().size() == 4,
             "缺失素材折叠了后续计划时钟或被默默填作摄影画面");
        rejected([&] { exportFilm(store, project, ffmpeg, false, std::make_shared<std::atomic_bool>(false), [](const QString &) {}); }, "C01");
    });
    test("缺失末镜也不能借前段或声音长度冒充完整计划", [&] {
        auto project = mutate(fixture(), [](Array &clips) { auto clip = clips[2].toObject(); clip.remove("source_binding"); clips[2] = clip; });
        project = store.assembleCut(project["id"].toString())["project"].toObject();
        rejected([&] { EditPlan::requireComplete(store, project); }, "C02");
    });
    test("摄影绑定拒绝静帧冒视频真实越界及错长区间", [&] {
        for (const auto &source : QList<Object>{{{"in", 3.5}, {"out", 4.5}}, {{"in", 1}, {"out", 2.5}}, {{"in", -1}, {"out", 0}}}) {
            const auto project = mutate(fixture(), [&](Array &clips) { auto clip = clips[1].toObject(), binding = clip["source_binding"].toObject();
                for (auto it = source.begin(); it != source.end(); ++it) binding[it.key()] = it.value(); clip["source_binding"] = binding; clips[1] = clip; });
            rejected([&] { store.assembleCut(project["id"].toString()); }, "C01");
        }
        auto project = fixture(); QImage image(320, 180, QImage::Format_RGB32); image.fill(Qt::red); const auto path = directory.path() + "/photography-still.png";
        need(image.save(path), "静帧测试编码失败"); const auto medium = store.ingest(project["id"].toString(), path, probeMedia(path, ffmpeg));
        project = mutate(project, [&](Array &clips) { auto clip = clips[1].toObject(), source = clip["source_binding"].toObject(); source["media_id"] = medium["id"]; clip["source_binding"] = source; clips[1] = clip; });
        rejected([&] { store.assembleCut(project["id"].toString()); }, "图片不能");
    });
    test("计划绑定改变后旧时间轴需重组且既有绑定不会猜为入点0", [&] {
        auto project = fixture(); const auto pid = project["id"].toString(); project = store.assembleCut(pid)["project"].toObject();
        project = mutate(project, [](Array &clips) { auto clip = clips[1].toObject(), binding = clip["source_binding"].toObject(); binding["in"] = 0; binding["out"] = 1; clip["source_binding"] = binding; clips[1] = clip; });
        rejected([&] { EditPlan::requireComplete(store, project); }, "重新组接");
        project = store.assembleCut(pid)["project"].toObject();
        project = mutate(project, [](Array &clips) { auto clip = clips[2].toObject(); clip.remove("source_binding"); clips[2] = clip; });
        const auto result = store.assembleCut(pid); project = result["project"].toObject();
        need(result["missing_bindings"].toArray().isEmpty() && project["timeline"].toArray()[2].toObject()["in"].toDouble() == 2,
             "已明确的正常时间轴区间被忽略或重置为原片开头");
    });
    test("完整采用独立原片可沿原真实全长而较长原片须明确剪点", [&] {
        auto project = fixture(); const auto pid = project["id"].toString();
        const auto one = directory.path() + "/one-second.mp4";
        process(ffmpeg, {"-i", original, "-t", "1", "-an", "-c:v", "mpeg4", "-q:v", "4", "-pix_fmt", "yuv420p", one});
        const auto medium = store.ingest(pid, one, probeMedia(one, ffmpeg));
        auto assets = Array{Object{{"id", "footage-S01"}, {"title", "真实采用独立视频"}, {"kind", "footage"}, {"shot_id", "S01"},
            {"adopted", "v1"}, {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}}}}};
        project = store.save(pid, project["revision"].toInt(), {{"assets", assets}}, "合成采用记录");
        project = mutate(project, [](Array &clips) { auto clip = clips[1].toObject(); clip.remove("source_binding"); clips[1] = clip; });
        const auto result = store.assembleCut(pid); project = result["project"].toObject();
        need(result["missing_bindings"].toArray().isEmpty() && project["timeline"].toArray()[1].toObject()["media_id"] == medium["id"], "完整独立原片没有正常贯通");
        auto other = fixture(); const auto otherId = other["id"].toString(); const auto longer = store.ingest(otherId, original, probeMedia(original, ffmpeg));
        assets = Array{Object{{"id", "footage-S01"}, {"title", "长原片"}, {"kind", "footage"}, {"shot_id", "S01"}, {"adopted", "v1"},
            {"versions", Array{Object{{"id", "v1"}, {"media_id", longer["id"]}}}}}};
        other = store.save(otherId, other["revision"].toInt(), {{"assets", assets}}, "较长原片采用记录");
        other = mutate(other, [](Array &clips) { auto clip = clips[1].toObject(); clip.remove("source_binding"); clips[1] = clip; });
        const auto missing = store.assembleCut(otherId)["missing_bindings"].toArray();
        need(missing.size() == 1 && missing[0].toObject()["reason"].toString().contains("时长不同"), "较长组片被隐式截取开头");
    });
    test("组接保留既有通过和失败原始证据并按实际新上下文回报状态", [&] {
        auto project = fixture(); const auto pid = project["id"].toString();
        const QJsonValue medium = project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray()[1].toObject()["source_binding"].toObject()["media_id"];
        Array reviews;
        for (const auto kind : {"technical", "visual", "motion", "normal_speed", "adoption"})
            reviews.append(Object{{"id", uid("synthetic-review")}, {"kind", kind}, {"media_id", medium},
                {"status", QString(kind) == "visual" ? "failed" : "passed"}, {"evidence", "合成隔离回归记录，不是实际艺术验收"}});
        project = store.save(pid, project["revision"].toInt(), {{"reviews", reviews}}, "合成审查保真回归");
        const auto originalReviews = project["reviews"].toArray(); const auto result = store.assembleCut(pid);
        need(result["project"].toObject()["reviews"].toArray() == originalReviews, "组接改写或丢弃了原始审查证据");
        const auto state = result["source_review_states"].toArray().first().toObject();
        evidence("actual-review-state-before-after.json", {{"synthetic_fixture", true}, {"before_reviews", originalReviews},
            {"after_reviews", result["project"].toObject()["reviews"]}, {"actual_current_states", result["source_review_states"]},
            {"original_context", Store::contextHash(project)}, {"assembled_context", Store::contextHash(result["project"].toObject())}});
        need(!state["ready"].toBool() && state["dimensions"].toObject()["visual"].toObject()["recorded_status"] == "failed",
             "粗剪回执误将旧上下文证据当成当前通过或隐藏旧失败");
    });
    test("Qt同对象状态新增键使用拥有值并保留三种旧审结论与真实排队时点", [&] {
        const Object original{{"contextHash", "old-context"}, {"evidence", "synthetic evidence"}, {"id", "synthetic-review"},
            {"kind", "visual"}, {"media_id", "synthetic-media"}, {"revision", 3}, {"status", "failed"}};
        auto unsafe = original;
        // Deliberate diagnostic reproduction of the pre-fix Qt proxy bug.
        unsafe["recorded_status"] = unsafe["status"]; unsafe["status"] = "stale";
        auto owned = original; owned["recorded_status"] = owned.value("status"); owned["status"] = "stale";
        auto project = fixture(); const auto pid = project["id"].toString(); const auto shot = project["shots"].toArray().first().toObject();
        const Object medium{{"id", "synthetic-media"}, {"sha256", QString(64, 'e')}, {"kind", "image"}};
        const Object asset{{"id", "synthetic-asset"}, {"kind", "character"}, {"description", "隔离状态copy回归"}};
        Array reviews{original};
        for (const auto kind : {"storyboard", "asset"}) {
            auto record = original; record["id"] = QString("synthetic-") + kind; record["kind"] = kind;
            record["target"] = QString(kind) == "storyboard" ? shot["id"] : asset["id"];
            record["design_basis"] = "old-design"; record["media_sha256"] = medium["sha256"]; reviews.append(record);
        }
        project["reviews"] = reviews;
        const auto latest = Store::latestReview(project, "visual", medium["id"].toString());
        const auto board = Store::storyboardReview(project, shot, medium), assetState = AssetReview::state(project, asset, medium);
        const auto job = store.enqueue(pid, "agent", {{"text", "仅本地状态copy测试，不启动Engine"}});
        evidence("qt-json-status-copy.json", {{"qt_version", QT_VERSION_STR}, {"original", original}, {"pre_fix_proxy_reproduction", unsafe},
            {"owned_value_control", owned}, {"actual_latest_review", latest}, {"actual_storyboard_state", board}, {"actual_asset_state", assetState},
            {"original_records", reviews}, {"unchanged_records", project["reviews"]}, {"queued_at", job["queued_at"]}, {"created", job["created"]}});
        need(owned["recorded_status"] == "failed" && original["status"] == "failed", "拥有值copy仍破坏原状态");
        for (const auto &state : {latest, board, assetState}) need(state["status"] == "stale" && state["recorded_status"] == "failed", "实际旧审状态copy仍受新增键代理索引影响");
        need(project["reviews"].toArray() == reviews && job["created"].isDouble() && job["created"] == job["queued_at"], "原审记录或真实排队时点被错误改写");
    });
    test("无新schema项目继续原有组接路径", [&] {
        auto project = fixture(); const auto pid = project["id"].toString();
        auto bible = project["bible"].toObject(); const auto mediumId = bible["edit_plan"].toObject()["clips"].toArray()[1].toObject()["source_binding"].toObject()["media_id"].toString();
        bible.remove("edit_plan"); const auto medium = store.medium(mediumId, pid);
        project = store.save(pid, project["revision"].toInt(), {{"bible", bible}, {"assets", Array{Object{{"id", "legacy-source"}, {"title", "旧采用视频"}, {"shot_id", "S01"}, {"kind", "footage"},
            {"adopted", "v1"}, {"versions", Array{Object{{"id", "v1"}, {"media_id", medium["id"]}}}}}}}}, "旧项目路径回归");
        const auto result = store.assembleCut(pid); const auto timeline = result["project"].toObject()["timeline"].toArray();
        need(result.contains("missing_shots") && !result.contains("plan_slots") && timeline.first().toObject()["in"].toDouble() == 0 &&
             timeline.first().toObject()["out"].toDouble() == 1 && !timeline.first().toObject().contains("edit_plan_clip_id"), "旧组接入口行为被改变");
    });
    return checks;
}
