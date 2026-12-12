#include "companion.h"
#include <algorithm>
#include <cmath>

namespace {
QRect opaqueBounds(const QImage &image) {
    int left = image.width(), top = image.height(), right = -1, bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(line[x]) >= 96) {
                left = qMin(left, x); top = qMin(top, y);
                right = qMax(right, x); bottom = qMax(bottom, y);
            }
    }
    return right >= left ? QRect(QPoint(left, top), QPoint(right, bottom)) : QRect();
}
}

Companion::Companion(QWidget *parent) : QWidget(parent) {
    setObjectName("claudeCompanion");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::NoFocus);
    const QImage sheet(":/companions/claude.png");
    if (sheet.isNull() || sheet.width() % 2 || sheet.height() % 2)
        throw Failure("Claude角色资源格式无效");
    const QSize cell(sheet.width() / 2, sheet.height() / 2);
    // Supporting palms were measured in the approved four-cell source. Every
    // frame uses the same destination seat, with the feet hanging below it.
    const std::array<QPointF, 4> seats{{{363, 468}, {278, 468}, {365, 462}, {283, 463}}};
    for (int index = 0; index < 4; ++index) {
        auto &frame = frames_[index];
        frame.image = sheet.copy((index % 2) * cell.width(), (index / 2) * cell.height(), cell.width(), cell.height())
            .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        frame.bounds = opaqueBounds(frame.image);
        frame.seat = seats[index];
        if (frame.bounds.isEmpty()) throw Failure("Claude角色帧为空");
        sourceExtent_ = sourceExtent_.united(QRectF(frame.bounds).translated(-frame.seat));
    }
    loadClip(IdleClip, ":/companions/idle.png", {{{221, 321}, {222, 321}, {222, 321}, {222, 321},
        {221, 321}, {222, 321}, {222, 321}, {222, 321}}}, {0, 900, 1500, 1590, 1690, 1800, 2500, 3200}, 4000);
    loadClip(WaveClip, ":/companions/wave.png", {{{222, 329}, {223, 329}, {224, 329}, {223, 329},
        {224, 329}, {224, 329}, {224, 329}, {222, 329}}}, {0, 160, 330, 500, 680, 860, 1060, 1320}, 1500);
    loadClip(SleepClip, ":/companions/sleep.png", {{{225, 325}, {224, 325}, {225, 325}, {225, 325},
        {224, 325}, {225, 325}, {225, 325}, {225, 325}}}, {0, 180, 360, 560, 800, 1100, 1430, 1680}, 1800);
    if (!clips_[IdleClip].frames.isEmpty()) { clip_ = IdleClip; clipClock_.start(); }
    next_.setSingleShot(true);
    connect(&next_, &QTimer::timeout, this, &Companion::advance);
    framesTimer_.setTimerType(Qt::PreciseTimer);
    connect(&framesTimer_, &QTimer::timeout, this, [this] {
        const double elapsed = qMin(50., frameClock_.nsecsElapsed() / 1000000.);
        frameClock_.restart();
        phase_ += elapsed / 1000.;
        const auto desired = activity_.elapsed() < 2500 ? lookTarget_ : QPointF();
        look_ += (desired - look_) * (1 - std::exp(-elapsed / 180.));
        update();
    });
    transition_.setStartValue(0.);
    transition_.setEndValue(1.);
    transition_.setEasingCurve(QEasingCurve::InOutSine);
    connect(&transition_, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const double progress = value.toDouble();
        for (int index = 0; index < 4; ++index)
            weights_[index] = from_[index] * (1 - progress) + (index == target_ ? progress : 0);
        nod_ = .008 * std::sin(progress * 3.141592653589793);
        update();
    });
    connect(&transition_, &QVariantAnimation::finished, this, [this] { nod_ = 0; schedule(); });
    qApp->installEventFilter(this);
    hide();
}
Companion::~Companion() { qApp->removeEventFilter(this); }

