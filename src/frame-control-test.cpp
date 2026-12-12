#include "frame.h"
#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <cmath>

namespace {
class GlBackdrop final : public QOpenGLWidget, protected QOpenGLFunctions {
  public:
    GlBackdrop() {
        QSurfaceFormat format;
        format.setVersion(2, 0);
        format.setSamples(4);
        format.setSwapInterval(1);
        setFormat(format);
    }
    int phase = 0;
    quint64 frames = 0;
    QString renderer;
  protected:
    void initializeGL() override {
        initializeOpenGLFunctions();
        renderer = QString::fromLatin1(reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    }
    void paintGL() override {
        const int pixelWidth = qRound(width() * devicePixelRatioF());
        const int pixelHeight = qRound(height() * devicePixelRatioF());
        glEnable(GL_SCISSOR_TEST);
        for (int x = 0; x < pixelWidth; x += 17) {
            const auto color = ((x / 17 + phase) % 2) ? QColor("#d9c39c") : QColor("#f3e9d5");
            glScissor(x, 0, qMin(17, pixelWidth - x), pixelHeight);
            glClearColor(color.redF(), color.greenF(), color.blueF(), 1.f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        glDisable(GL_SCISSOR_TEST);
        ++frames;
    }
};
class RasterBackdrop final : public QWidget {
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QLinearGradient gradient(0, 0, width(), height());
        gradient.setColorAt(0, QColor("#b6c2a7"));
        gradient.setColorAt(1, QColor("#ede8da"));
        painter.fillRect(rect(), gradient);
    }
};
void pump() { QApplication::processEvents(QEventLoop::AllEvents, 50); }
bool freshFrame(GlBackdrop *backdrop) {
    const auto before = backdrop->frames;
    backdrop->update();
    QElapsedTimer timer;
    timer.start();
    while (backdrop->frames == before && timer.elapsed() < 2000) {
        pump();
        QThread::msleep(1);
    }
    return backdrop->isValid() && backdrop->frames > before;
}
QImage surface(QWidget *widget, double ratio = 1.) {
    QImage image(qRound(widget->width() * ratio), qRound(widget->height() * ratio), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    widget->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
    return image;
}
QColor at(const QImage &image, const QPoint &point) {
    return image.pixelColor(qBound(0, qFloor(point.x() * image.devicePixelRatioF()), image.width() - 1),
        qBound(0, qFloor(point.y() * image.devicePixelRatioF()), image.height() - 1));
}
bool matchesBackdrop(const QImage &baseline, const QImage &composed, const QPoint &origin) {
    if (baseline.size() != composed.size() || baseline.isNull()) return false;
    const QList<QPoint> samples{{3, 3}, {23, 3}, {43, 3}, {3, 16}, {43, 16}, {3, 28}, {23, 28}, {43, 28}};
    for (int button = 0; button < 3; ++button)
        for (const auto &point : samples)
            if (at(baseline, origin + QPoint(button * 46, 0) + point) !=
                    at(composed, origin + QPoint(button * 46, 0) + point)) return false;
    return true;
}
}

void ClientFrame::runWindowControlTests(QWidget *parent, const QString &directory, QJsonArray &checks) {
    auto record = [&](const QString &name, bool passed, const QJsonObject &details = {}) {
        auto check = details;
        check["name"] = name;
        check["passed"] = passed;
        checks.append(check);
    };
    const auto actual = parent->findChild<QWidget *>("windowControls");
    const auto main = qobject_cast<QMainWindow *>(parent);
    const auto actualPages = main ? qobject_cast<QStackedWidget *>(main->centralWidget()) : nullptr;
    record("主窗口三按钮属于当前页面的GPU合成子树", actual && actualPages &&
        actual->parentWidget() == actualPages->currentWidget() && !actual->autoFillBackground() &&
        !actual->testAttribute(Qt::WA_StyledBackground));

    QWidget fixture;
    fixture.setAttribute(Qt::WA_ShowWithoutActivating);
    fixture.setWindowTitle("原生窗口按钮隔离回归");
    fixture.resize(640, 360);
    fixture.setStyleSheet("QWidget{background:#080808;}QPushButton{background:#000000;border:4px solid #000000;}");
    QPalette dark;
    dark.setColor(QPalette::Window, Qt::black);
    dark.setColor(QPalette::Button, Qt::black);
    fixture.setPalette(dark);
    auto layout = new QVBoxLayout(&fixture);
    layout->setContentsMargins(0, 0, 0, 0);
    auto pages = new QStackedWidget;
    layout->addWidget(pages);
    auto gl = new GlBackdrop;
    auto raster = new RasterBackdrop;
    pages->addWidget(gl);
    pages->addWidget(raster);
    auto controls = ClientFrame::createWindowControls(&fixture, pages);
    fixture.show();
    pump();
    auto minimize = controls->findChild<QPushButton *>("windowMinimize");
    auto maximize = controls->findChild<QPushButton *>("windowMaximize");
    auto close = controls->findChild<QPushButton *>("windowClose");
    record("三按钮保留完整点击区域与无焦点框语义", minimize && maximize && close &&
        controls->size() == QSize(138, 32) && minimize->size() == QSize(46, 32) &&
        maximize->focusPolicy() == Qt::NoFocus && close->accessibleName() == "关闭");

    bool glValid = freshFrame(gl);
    bool idleMatches = glValid, changingMatches = glValid;
    QImage original;
    for (int phase = 0; phase < 2 && glValid; ++phase) {
        gl->phase = phase;
        controls->hide();
        glValid = freshFrame(gl);
        const auto baseline = fixture.grab().toImage();
        controls->show();
        controls->raise();
        glValid = glValid && freshFrame(gl);
        const auto composed = fixture.grab().toImage();
        const bool matched = matchesBackdrop(baseline, composed, controls->mapTo(&fixture, QPoint()));
        if (phase == 0) {
            idleMatches = matched;
            original = baseline;
            if (!directory.isEmpty()) composed.save(directory + "/window-controls-gl-backdrop.png");
        } else changingMatches = matched && baseline != original;
    }
    record("深色系统主题下三按钮空白区域呈现真实GL底图", glValid && idleMatches,
        {{"renderer", gl->renderer}, {"device_pixel_ratio", gl->devicePixelRatioF()}});
    record("档案GPU背景变化会直接穿过三按钮而无旧帧缓存", glValid && changingMatches);

    bool dpiValid = true;
    for (const auto ratio : {1., 1.25, 1.5, 2.}) {
        for (auto button : {minimize, maximize, close}) {
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(button, &leave);
            button->setDown(false);
            const auto image = surface(button, ratio);
            QRect ink;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y).alpha() > 0) ink |= QRect(x, y, 1, 1);
            const auto center = QPointF(ink.center()) / ratio;
            dpiValid = dpiValid && at(image, QPoint(3, 3)).alpha() == 0 && !ink.isEmpty() &&
                std::abs(center.x() - 23.) < 1.5 && std::abs(center.y() - 16.) < 1.5 &&
                ink.width() / ratio < 14 && ink.height() / ratio < 14;
        }
    }
    record("100至200百分比缩放下背景透明且矢量图标居中", dpiValid);

