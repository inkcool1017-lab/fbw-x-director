#include "audio-inspection.h"
#include <cmath>

Array audioInspectionTests(const QString &ffmpeg) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &body) {
        try { body(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false},
                                                                  {"error", error.what()}}); }
    };
    auto need = [](bool value, const QString &message) { if (!value) throw Failure(message); };
    QTemporaryDir folder;
    const auto file = folder.path() + "/stereo.wav";
    QByteArray pcm;
    QDataStream samples(&pcm, QIODevice::WriteOnly);
    samples.setByteOrder(QDataStream::LittleEndian);
    for (int frame = 0; frame < 16000; ++frame) {
        const double time = frame / 16000.0;
        const auto value = qint16(time >= .2 && time < .8 ? .5 * 32767 * std::sin(2 * 3.141592653589793 * 400 * time) : 0);
        samples << value << qint16(-value);
    }
    QByteArray wav;
    QDataStream stream(&wav, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + pcm.size());
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(2) << quint32(16000) << quint32(64000)
           << quint16(4) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(pcm.size());
    stream.writeRawData(pcm.constData(), pcm.size());
    writeBytes(file, wav);
    Object observation;
    test("音轨实际解码保留全区间及哈希并维持听检待验", [&] {
        observation = inspectAudio(file, ffmpeg);
        need(observation["status"] == "measured" && observation["decoded_frames"].toInt() == 16000 &&
             observation["windows"].toArray().size() == 10 &&
             observation["source_sha256"] == QString::fromLatin1(QCryptographicHash::hash(wav, QCryptographicHash::Sha256).toHex()) &&
             observation["listening"] == "NOT_LISTENED_NOT_ADOPTED", "实际采样、版本或证据范围错误");
    });
    test("左右反相仍保留双声道能量及单声道抵消线索", [&] {
        need(observation["windows"].toArray().size() > 3, "缺少真实音轨测量");
        const auto window = observation["windows"].toArray()[3].toObject();
        need(window["mono_cancellation_candidate"].toBool() &&
             std::abs(window["rms_dbfs"].toDouble() + 9.031) < .1, "立体声音轨被单声道抵消掩盖");
    });
    test("静音与幅度激增按真实时点报告", [&] {
        need(!observation["amplitude_rise_candidates"].toArray().isEmpty(), "缺少幅度激增测量");
        const auto silence = observation["silence_candidates"].toArray();
        need(silence.size() == 2 &&
             std::abs(silence[1].toObject()["start"].toDouble() - .8) < .001 &&
             std::abs(silence[1].toObject()["end"].toDouble() - 1) < .001 &&
             std::abs(observation["amplitude_rise_candidates"].toArray().first().toObject()["time"].toDouble() - .2) < .01,
             "音轨事件时点错误");
    });
    test("局部音轨检查使用全片绝对时点", [&] {
        const auto value = inspectAudio(file, ffmpeg, {{"start", .3}, {"end", .7}, {"window_ms", 50}});
        need(value["decoded_frames"].toInt() == 6400 &&
             std::abs(value["windows"].toArray().first().toObject()["start"].toDouble() - .3) < .001 &&
             std::abs(value["actual_end"].toDouble() - .7) < .001, "局部时点或采样长度错误");
    });
    test("异常区间及窗口输入被拒绝", [&] {
        for (const auto &options : QList<Object>{{{"start", -.1}}, {{"end", 2}}, {{"window_ms", 0}}, {{"start", "bad"}}}) {
            bool failed = false;
            try { inspectAudio(file, ffmpeg, options); } catch (const Failure &) { failed = true; }
            need(failed, "无效音轨检查参数被接受");
        }
    });
    test("停止信号可中止音轨检查", [&] {
        bool failed = false;
        try { inspectAudio(file, ffmpeg, {}, std::make_shared<std::atomic_bool>(true)); }
        catch (const Failure &) { failed = true; }
        need(failed, "停止信号被忽略");
    });
    auto generate = [&](const QStringList &arguments) {
        QProcess process;
        process.start(ffmpeg, QStringList{"-y", "-hide_banner", "-loglevel", "error"} + arguments);
        need(process.waitForStarted(10000) && process.waitForFinished(30000) && process.exitCode() == 0,
             "音轨时间回归样例创建失败 " + QString::fromUtf8(process.readAllStandardError()).right(300));
    };
    test("局部AAC首窗按有界预滚与连续解码参考保持实际幅度和时点", [&] {
        const auto encoded = folder.path() + "/continuous.m4a", reference = folder.path() + "/decoded.wav";
        generate({"-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=6", "-ac", "2", "-c:a", "aac", encoded});
        generate({"-i", encoded, "-ac", "2", "-ar", "16000", "-c:a", "pcm_f32le", reference});
        Array evidence; bool matching = true;
        for (double start : {.55, 3.55}) {
            const Object options{{"start", start}, {"end", start + .1}, {"window_ms", 10}};
            const auto actual = inspectAudio(encoded, ffmpeg, options), baseline = inspectAudio(reference, ffmpeg, options);
            const auto measured = actual["windows"].toArray(), expected = baseline["windows"].toArray();
            double maximum = 0;
            for (int index = 0; index < qMin(measured.size(), expected.size()); ++index)
                maximum = qMax(maximum, std::abs(measured[index].toObject()["rms_dbfs"].toDouble() - expected[index].toObject()["rms_dbfs"].toDouble()));
            evidence.append(Object{{"actual", actual}, {"continuous_decode_reference", baseline}, {"maximum_gain_delta_db", maximum}});
            matching &= measured.size() == 10 && measured.size() == expected.size() && maximum < .01 &&
                actual["decoded_frames"] == baseline["decoded_frames"] &&
                std::abs(actual["actual_end"].toDouble() - start - .1) < .0001 &&
                actual["decoder_preroll_seconds"].toDouble() <= 2.000001;
        }
        const auto path = QDir::cleanPath(QFileInfo(ffmpeg).absolutePath() + "/../acceptance/audio-seek-evidence");
        writeBytes(path + "/continuous.m4a", readBytes(encoded)); writeBytes(path + "/decoded-reference.wav", readBytes(reference));
        writeBytes(path + "/aac-window-comparison.json", json(Object{{"synthetic", true}, {"windows", evidence}}, true));
        need(matching, "随机AAC起点制造首窗静音、偏移或无界预滚");
    });
    const auto delayed = folder.path() + "/delayed.mkv";
    test("晚两秒启动的音轨保持视频时间对齐", [&] {
        generate({"-f", "lavfi", "-i", "color=c=black:s=64x64:r=10:d=4", "-itsoffset", "2",
            "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=16000:duration=2",
            "-map", "0:v:0", "-map", "1:a:0", "-c:v", "mpeg4", "-c:a", "pcm_s16le", delayed});
        const auto value = inspectAudio(delayed, ffmpeg);
        const auto windows = value["windows"].toArray();
        need(value["complete_interval"].toBool() && std::abs(value["actual_end"].toDouble() - 4) < .01 &&
             windows.size() == 40 && windows[19].toObject()["rms_dbfs"].toDouble() < -100 &&
             windows[20].toObject()["rms_dbfs"].toDouble() > -40, "延迟音轨被提前到视频零秒");
        const auto segment = inspectAudio(delayed, ffmpeg, {{"start", 1.5}, {"end", 3}});
        const auto local = segment["windows"].toArray();
        need(local.size() == 15 && local[4].toObject()["rms_dbfs"].toDouble() < -100 &&
             local[5].toObject()["rms_dbfs"].toDouble() > -40 &&
             std::abs(local[5].toObject()["start"].toDouble() - 2) < .001, "局部延迟音轨时间偏移");
    });
    test("视频尾部超出实际音轨时返回区间覆盖不足", [&] {
        const auto early = folder.path() + "/early.mkv";
        generate({"-f", "lavfi", "-i", "color=c=black:s=64x64:r=10:d=4", "-i", file,
            "-map", "0:v:0", "-map", "1:a:0", "-c:v", "mpeg4", "-c:a", "pcm_s16le", early});
        const auto value = inspectAudio(early, ffmpeg);
        need(value["status"] == "partial" && !value["complete_interval"].toBool() &&
             std::abs(value["actual_end"].toDouble() - 1) < .01, "尾部缺口被误报完整测量");
    });
    test("非零公共时间原点按真实包时点归一化范围", [&] {
        const auto shifted = folder.path() + "/nonzero-origin.mkv";
        generate({"-copyts", "-i", delayed, "-map", "0", "-c", "copy", "-output_ts_offset", "10", shifted});
        const auto value = inspectAudio(shifted, ffmpeg);
        const auto windows = value["windows"].toArray();
        need(std::abs(value["source_time_origin"].toDouble() - 10) < .01 &&
             std::abs(value["normalized_media_duration"].toDouble() - 4) < .01 &&
             value["status"] == "measured" && windows.size() == 40 &&
             windows[19].toObject()["rms_dbfs"].toDouble() < -100 &&
             windows[20].toObject()["rms_dbfs"].toDouble() > -40, "时间原点偏移导致错误的默认检查范围");
    });
    test("没有音轨的媒体明确返回无音轨状态", [&] {
        const auto silent = folder.path() + "/video-only.mkv";
        generate({"-f", "lavfi", "-i", "color=c=black:s=64x64:r=10:d=1", "-an", "-c:v", "mpeg4", silent});
        const auto value = inspectAudio(silent, ffmpeg);
        need(value["status"] == "no_audio_track" && value["listening"] == "NOT_LISTENED_NOT_ADOPTED",
             "无音轨被误记已听检");
    });
    test("被截断的容器不能以成功退出码冒充完整解码", [&] {
        need(QFileInfo(delayed).isFile(), "缺少延迟音轨样例");
        const auto truncated = folder.path() + "/truncated.mkv";
        auto bytes = readBytes(delayed);
        need(bytes.size() > 5000, "容器样例不足以测试截断");
        bytes.chop(4096);
        writeBytes(truncated, bytes);
        bool failed = false;
        try { inspectAudio(truncated, ffmpeg); } catch (const Failure &) { failed = true; }
        need(failed, "截断解码错误被忽略");
    });
    test("无效解码器路径产生可恢复失败", [&] {
        bool failed = false;
        try { inspectAudio(file, folder.path() + "/missing.exe"); } catch (const Failure &) { failed = true; }
        need(failed, "缺失解码器被误接受");
    });
    return checks;
}