void Companion::loadClip(ClipKind kind, const QString &resource, const std::array<QPointF, 8> &seats,
                         QVector<int> times, int duration) {
    const QImage sheet(resource);
    if (sheet.isNull()) return;
    Clip clip; clip.times = std::move(times); clip.duration = duration;
    auto extent = sourceExtent_;
    const std::array<QPointF, 8> waveHands{{{132, 322}, {145, 287}, {148, 252}, {152, 218},
        {137, 220}, {151, 221}, {140, 295}, {134, 322}}};
    double referenceHeight = 0;
    for (int index = 0; index < 8; ++index) {
        const int column = index % 4, row = index / 4;
        const int left = qRound(column * sheet.width() / 4.), top = qRound(row * sheet.height() / 2.);
        const int right = qRound((column + 1) * sheet.width() / 4.), bottom = qRound((row + 1) * sheet.height() / 2.);
        Frame frame;
        frame.completePose = true;
        frame.image = sheet.copy(left, top, right - left, bottom - top).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        frame.bounds = opaqueBounds(frame.image); frame.seat = seats[index];
        if (kind == WaveClip) frame.hand = waveHands[index];
        if (frame.bounds.isEmpty() || !frame.image.rect().contains(frame.seat.toPoint())) return;
        if (!index) referenceHeight = frame.bounds.height();
        frame.normalization = 545. / referenceHeight;
        QTransform normalized; normalized.scale(frame.normalization, frame.normalization);
        extent = extent.united(normalized.mapRect(QRectF(frame.bounds).translated(-frame.seat)));
        clip.frames.append(std::move(frame));
    }
    clips_[kind] = std::move(clip);
    sourceExtent_ = extent;
}

