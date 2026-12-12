#include "audio-inspection.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
void need(bool value, const QString &message) {
    if (!value) throw Failure(message);
}
QString fileHash(const QString &path, const Cancel &cancel, const QElapsedTimer &elapsed) {
    QFile file(path);
    need(file.open(QIODevice::ReadOnly), "音轨检查无法读取源文件");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        need(!cancel || !cancel->load(), "音轨检查已停止");
        need(elapsed.elapsed() < 180000, "音轨检查超时，请缩短检查区间");
        const auto block = file.read(1024 * 1024);
        need(!block.isEmpty() || file.error() == QFileDevice::NoError, "音轨检查源文件校验失败");
        hash.addData(block);
    }
    return QString::fromLatin1(hash.result().toHex());
}
double db(double amplitude) {
    return 20 * std::log10(qMax(amplitude, 1e-8));
}
double normalizedEnd(const QString &file, const QString &ffmpeg, const Cancel &cancel,
                     const QElapsedTimer &elapsed) {
    QProcess packets;
    packets.start(ffmpeg, {"-hide_banner", "-nostdin", "-loglevel", "info", "-xerror", "-debug_ts",
        "-copyts", "-start_at_zero", "-i", file, "-map", "0:v:0?", "-map", "0:a:0?",
        "-c", "copy", "-f", "null", "-"});
    need(packets.waitForStarted(10000), "音轨时间原点检查无法启动");
    QByteArray pending;
    double end = 0;
    bool damaged = false;
    const QRegularExpression timestamp("muxer <- .*?pts_time:([0-9.eE+\\-]+).*?duration_time:([0-9.eE+\\-]+)");
    auto consume = [&] {
        pending.append(packets.readAllStandardError());
        packets.readAllStandardOutput();
        auto lastNewline = pending.lastIndexOf('\n');
        if (lastNewline < 0) return;
        const auto lines = QString::fromUtf8(pending.left(lastNewline + 1)).split('\n');
        pending.remove(0, lastNewline + 1);
        for (const auto &line : lines) {
            const auto time = timestamp.match(line);
            if (time.hasMatch()) end = qMax(end, time.captured(1).toDouble() + time.captured(2).toDouble());
            if (line.startsWith('[') && (line.contains("File ended prematurely") || line.contains("Invalid data") ||
                                        line.contains("corrupt", Qt::CaseInsensitive)))
                damaged = true;
        }
    };
    try {
        while (packets.state() != QProcess::NotRunning) {
            need(!cancel || !cancel->load(), "音轨检查已停止");
            need(elapsed.elapsed() < 180000, "音轨检查超时，请缩短检查区间");
            packets.waitForReadyRead(50);
            consume();
        }
        consume();
        need(packets.exitStatus() == QProcess::NormalExit && packets.exitCode() == 0 && !damaged && end > 0,
             "无法取得完整的归一化媒体时间范围");
    } catch (...) {
        packets.kill();
        packets.waitForFinished(3000);
        throw;
    }
    return end;
}
}

AudioDecodeWindow audioDecodeWindow(double start, double end, int sampleRate) {
    need(std::isfinite(start) && std::isfinite(end) && start >= 0 && end > start && sampleRate > 0,
         "音轨解码区间无效");
    const double seek = qMax(0., start - 2.);
    return {seek, end - seek,
        QString("asetpts=PTS-%1/TB,aresample=%2:async=1:first_pts=0,atrim=start=%3:end=%4,asetpts=PTS-STARTPTS")
            .arg(seek, 0, 'f', 6).arg(sampleRate).arg(start - seek, 0, 'f', 6).arg(end - seek, 0, 'f', 6)};
}

