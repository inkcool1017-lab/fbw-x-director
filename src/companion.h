#pragma once
#include "store.h"
#include <QtWidgets>
#include <array>

class Archive;

class Companion final : public QWidget {
  public:
    explicit Companion(QWidget *parent);
    ~Companion() override;
    void placeOnLine(const QPointF &seat, int visualHeight);
    void setSceneActive(bool active);
    QPointF seatPosition() const { return pos() + seat_; }

  protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    friend Array companionTests(Archive &, const QString &);
    enum Pose { Awake, Blink, Wave, Sleep };
    struct Frame { QImage image; QRect bounds; QPointF seat, hand; double normalization = 1; bool completePose = false; };
    struct Clip { QVector<Frame> frames; QVector<int> times; int duration = 0; };
    std::array<Frame, 4> frames_;
    std::array<Clip, 3> clips_;
    enum ClipKind { IdleClip, WaveClip, SleepClip };
    int clip_ = -1;
    bool reverseClip_ = false;
    QElapsedTimer clipClock_;
    QImage blendCanvas_, nextCanvas_;
    std::array<double, 4> weights_{{1, 0, 0, 0}}, from_{{1, 0, 0, 0}};
    QRectF sourceExtent_;
    QPointF seat_;
    double scale_ = 1, nod_ = 0;
    Pose target_ = Awake;
    QVariantAnimation transition_;
    QTimer next_, framesTimer_;
    QElapsedTimer activity_, greeting_, frameClock_, profileClock_;
    QPointF look_, lookTarget_;
    double phase_ = 0;
    bool profiling_ = false;
    QVector<double> paintTimes_, paintCosts_;
    int idleDelayMs_ = 30000;
    bool active_ = false, hovering_ = false, waking_ = false;
    quint64 paintedFrames_ = 0;
    void transitionTo(Pose pose, int duration);
    void advance();
    void schedule();
    void resume();
    void pause();
    void startFrames();
    void loadClip(ClipKind kind, const QString &resource, const std::array<QPointF, 8> &seats,
                  QVector<int> times, int duration);
    void drawFrame(QPainter &painter, const Frame &frame, double opacity, bool articulatedHand, QPointF handShift = {});
};

Array companionTests(Archive &archive, const QString &directory);