void Companion::placeOnLine(const QPointF &seat, int visualHeight) {
    scale_ = qBound(90, visualHeight, 115) / sourceExtent_.height();
    const auto localSeat = QPointF(4, 4) - sourceExtent_.topLeft() * scale_;
    const QSize size(qCeil(sourceExtent_.width() * scale_) + 8, qCeil(sourceExtent_.height() * scale_) + 8);
    const QPoint position = (seat - localSeat).toPoint();
    const QPointF alignedSeat = seat - position;
    if (geometry() == QRect(position, size) && seat_ == alignedSeat) return;
    seat_ = alignedSeat;
    setGeometry(QRect(position, size));
    update();
}
void Companion::paintEvent(QPaintEvent *) {
    QElapsedTimer cost;
    if (profiling_) { cost.start(); paintTimes_.append(profileClock_.nsecsElapsed() / 1000000.); }
    ++paintedFrames_;
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (clip_ >= 0 && !clips_[clip_].frames.isEmpty()) {
        const auto &clip = clips_[clip_];
        double time = clipClock_.nsecsElapsed() / 1000000.;
        time = clip_ == IdleClip ? std::fmod(time, clip.duration) : qMin(time, double(clip.duration));
        if (reverseClip_) time = clip.duration - time;
        int first = 0;
        while (first + 1 < clip.times.size() && time >= clip.times[first + 1]) ++first;
        const int second = clip_ == IdleClip ? (first + 1) % clip.frames.size() : qMin(first + 1, int(clip.frames.size()) - 1);
        const int end = first + 1 < clip.times.size() ? clip.times[first + 1] : clip.duration;
        double blend = qBound(0., (time - clip.times[first]) / qMax(1, end - clip.times[first]), 1.);
        blend = blend * blend * (3 - 2 * blend);
        if (second == first || blend < .001) drawFrame(painter, clip.frames[first], 1, false);
        else {
            const double dpr = devicePixelRatioF();
            const QSize pixels(qCeil(width() * dpr), qCeil(height() * dpr));
            if (blendCanvas_.size() != pixels || blendCanvas_.devicePixelRatio() != dpr) {
                blendCanvas_ = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
                blendCanvas_.setDevicePixelRatio(dpr);
                nextCanvas_ = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
                nextCanvas_.setDevicePixelRatio(dpr);
            }
            blendCanvas_.fill(Qt::transparent);
            nextCanvas_.fill(Qt::transparent);
            QPainter interpolation(&blendCanvas_); interpolation.setRenderHint(QPainter::SmoothPixmapTransform);
            const auto &a = clip.frames[first], &b = clip.frames[second];
            const auto handA = (a.hand - a.seat) * a.normalization;
            const auto handB = (b.hand - b.seat) * b.normalization;
            const auto hand = handA * (1 - blend) + handB * blend;
            drawFrame(interpolation, a, 1, false, a.hand.isNull() ? QPointF() : (hand - handA) / a.normalization);
            interpolation.end();
            QPainter next(&nextCanvas_); next.setRenderHint(QPainter::SmoothPixmapTransform);
            drawFrame(next, b, 1, false, b.hand.isNull() ? QPointF() : (hand - handB) / b.normalization);
            next.end();
            const int weight = qRound(blend * 256), inverseWeight = 256 - weight;
            for (int y = 0; y < pixels.height(); ++y) {
                auto destination = reinterpret_cast<QRgb *>(blendCanvas_.scanLine(y));
                const auto source = reinterpret_cast<const QRgb *>(nextCanvas_.constScanLine(y));
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto first = destination[x], second = source[x];
                    destination[x] = qRgba((qRed(first) * inverseWeight + qRed(second) * weight + 128) >> 8,
                        (qGreen(first) * inverseWeight + qGreen(second) * weight + 128) >> 8,
                        (qBlue(first) * inverseWeight + qBlue(second) * weight + 128) >> 8,
                        (qAlpha(first) * inverseWeight + qAlpha(second) * weight + 128) >> 8);
                }
            }
            painter.drawImage(QPoint(), blendCanvas_);
        }
    } else {
        const int pose = int(std::distance(weights_.begin(), std::max_element(weights_.begin(), weights_.end())));
        drawFrame(painter, frames_[pose], 1, pose == Wave);
    }
    painter.end();
    if (profiling_) paintCosts_.append(cost.nsecsElapsed() / 1000000.);
}
void Companion::drawFrame(QPainter &painter, const Frame &frame, double opacity, bool articulatedHand, QPointF handShift) {
    if (opacity < .001) return;
    painter.save();
    painter.setOpacity(opacity);
    painter.translate(seat_);
    const bool sleeping = target_ == Sleep && !framesTimer_.isActive();
    const double breathing = sleeping ? 0 : std::sin(phase_ * 1.7);
    painter.scale(scale_ * frame.normalization * (1 + breathing * .006), scale_ * frame.normalization * (1 - nod_ + breathing * .004));
    painter.translate(-frame.seat);
    const double neck = frame.seat.y() - 142 / frame.normalization, knees = frame.seat.y() + 42 / frame.normalization;
    const QRectF head(frame.bounds.left(), frame.bounds.top(), frame.bounds.width(), neck - frame.bounds.top() + 4);
    const QRectF body(frame.bounds.left(), neck, frame.bounds.width(), knees - neck + 3);
    const QRectF hand(423, 292, 62, 75);
    auto drawPart = [&](const QRectF &part, bool excludeHand) {
        painter.save();
        QPainterPath region; region.addRect(part);
        if (excludeHand) { QPainterPath cut; cut.addRect(hand); region = region.subtracted(cut); }
        painter.setClipPath(region);
        const double radius = 80 / frame.normalization;
        const QRectF moving(frame.hand - QPointF(radius, radius), QSizeF(radius * 2, radius * 2));
        if (handShift.manhattanLength() < .01 || !part.intersects(moving)) painter.drawImage(frame.bounds, frame.image, frame.bounds);
        else {
            QPainterPath fixed; fixed.addRect(moving);
            painter.setClipPath(region.subtracted(fixed));
            painter.drawImage(frame.bounds, frame.image, frame.bounds);
            painter.setClipPath(region);
            auto displaced = [&](const QPointF &point) {
                const auto offset = point - frame.hand;
                const double weight = qMax(0., 1 - std::hypot(offset.x(), offset.y()) / radius);
                return point + handShift * weight * weight;
            };
            for (int row = 0; row < 6; ++row) for (int column = 0; column < 6; ++column) {
                const QRectF cell(moving.left() + column * moving.width() / 6, moving.top() + row * moving.height() / 6,
                    moving.width() / 6, moving.height() / 6);
                const QPolygonF source{cell.topLeft(), cell.topRight(), cell.bottomRight(), cell.bottomLeft()};
                QPolygonF destination;
                for (const auto &point : source) destination.append(displaced(point));
                QTransform warp;
                if (!QTransform::quadToQuad(source, destination, warp)) continue;
                painter.save(); painter.setClipRegion(QRegion(destination.toPolygon()), Qt::IntersectClip);
                painter.setTransform(warp, true);
                painter.drawImage(frame.bounds, frame.image, frame.bounds);
                painter.restore();
            }
        }
        painter.restore();
    };
    if (frame.completePose) {
        painter.translate(frame.seat);
        painter.rotate(look_.x() * .55 + weights_[Sleep] * .2);
        painter.translate(-frame.seat);
        drawPart(frame.bounds, false);
        painter.restore();
        return;
    }
    drawPart(body, articulatedHand);
    painter.save();
    const QPointF neckPivot(frame.seat.x(), neck + 2);
    painter.translate(neckPivot);
    painter.rotate(look_.x() * 1.8 + (sleeping ? 0 : std::sin(phase_ * .9) * .65) + weights_[Sleep] * 1.5);
    painter.translate(look_.x() * 3 / frame.normalization, look_.y() * 1.5 / frame.normalization);
    painter.translate(-neckPivot);
    drawPart(head, articulatedHand);
    painter.restore();
    for (int side = 0; side < 2; ++side) {
        painter.save();
        const double split = frame.seat.x();
        const QRectF foot(side ? split : frame.bounds.left(), knees,
            side ? frame.bounds.right() - split + 1 : split - frame.bounds.left(), frame.bounds.bottom() - knees + 1);
        const QPointF knee(split + (side ? 26 : -26) / frame.normalization, knees + 2);
        painter.translate(knee);
        painter.rotate(sleeping ? 0 : std::sin(phase_ * 1.8 + side * 1.1) * (side ? 3.1 : 4.2));
        painter.translate(-knee);
        drawPart(foot, false);
        painter.restore();
    }
    if (articulatedHand) {
        painter.save();
        const QPointF wrist(450, 355);
        painter.translate(wrist);
        painter.rotate(std::sin(phase_ * 8) * 7);
        painter.translate(-wrist);
        drawPart(hand, false);
        painter.restore();
    }
    painter.restore();
}
void Companion::transitionTo(Pose pose, int duration) {
    next_.stop();
    transition_.stop();
    from_ = weights_;
    target_ = pose;
    if (pose == Sleep && !clips_[SleepClip].frames.isEmpty()) {
        clip_ = SleepClip; reverseClip_ = false; clipClock_.restart(); duration = clips_[SleepClip].duration;
    } else if (pose == Blink && waking_ && !clips_[SleepClip].frames.isEmpty()) {
        clip_ = SleepClip; reverseClip_ = true; clipClock_.restart(); duration = clips_[SleepClip].duration;
    } else if (pose == Wave && !clips_[WaveClip].frames.isEmpty()) {
        clip_ = WaveClip; reverseClip_ = false; clipClock_.restart(); duration = clips_[WaveClip].duration;
    } else if (!clips_[IdleClip].frames.isEmpty() && clip_ != IdleClip) {
        clip_ = IdleClip; reverseClip_ = false; clipClock_.restart();
    }
    transition_.setDuration(duration);
    startFrames();
    transition_.start();
}
void Companion::schedule() {
    if (!active_ || !isVisible()) return;
    if (target_ == Sleep) { framesTimer_.stop(); return; }
    if (target_ == Blink) next_.start(waking_ ? 180 : 90);
    else if (target_ == Wave) next_.start(clips_[WaveClip].frames.isEmpty() ? 750 : 1);
    else next_.start(qMin(clips_[IdleClip].frames.isEmpty() ? 4200 : idleDelayMs_, qMax(1, idleDelayMs_ - int(activity_.elapsed()))));
}
void Companion::advance() {
    if (!active_ || !isVisible()) return;
    if (activity_.elapsed() >= idleDelayMs_) {
        waking_ = false;
        transitionTo(Sleep, 1000);
    } else if (target_ == Blink || target_ == Wave) {
        const bool waking = waking_;
        waking_ = false;
        transitionTo(Awake, waking ? 650 : 180);
    } else if (clips_[IdleClip].frames.isEmpty()) transitionTo(Blink, 130);
    else schedule();
}
void Companion::resume() {
    if (!active_ || !isVisible()) return;
    activity_.start();
    if (!greeting_.isValid()) greeting_.start();
    if (target_ != Sleep) startFrames();
    schedule();
}
void Companion::pause() {
    next_.stop();
    transition_.stop();
    framesTimer_.stop();
    weights_.fill(0);
    weights_[target_] = 1;
    nod_ = 0;
}
void Companion::setSceneActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    if (active_) resume();
    else pause();
}
void Companion::startFrames() {
    if (!active_ || !isVisible() || framesTimer_.isActive()) return;
    const double refresh = screen() ? screen()->refreshRate() : 60.;
    framesTimer_.setInterval(qMax(4, qRound(1000. / qBound(60., refresh, 144.))));
    frameClock_.start();
    framesTimer_.start();
}
void Companion::showEvent(QShowEvent *event) { QWidget::showEvent(event); resume(); }
void Companion::hideEvent(QHideEvent *event) { pause(); QWidget::hideEvent(event); }
bool Companion::eventFilter(QObject *object, QEvent *event) {
    if (!active_ || !isVisible()) return false;
    const auto type = event->type();
    if (type != QEvent::MouseMove && type != QEvent::MouseButtonPress && type != QEvent::Wheel && type != QEvent::KeyPress)
        return false;
    const auto widget = qobject_cast<QWidget *>(object);
    if (!widget || widget->window() != window()) return false;
    activity_.restart();
    const auto delta = mapFromGlobal(QCursor::pos()) - rect().center();
    lookTarget_ = QPointF(qBound(-1., delta.x() / 220., 1.), qBound(-1., delta.y() / 180., 1.));
    const bool hovered = QRect(mapToGlobal(QPoint()), size()).contains(QCursor::pos());
    if (!waking_ && (target_ == Sleep || weights_[Sleep] > .01)) {
        waking_ = true;
        transitionTo(Blink, 500);
    } else if (hovered && !hovering_ && !waking_ && greeting_.elapsed() > 5000) {
        greeting_.restart();
        transitionTo(Wave, 260);
    }
    hovering_ = hovered;
    return false;
}