Object inspectAudio(const QString &file, const QString &ffmpeg, const Object &options,
                    const Cancel &cancel) {
    QElapsedTimer elapsed;
    elapsed.start();
    need(!cancel || !cancel->load(), "音轨检查已停止");
    const auto hash = fileHash(file, cancel, elapsed);
    const auto source = probeMedia(file, ffmpeg, cancel);
    Object result{{"schema", "fbwx-audio-observation/1"}, {"source_sha256", hash},
        {"source", source}, {"listening", "NOT_LISTENED_NOT_ADOPTED"},
        {"method", "decoded_stereo_pcm_windows"}, {"sample_rate", 16000},
        {"analysis_channels", 2}, {"channel_mapping", "ffmpeg_stereo_downmix"},
        {"note", "幅度、静音和瞬变来自16kHz立体声分析信号，峰值为重采样后的采样峰值。发声者、台词正确性、主客观听点、遮蔽及情绪效果需结合实际听检。"}};
    if (!source["audio"].toBool()) {
        result["status"] = "no_audio_track";
        return result;
    }
    for (const auto key : {"start", "end", "window_ms", "silence_dbfs"})
        need(!options.contains(key) || options[key].isDouble(), "音轨检查参数需为数字");
    const bool shifted = std::abs(source["start_time"].toDouble()) > .000001;
    const double duration = shifted ? normalizedEnd(file, ffmpeg, cancel, elapsed) : source["duration"].toDouble();
    const double start = options["start"].toDouble();
    const double end = options["end"].toDouble(duration);
    const double requestedWindow = options["window_ms"].toDouble(100);
    const double silence = options["silence_dbfs"].toDouble(-50);
    need(qIsFinite(duration) && duration > 0 && qIsFinite(start) && qIsFinite(end) &&
        start >= 0 && end > start && end <= duration + .001, "音轨检查区间需位于素材实际时长内");
    need(qIsFinite(requestedWindow) && requestedWindow >= 10 && requestedWindow <= 2000,
        "音轨检查窗口支持10至2000毫秒");
    need(qIsFinite(silence) && silence >= -100 && silence <= -6, "静音线索阈值支持-100至-6 dBFS");
    constexpr int rate = 16000;
    const int framesPerWindow = qMax(int(std::ceil(requestedWindow * rate / 1000)),
                                    int(std::ceil((end - start) * rate / 240)));
    result["start"] = start;
    result["normalized_media_duration"] = duration;
    result["source_time_origin"] = source["start_time"].toDouble();
    result["requested_end"] = end;
    result["window_ms"] = framesPerWindow * 1000.0 / rate;
    result["requested_window_ms"] = requestedWindow;
    result["maximum_windows"] = 240;
    result["detail_hint"] = "整段最多返回240个窗口，缩短start/end区间可提高事件时点分辨率。";
    result["silence_dbfs"] = silence;
    result["alignment"] = "container_time_origin_with_timestamp_gap_filling";
    result["timestamp_gap_filling"] = true;
    const auto decode = audioDecodeWindow(start, end);
    result["decoder_seek_start"] = decode.seekStart;
    result["decoder_preroll_seconds"] = start - decode.seekStart;
    QProcess decoder;
    // Decode codec preroll before the requested interval. Random AAC seeks can
    // otherwise lose the first packet and measure gap filling as source silence.
    // Work relative to this bounded seek so late-film checks do not synthesize
    // all preceding time before trimming the requested samples.
    decoder.start(ffmpeg, {"-hide_banner", "-nostdin", "-loglevel", "error", "-xerror", "-copyts", "-start_at_zero",
        "-ss", QString::number(decode.seekStart, 'f', 6),
        "-i", file, "-t", QString::number(decode.duration, 'f', 6), "-map", "0:a:0", "-vn",
        "-ac", "2", "-af", decode.filter, "-ar", QString::number(rate), "-f", "f32le", "-c:a", "pcm_f32le", "-"});
    need(decoder.waitForStarted(10000), "音轨解码器无法启动");
    QByteArray pending, errors;
    Array windows, silentRegions, onsets;
    QList<Object> rises;
    qint64 totalFrames = 0, totalClipped = 0;
    int windowFrames = 0;
    double sumLeft = 0, sumRight = 0, sumMono = 0, peak = 0, totalPeak = 0;
    double previousDb = -160;
    qint64 silentStartFrame = -1;
    auto flush = [&] {
        if (!windowFrames) return;
        const double left = std::sqrt(sumLeft / windowFrames);
        const double right = std::sqrt(sumRight / windowFrames);
        const double combined = std::sqrt((sumLeft + sumRight) / (2 * windowFrames));
        const double mix = std::sqrt(sumMono / windowFrames);
        const double from = start + (totalFrames - windowFrames) / double(rate);
        const double to = start + totalFrames / double(rate);
        const double level = db(combined);
        windows.append(Object{{"start", from}, {"end", to}, {"left_rms_dbfs", db(left)},
            {"right_rms_dbfs", db(right)}, {"rms_dbfs", level}, {"peak_dbfs", db(peak)},
            {"mono_rms_dbfs", db(mix)}, {"mono_cancellation_candidate", level > -45 && db(mix) < level - 18}});
        const auto firstFrame = totalFrames - windowFrames;
        if (level <= silence && silentStartFrame < 0) silentStartFrame = firstFrame;
        if (level > silence && silentStartFrame >= 0) {
            if (firstFrame - silentStartFrame >= rate / 5)
                silentRegions.append(Object{{"start", start + silentStartFrame / double(rate)}, {"end", from}});
            silentStartFrame = -1;
        }
        if (windows.size() > 1 && level > -45 && level - previousDb >= 8)
            rises.append(Object{{"time", from}, {"rise_db", level - previousDb}, {"rms_dbfs", level}});
        previousDb = level;
        windowFrames = 0;
        sumLeft = sumRight = sumMono = peak = 0;
    };
    auto consume = [&] {
        pending.append(decoder.readAllStandardOutput());
        errors.append(decoder.readAllStandardError());
        if (errors.size() > 64000) errors = errors.right(64000);
        const auto available = pending.size() / 8 * 8;
        for (qsizetype offset = 0; offset < available; offset += 8) {
            float left, right;
            std::memcpy(&left, pending.constData() + offset, sizeof(float));
            std::memcpy(&right, pending.constData() + offset + 4, sizeof(float));
            need(std::isfinite(left) && std::isfinite(right), "音轨含非有限采样值");
            sumLeft += double(left) * left;
            sumRight += double(right) * right;
            const double mono = (double(left) + right) / 2;
            sumMono += mono * mono;
            const double maximum = qMax(std::abs(double(left)), std::abs(double(right)));
            peak = qMax(peak, maximum);
            totalPeak = qMax(totalPeak, maximum);
            totalClipped += maximum >= .999;
            ++totalFrames;
            if (++windowFrames == framesPerWindow) flush();
        }
        pending.remove(0, available);
    };
    try {
        while (decoder.state() != QProcess::NotRunning) {
            if (cancel && cancel->load()) throw Failure("音轨检查已停止");
            need(elapsed.elapsed() < 180000, "音轨检查超时，请缩短检查区间");
            decoder.waitForReadyRead(50);
            consume();
        }
        consume();
        need(decoder.exitStatus() == QProcess::NormalExit && decoder.exitCode() == 0,
             "音轨完整解码失败 " + QString::fromUtf8(errors).right(600));
        need(errors.trimmed().isEmpty(), "音轨解码报告错误 " + QString::fromUtf8(errors).right(600));
        need(pending.isEmpty(), "指定区间存在不完整音频采样");
        flush();
    } catch (...) {
        decoder.kill();
        decoder.waitForFinished(3000);
        throw;
    }
    const double actualEnd = start + totalFrames / double(rate);
    if (silentStartFrame >= 0 && totalFrames - silentStartFrame >= rate / 5)
        silentRegions.append(Object{{"start", start + silentStartFrame / double(rate)}, {"end", actualEnd}});
    std::sort(rises.begin(), rises.end(), [](const Object &a, const Object &b) {
        return a["rise_db"].toDouble() > b["rise_db"].toDouble();
    });
    for (const auto &rise : rises.mid(0, 24)) onsets.append(rise);
    need(fileHash(file, cancel, elapsed) == hash, "音轨检查期间源文件已变化");
    const bool complete = std::abs(totalFrames - qRound64((end - start) * rate)) <= 32;
    result["status"] = totalFrames == 0 ? "no_samples_in_range" : complete ? "measured" : "partial";
    result["complete_interval"] = complete;
    result["decoded_frames"] = totalFrames;
    result["actual_end"] = actualEnd;
    result["windows"] = windows;
    result["silence_candidates"] = silentRegions;
    result["amplitude_rise_candidates"] = onsets;
    result["peak_dbfs"] = db(totalPeak);
    result["sample_peak_clipping_candidates"] = totalClipped;
    result["elapsed_ms"] = elapsed.elapsed();
    return result;
}