    QEnterEvent hover(QPointF(12, 12), QPointF(12, 12), QPointF(12, 12));
    QApplication::sendEvent(minimize, &hover);
    const auto hovered = surface(minimize);
    minimize->setDown(true);
    const auto pressed = surface(minimize);
    minimize->setDown(false);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(minimize, &leave);
    const auto cleared = surface(minimize);
    QApplication::sendEvent(close, &hover);
    const auto closeHovered = surface(close);
    QApplication::sendEvent(close, &leave);
    record("悬停按压只绘制对应按钮状态且离开后恢复透明", at(hovered, QPoint(3, 3)).alpha() == 25 &&
        at(pressed, QPoint(3, 3)).alpha() == 48 && at(cleared, QPoint(3, 3)).alpha() == 0 &&
        at(closeHovered, QPoint(3, 3)) == QColor("#b65240"));

    pages->setCurrentWidget(raster);
    fixture.resize(720, 420);
    pump();
    controls->hide();
    pump();
    const auto rasterBaseline = fixture.grab().toImage();
    controls->show();
    QEvent activation(QEvent::ActivationChange);
    QApplication::sendEvent(&fixture, &activation);
    QEvent dpi(QEvent::DevicePixelRatioChange);
    QApplication::sendEvent(&fixture, &dpi);
    pump();
    record("工作区切换缩放和激活变化后控件跟随当前背景", controls->parentWidget() == raster &&
        controls->pos() == QPoint(raster->width() - 138, 0) &&
        matchesBackdrop(rasterBaseline, fixture.grab().toImage(), controls->mapTo(&fixture, QPoint())));

    maximize->click();
    pump();
    const bool maximized = fixture.isMaximized() && controls->pos() == QPoint(raster->width() - 138, 0);
    maximize->click();
    pump();
    const bool restored = !fixture.isMaximized() && controls->pos() == QPoint(raster->width() - 138, 0);
    minimize->click();
    pump();
    const bool minimized = fixture.isMinimized();
    fixture.showNormal();
    pages->setCurrentWidget(gl);
    pump();
    record("最大化还原最小化后按钮仍挂接正确页面", maximized && restored && minimized &&
        !fixture.isMinimized() && controls->parentWidget() == gl && controls->pos() == QPoint(gl->width() - 138, 0));
    close->click();
    pump();
    record("自绘关闭按钮保留窗口关闭行为", !fixture.isVisible());
}
