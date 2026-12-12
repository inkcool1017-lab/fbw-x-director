#include "companion.h"
#include "archive.h"
#include <algorithm>
#include <cmath>

namespace {
void waitFor(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
}
Array companionTests(Archive &archive, const QString &directory) {
    Array checks;
    auto record = [&](const QString &name, bool passed, Object details = {}) {
        details["name"] = name; details["passed"] = passed; checks.append(details);
    };
    auto companion = archive.companion_;
    const auto project = archive.store_.create("Claude角色坐姿与停帧验证");
    archive.setProjects(archive.store_.projects(), project);
    archive.moveCamera(0, 0, false);
    archive.closeRecord();
    archive.setFixedSize(1440, 940);
    archive.layoutControls();
    waitFor(80);
    companion->pause();
    const QImage sheet(":/companions/claude.png");
    record("四态fallback使用已确认v3透明PNG", sheet.size() == QSize(1278, 1230) && sheet.hasAlphaChannel() &&
        qAlpha(sheet.pixel(0, 0)) == 0 && companion->frames_[0].image.size() == QSize(639, 615),
        {{"sheet_width", sheet.width()}, {"sheet_height", sheet.height()}, {"resource", ":/companions/claude.png"}});
    bool pixels = true;
    Array supports;
    for (int index = 0; index < 4; ++index) {
        const auto &frame = companion->frames_[index];
        const auto point = frame.seat.toPoint();
        const int alpha = qAlpha(frame.image.pixel(point));
        pixels &= alpha > 180 && frame.bounds.top() < point.y() && frame.bounds.bottom() > point.y() + 80;
        supports.append(Object{{"frame", index}, {"seat_x", point.x()}, {"seat_y", point.y()}, {"seat_alpha", alpha},
            {"feet_below_source_pixels", frame.bounds.bottom() - point.y()}});
    }
    record("四帧坐姿锚点均落在真实实体像素且双脚悬在线下", pixels, {{"frames", supports}});
    int originalFrames = 0;
    bool atlasPixels = true;
    QSet<QByteArray> originals;
    for (int clip = 0; clip < 3; ++clip) {
        const auto &sequence = companion->clips_[clip];
        originalFrames += sequence.frames.size();
        QImage contact(8 * 140, 170, QImage::Format_ARGB32_Premultiplied); contact.fill(QColor("#eee7d8"));
        QPainter contactPainter(&contact); contactPainter.setRenderHint(QPainter::SmoothPixmapTransform);
        contactPainter.setPen(QColor("#aaa28e")); contactPainter.drawLine(0, 125, contact.width(), 125);
        for (int index = 0; index < sequence.frames.size(); ++index) {
            const auto &frame = sequence.frames[index];
            atlasPixels &= qAlpha(frame.image.pixel(frame.seat.toPoint())) > 180;
            originals.insert(QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char *>(frame.image.constBits()), frame.image.sizeInBytes()), QCryptographicHash::Sha256));
            const double factor = 106 / 553. * frame.normalization;
            const QRectF target(QPointF(index * 140 + 70, 125) + (QPointF(frame.bounds.topLeft()) - frame.seat) * factor,
                QSizeF(frame.bounds.size()) * factor);
            contactPainter.drawImage(target, frame.image, frame.bounds);
        }
        contactPainter.end(); contact.save(directory + QString("/companion-atlas-%1.png").arg(clip));
    }
    record("三个连续动作atlas提供24张独立原画并逐帧校准坐线", originalFrames == 24 && originals.size() == 24 && atlasPixels,
        {{"original_frames", originalFrames}, {"unique_originals", originals.size()}, {"grid", "4x2"}, {"fractional_cell_boundaries", true}});
    companion->clip_ = Companion::IdleClip; companion->reverseClip_ = false;
    companion->target_ = Companion::Awake; companion->weights_ = {{1, 0, 0, 0}};
    companion->clipClock_.restart();
    waitFor(450);
    companion->pause();
    const double opacityDpr = companion->devicePixelRatioF();
    const QSize opacitySize(qCeil(companion->width() * opacityDpr), qCeil(companion->height() * opacityDpr));
    std::array<QImage, 3> opacityFrames;
    for (auto &image : opacityFrames) {
        image = QImage(opacitySize, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(opacityDpr); image.fill(Qt::transparent);
    }
    for (int index = 0; index < 2; ++index) {
        QPainter painter(&opacityFrames[index]); painter.setRenderHint(QPainter::SmoothPixmapTransform);
        companion->drawFrame(painter, companion->clips_[Companion::IdleClip].frames[index], 1, false);
    }
    { QPainter painter(&opacityFrames[2]); companion->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren); }
    int opaqueSamples = 0, fadedSamples = 0;
    for (int y = 0; y < opacitySize.height(); ++y) for (int x = 0; x < opacitySize.width(); ++x) {
        if (qAlpha(opacityFrames[0].pixel(x, y)) < 250 || qAlpha(opacityFrames[1].pixel(x, y)) < 250) continue;
        ++opaqueSamples;
        fadedSamples += qAlpha(opacityFrames[2].pixel(x, y)) < 248;
    }
    opacityFrames[2].save(directory + "/companion-opacity-half-blend.png");
    record("连续原画半程插值保持实体不透明且无分区拼接缝", opaqueSamples > 500 && fadedSamples == 0,
        {{"opaque_samples", opaqueSamples}, {"faded_samples", fadedSamples}, {"minimum_alpha", 248}});
    for (const auto &size : QList<QSize>{{800, 620}, {1024, 700}, {1440, 940}, {1920, 1080}}) {
        archive.setFixedSize(size);
        archive.layoutControls();
        waitFor(40);
        companion->pause();
        companion->target_ = Companion::Awake;
        companion->weights_ = {{1, 0, 0, 0}};
        const auto line = archive.fileMeta_->mapTo(&archive, QPoint());
        const auto seat = companion->seatPosition();
        const auto title = QRect(archive.fileNumber_->mapTo(&archive, QPoint()), archive.fileNumber_->size());
        const QRect titleContent(title.topLeft(), QSize(qMin(title.width(), archive.fileNumber_->fontMetrics().horizontalAdvance(archive.fileNumber_->text())), title.height()));
        const auto action = QRect(archive.read_->mapTo(&archive, QPoint()), archive.read_->size());
        const auto painted = QRectF(companion->pos() + companion->seat_, QSizeF(0, 0)).adjusted(
            companion->sourceExtent_.left() * companion->scale_, companion->sourceExtent_.top() * companion->scale_,
            companion->sourceExtent_.right() * companion->scale_, companion->sourceExtent_.bottom() * companion->scale_);
        const bool aligned = std::abs(seat.y() - line.y() - .5) < .01;
        const bool fit = archive.rect().contains(companion->geometry()) && !painted.intersects(titleContent) && !painted.intersects(action) &&
            painted.height() >= 90 && painted.height() <= 115;
        const auto suffix = QString("%1x%2").arg(size.width()).arg(size.height());
        record("角色分隔线锚点与文字避让 " + suffix, aligned && fit && companion->isVisible(),
            {{"seat_y", seat.y()}, {"line_y", line.y() + .5}, {"visual_height", painted.height()}, {"dpr", archive.devicePixelRatioF()},
             {"inside", archive.rect().contains(companion->geometry())}, {"title_overlap", painted.intersects(titleContent)},
             {"action_overlap", painted.intersects(action)}});
        companion->update(); waitFor(30);
        archive.grab().save(directory + "/companion-home-" + suffix + ".png");
    }
    archive.setFixedSize(1440, 940); archive.layoutControls();
    companion->pause();
    const auto seat = companion->seatPosition();
    bool fixed = true;
    const int savedClip = companion->clip_; companion->clip_ = -1;
    for (int pose = 0; pose < 4; ++pose) {
        companion->weights_.fill(0); companion->weights_[pose] = 1;
        companion->target_ = Companion::Pose(pose);
        companion->update(); waitFor(30);
        fixed &= companion->seatPosition() == seat;
        archive.grab().save(directory + QString("/companion-pose-%1.png").arg(pose));
    }
    companion->clip_ = savedClip; companion->clipClock_.restart();
    record("睁眼闭眼招手打瞌睡逐帧保持同一座位", fixed);
    record("角色鼠标穿透且底层标签可接收无按键悬停", companion->testAttribute(Qt::WA_TransparentForMouseEvents) &&
        companion->focusPolicy() == Qt::NoFocus && !qobject_cast<QOpenGLWidget *>(companion) && archive.inspector_->hasMouseTracking() &&
        archive.fileNumber_->hasMouseTracking() && archive.fileMeta_->hasMouseTracking());
    companion->target_ = Companion::Awake; companion->weights_ = {{1, 0, 0, 0}};
    companion->pause(); waitFor(60);
    companion->look_ = {}; companion->lookTarget_ = {.8, -.5};
    const auto beforeMotion = companion->grab().toImage();
    companion->paintTimes_.clear(); companion->paintCosts_.clear(); companion->profileClock_.start(); companion->profiling_ = true;
    const auto activeGLStart = archive.paintedFrames;
    companion->activity_.restart(); companion->startFrames();
    waitFor(2000);
    companion->pause(); companion->profiling_ = false;
    const auto times = companion->paintTimes_;
    auto costs = companion->paintCosts_;
    QVector<double> intervals;
    for (int index = 1; index < times.size(); ++index) intervals.append(times[index] - times[index - 1]);
    std::sort(intervals.begin(), intervals.end()); std::sort(costs.begin(), costs.end());
    const double fps = times.size() > 1 ? (times.size() - 1) * 1000. / (times.last() - times.first()) : 0;
    const double intervalP95 = intervals.isEmpty() ? 1000 : intervals[qMin(int(intervals.size()) - 1, int(intervals.size() * .95))];
    const double paintP95 = costs.isEmpty() ? 1000 : costs[qMin(int(costs.size()) - 1, int(costs.size() * .95))];
    record("活动角色实际达到高帧率且档案海不随角色全刷", fps >= 60 && intervalP95 < 24 && paintP95 < 8 && archive.paintedFrames - activeGLStart <= 3,
        {{"fps", fps}, {"frame_interval_p95_ms", intervalP95}, {"widget_paint_p95_ms", paintP95},
         {"widget_frames", times.size()}, {"archive_gl_frames", double(archive.paintedFrames - activeGLStart)},
         {"timer_interval_ms", companion->framesTimer_.interval()}, {"screen_refresh_hz", archive.screen()->refreshRate()}});
    const auto afterMotion = companion->grab().toImage();
    record("连续呼吸头部视线与晃腿确实改变像素并固定坐姿", beforeMotion != afterMotion && companion->look_.x() > .7 &&
        companion->look_.y() < -.4 && companion->seatPosition() == seat);
    companion->paintTimes_.clear(); companion->paintCosts_.clear(); companion->profileClock_.restart(); companion->profiling_ = true;
    const auto waveGLStart = archive.paintedFrames;
    companion->activity_.restart(); companion->transitionTo(Companion::Wave, 260);
    waitFor(1300);
    companion->pause(); companion->profiling_ = false;
    const auto waveTimes = companion->paintTimes_; auto waveCosts = companion->paintCosts_;
    std::sort(waveCosts.begin(), waveCosts.end());
    const double waveFps = waveTimes.size() > 1 ? (waveTimes.size() - 1) * 1000. / (waveTimes.last() - waveTimes.first()) : 0;
    const double waveP95 = waveCosts.isEmpty() ? 1000 : waveCosts[qMin(int(waveCosts.size()) - 1, int(waveCosts.size() * .95))];
    record("抬手摆手连续原画几何插值保持高帧率且档案海零重绘", waveFps >= 60 && waveP95 < 8 && archive.paintedFrames - waveGLStart <= 3,
        {{"fps", waveFps}, {"widget_paint_p95_ms", waveP95}, {"archive_gl_frames", double(archive.paintedFrames - waveGLStart)}, {"original_frames", companion->clips_[Companion::WaveClip].frames.size()}});
    const int productionIdleDelay = companion->idleDelayMs_;
    // Keep real desktop input out of the idle interval. The next check
    // restores the filter and sends input through the normal wake path.
    qApp->removeEventFilter(companion);
    companion->idleDelayMs_ = 100;
    companion->weights_ = {{1, 0, 0, 0}}; companion->target_ = Companion::Awake;
    companion->clip_ = Companion::IdleClip; companion->reverseClip_ = false; companion->clipClock_.restart();
    companion->activity_.restart(); companion->schedule();
    const int sleepDuration = companion->clips_[Companion::SleepClip].frames.isEmpty() ? 1000 : companion->clips_[Companion::SleepClip].duration;
    waitFor(sleepDuration + 250);
    const bool asleep = companion->weights_[Companion::Sleep] > .999 && !companion->next_.isActive() &&
        !companion->framesTimer_.isActive() && companion->transition_.state() == QAbstractAnimation::Stopped;
    waitFor(40);
    const auto beforeGL = archive.paintedFrames, beforeSprite = companion->paintedFrames_;
    waitFor(400);
    record("无操作渐睡后角色与档案OpenGL均停止重绘", productionIdleDelay == 30000 && asleep &&
        archive.paintedFrames == beforeGL && companion->paintedFrames_ == beforeSprite,
        {{"production_idle_ms", productionIdleDelay}, {"test_idle_ms", companion->idleDelayMs_},
         {"idle_gl_frames", double(archive.paintedFrames - beforeGL)}, {"idle_sprite_frames", double(companion->paintedFrames_ - beforeSprite)}});
    qApp->installEventFilter(companion);
    QKeyEvent activity(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
    QApplication::sendEvent(&archive, &activity);
    waitFor(100);
    record("新操作通过闭眼抬头阶段渐醒", companion->waking_ && companion->weights_[Companion::Sleep] > 0 &&
        companion->transition_.state() == QAbstractAnimation::Running);
    companion->idleDelayMs_ = productionIdleDelay;
    waitFor(sleepDuration + 850);
    record("渐醒完整到达睁眼姿态", companion->weights_[Companion::Awake] > .999 && !companion->waking_);
    companion->transitionTo(Companion::Wave, 260);
    waitFor(80);
    record("招手使用短时柔和过渡且座位不动", companion->weights_[Companion::Wave] > 0 && companion->weights_[Companion::Wave] < 1 && companion->seatPosition() == seat);
    companion->setSceneActive(false); companion->hide();
    waitFor(40);
    const auto hiddenFrames = companion->paintedFrames_;
    waitFor(120);
    record("隐藏角色立即停止全部动画与计时器", !companion->next_.isActive() &&
        !companion->framesTimer_.isActive() && companion->transition_.state() == QAbstractAnimation::Stopped && companion->paintedFrames_ == hiddenFrames);
    archive.layoutCompanion();
    auto script = archive.store_.save(project["id"].toString(), project["revision"].toInt(), {{"source", "验证档案详情隐藏角色。"}}, "隔离角色详情验证");
    archive.setProjects(archive.store_.projects(), script); archive.showRecord(); waitFor(30);
    record("档案详情暂停并隐藏角色", !companion->isVisible() && !companion->next_.isActive() && companion->transition_.state() == QAbstractAnimation::Stopped);
    archive.closeRecord(); archive.beginEntrance(); waitFor(30);
    record("登录场景暂停并隐藏角色", !companion->isVisible() && !companion->next_.isActive() && companion->transition_.state() == QAbstractAnimation::Stopped);
    archive.enterHome(); waitFor(850);
    record("登录入场镜头完成后角色恢复原分隔线位置", companion->isVisible() && !archive.entranceLocked() &&
        std::abs(companion->seatPosition().y() - archive.fileMeta_->mapTo(&archive, QPoint()).y() - .5) < .01);
    const auto previewProject = archive.store_.create("Claude连续原画预览");
    archive.setProjects(archive.store_.projects(), previewProject); archive.moveCamera(0, 0, false); archive.layoutControls();
    waitFor(40);
    const QRect capture = archive.inspector_->geometry().adjusted(-10, -30, 10, 15);
    companion->hide(); waitFor(20);
    const auto background = archive.grab(capture).toImage();
    companion->show(); companion->target_ = Companion::Awake; companion->weights_ = {{1, 0, 0, 0}};
    companion->clip_ = Companion::IdleClip; companion->reverseClip_ = false; companion->clipClock_.restart(); companion->activity_.restart();
    companion->startFrames(); companion->schedule();
    const auto previewPath = directory + "/claude-companion-preview.mp4";
    const QSize videoSize((background.width() + 1) / 2 * 2, (background.height() + 1) / 2 * 2);
    QProcess encoder;
    encoder.setProgram(QCoreApplication::applicationDirPath() + "/tools/ffmpeg.exe");
    encoder.setArguments({"-y", "-loglevel", "error", "-f", "rawvideo", "-pixel_format", "bgra", "-video_size",
        QString("%1x%2").arg(videoSize.width()).arg(videoSize.height()), "-framerate", "60", "-i", "pipe:0", "-an",
        "-c:v", "libopenh264", "-b:v", "8M", "-pix_fmt", "yuv420p", "-movflags", "+faststart", previewPath});
    encoder.start();
    bool encoded = encoder.waitForStarted(5000);
    if (encoded) {
        QElapsedTimer recording; recording.start();
        for (int frame = 0; frame < 480; ++frame) {
            if (frame == 108) companion->transitionTo(Companion::Wave, 260);
            if (frame == 216) companion->transitionTo(Companion::Sleep, 1000);
            if (frame == 336) { companion->activity_.restart(); companion->waking_ = true; companion->transitionTo(Companion::Blink, 500); }
            QImage image(videoSize, QImage::Format_ARGB32_Premultiplied); image.setDevicePixelRatio(background.devicePixelRatio()); image.fill(QColor("#eee7d8"));
            QPainter videoPainter(&image); videoPainter.drawImage(QPoint(), background);
            companion->render(&videoPainter, companion->pos() - capture.topLeft(), QRegion(), QWidget::DrawChildren);
            videoPainter.end();
            if (encoder.write(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes()) != image.sizeInBytes()) { encoded = false; break; }
            if (encoder.bytesToWrite() > 4 * 1024 * 1024 && !encoder.waitForBytesWritten(5000)) { encoded = false; break; }
            const int delay = qRound((frame + 1) * 1000. / 60) - int(recording.elapsed());
            if (delay > 0) waitFor(delay);
        }
        encoder.closeWriteChannel();
        encoded &= encoder.waitForFinished(15000) && encoder.exitStatus() == QProcess::NormalExit && encoder.exitCode() == 0;
    }
    if (encoder.state() != QProcess::NotRunning) { encoder.kill(); encoder.waitForFinished(2000); }
    record("原生实际渲染生成8秒连续动作局部UI预览", encoded && QFileInfo(previewPath).size() > 0,
        {{"preview", previewPath}, {"duration_seconds", 8}, {"video_fps", 60}, {"original_frames", originalFrames},
         {"encoder_error", encoder.errorString()}, {"encoder_stderr", QString::fromUtf8(encoder.readAllStandardError()).left(2000)},
         {"capture", "native widget render over a cached actual archive card background"}});
    writeBytes(directory + "/companion-tests.json", json(Object{{"checks", checks}, {"paid_generation", false}}, true));
    return checks;
}
