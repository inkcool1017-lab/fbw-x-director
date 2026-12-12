#include "archive.h"
#include <cmath>

namespace {
double smooth(double value, double from, double to) {
    const double t = qBound(0., (value - from) / (to - from), 1.);
    return t * t * t * (t * (t * 6 - 15) + 10);
}
}
QList<QWidget *> Archive::entranceControls() const {
    return {inspector_, left_, right_, navigation_, tools_, chat_, progress_, connection_};
}
bool Archive::entranceLocked() const { return entranceStage_ != EntranceStage::Ready; }
QRect Archive::loginPanelRect() const {
    const int panelWidth = qBound(420, qRound(width() * .34), 480);
    const int panelHeight = qMin(580, height() - 80);
    return {(width() - panelWidth) / 2, (height() - panelHeight) / 2, panelWidth, panelHeight};
}
double Archive::entranceBrand() const {
    if (entranceStage_ == EntranceStage::Login) return 0.;
    if (entranceStage_ == EntranceStage::Entering) return smooth(entranceProgress_, .15, .75);
    return 1.;
}
void Archive::beginEntrance() {
    entranceDeadline_.stop();
    motion_.stop();
    entranceMotion_.stop();
    entranceMotion_.setCurrentTime(0);
    closeRecord();
    entranceVertices_.clear();
    entranceStage_ = EntranceStage::Login;
    entranceProgress_ = 0;
    entranceMotion_.setDuration(720);
    entranceMotion_.setStartValue(0.);
    entranceMotion_.setEndValue(1.);
    entranceMotion_.setEasingCurve(QEasingCurve::Linear);
    applyEntranceProgress(0);
}
void Archive::enterHome() {
    if (entranceStage_ != EntranceStage::Login) return;
    entranceMotion_.stop();
    entranceMotion_.setCurrentTime(0);
    entranceVertices_ = vertices_;
    entranceStage_ = EntranceStage::Entering;
    entranceProgress_ = 0;
    entranceMotion_.setDuration(720);
    entranceMotion_.start();
    entranceDeadline_.start(entranceMotion_.duration() + 50);
    applyEntranceProgress(0);
}
void Archive::applyEntranceProgress(double progress) {
    entranceProgress_ = qBound(0., progress, 1.);
    double loginOpacity = 0;
    if (entranceStage_ == EntranceStage::Login) loginOpacity = 1;
    if (entranceStage_ == EntranceStage::Entering) loginOpacity = 1. - smooth(entranceProgress_, 0, 1.);
    entranceLoginOpacity_ = loginOpacity;
    emit loginReveal(loginPanelRect(), loginOpacity);
    applyEntranceControls();
    if (entranceStage_ != EntranceStage::Entering || vertices_.size() == homeVertexCount_) renderBackground();
    update();
    if (entranceProgress_ < 1) return;
    if (entranceStage_ == EntranceStage::Entering) {
        entranceDeadline_.stop();
        entranceStage_ = EntranceStage::Ready;
        entranceVertices_.clear();
        applyEntranceControls();
        renderBackground();
        emit entranceFinished();
    }
}
void Archive::applyEntranceControls() {
    const auto controls = entranceControls();
    for (int index = 0; index < controls.size(); ++index) {
        auto control = controls[index];
        if (!entrancePositions_.contains(control)) entrancePositions_[control] = control->pos();
        if (entranceStage_ == EntranceStage::Ready) {
            control->move(entrancePositions_[control]);
            control->setGraphicsEffect(nullptr);
            control->show();
            control->setEnabled(true);
            continue;
        }
        const auto delay = .2 + index * .05;
        const auto alpha = entranceStage_ == EntranceStage::Entering
            ? smooth(entranceProgress_, delay, .65 + index * .045) : 0.;
        auto opacity = qobject_cast<QGraphicsOpacityEffect *>(control->graphicsEffect());
        if (!opacity) { opacity = new QGraphicsOpacityEffect(control); control->setGraphicsEffect(opacity); }
        opacity->setOpacity(alpha);
        const auto local = entranceStage_ == EntranceStage::Entering
            ? qBound(0., (entranceProgress_ - delay) / qMin(.3, 1. - delay), 1.) : 0.;
        const auto lift = QEasingCurve(QEasingCurve::OutBack).valueForProgress(local);
        control->move(entrancePositions_[control] + QPoint(0, qRound((1. - lift) * 15)));
        control->setVisible(alpha > .001);
        control->setEnabled(false);
    }
    layoutCompanion();
}
