#include "window.h"
#include "frame.h"
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMenuBar>
#include <QScrollBar>
#include <QTabBar>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

namespace {
enum class ControlKind { Minimize, Maximize, Close };

class CaptionButton final : public QPushButton {
  public:
    CaptionButton(ControlKind kind, QWidget *window, QWidget *parent)
        : QPushButton(parent), kind_(kind), window_(window) {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);
        transparentSurface();
    }
    QSize sizeHint() const override { return QSize(46, 32); }
    QSize minimumSizeHint() const override { return QSize(46, 32); }

  protected:
    bool event(QEvent *event) override {
        const bool result = QPushButton::event(event);
        if (event->type() == QEvent::Polish || event->type() == QEvent::StyleChange ||
                event->type() == QEvent::PaletteChange) transparentSurface();
        return result;
    }
    void enterEvent(QEnterEvent *event) override {
        hovered_ = true;
        QPushButton::enterEvent(event);
        update();
    }
    void leaveEvent(QEvent *event) override {
        hovered_ = false;
        QPushButton::leaveEvent(event);
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (hovered_ || isDown()) {
            const auto background = kind_ == ControlKind::Close
                ? QColor(isDown() ? "#B6353B" : "#E5484D")
                : QColor(255, 255, 255, isDown() ? 32 : 18);
            painter.fillRect(rect(), background);
        }
        QColor ink("#E8E7E3");
        if (kind_ == ControlKind::Close && (hovered_ || isDown())) ink = Qt::white;
        else if (!window_->isActiveWindow()) ink.setAlpha(180);
        if (!isEnabled()) ink.setAlpha(90);
        painter.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        const QPointF center(width() / 2., height() / 2.);
        if (kind_ == ControlKind::Minimize) {
            painter.drawLine(center + QPointF(-5, 0), center + QPointF(5, 0));
        } else if (kind_ == ControlKind::Close) {
            painter.drawLine(center + QPointF(-4.5, -4.5), center + QPointF(4.5, 4.5));
            painter.drawLine(center + QPointF(-4.5, 4.5), center + QPointF(4.5, -4.5));
        } else if (window_->isMaximized()) {
            painter.drawPolyline(QPolygonF{center + QPointF(-2.5, -4.5), center + QPointF(4.5, -4.5),
                center + QPointF(4.5, 2.5), center + QPointF(2.5, 2.5)});
            painter.drawRect(QRectF(center + QPointF(-4.5, -2.5), QSizeF(7, 7)));
        } else {
            painter.drawRect(QRectF(center + QPointF(-4.5, -4.5), QSizeF(9, 9)));
        }
    }

  private:
    ControlKind kind_;
    QWidget *window_;
    bool hovered_ = false;
    void transparentSurface() {
        setFixedSize(46, 32);
        setAutoFillBackground(false);
        setAttribute(Qt::WA_StyledBackground, false);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        setAttribute(Qt::WA_NoSystemBackground);
    }
};

class WindowControls final : public QWidget {
  public:
    WindowControls(QWidget *window, QStackedWidget *pages) : QWidget(pages->currentWidget()), window_(window), pages_(pages) {
        setObjectName("windowControls");
        setFixedSize(138, 32);
        transparentSurface();
        window_->installEventFilter(this);
        connect(pages_, &QStackedWidget::currentChanged, this, [this] { synchronize(); });
        synchronize();
    }
    void synchronize() {
        if (synchronizing_) return;
        QScopedValueRollback<bool> guard(synchronizing_, true);
        auto page = pages_->currentWidget();
        if (!page) { hide(); return; }
        if (page_ != page) {
            if (page_) page_->removeEventFilter(this);
            page_ = page;
            page_->installEventFilter(this);
            // Keep transparent controls inside the active GL widget's overlay
            // subtree so the archive texture supplies their live backdrop.
            setParent(page_);
        }
        move(qMax(0, page_->width() - width()), 0);
        show();
        raise();
        update();
        for (auto button : findChildren<QPushButton *>()) button->update();
    }

  protected:
    bool event(QEvent *event) override {
        const bool result = QWidget::event(event);
        if (event->type() == QEvent::Polish || event->type() == QEvent::StyleChange ||
                event->type() == QEvent::PaletteChange) transparentSurface();
        return result;
    }
    bool eventFilter(QObject *, QEvent *event) override {
        switch (event->type()) {
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::WindowStateChange:
        case QEvent::ActivationChange:
        case QEvent::ScreenChangeInternal:
        case QEvent::DevicePixelRatioChange:
            synchronize();
            break;
        default:
            break;
        }
        return false;
    }

  private:
    QWidget *window_;
    QStackedWidget *pages_;
    QPointer<QWidget> page_;
    bool synchronizing_ = false;
    void transparentSurface() {
        setAutoFillBackground(false);
        setAttribute(Qt::WA_StyledBackground, false);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        setAttribute(Qt::WA_NoSystemBackground);
    }
};
}

QWidget *ClientFrame::createWindowControls(QWidget *window, QStackedWidget *pages) {
    auto controls = new WindowControls(window, pages);
    auto layout = new QHBoxLayout(controls);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto add = [&](ControlKind kind, QString name, QString label, std::function<void()> action) {
        auto button = new CaptionButton(kind, window, controls);
        button->setObjectName(name);
        button->setAccessibleName(label);
        button->setToolTip(label);
        QObject::connect(button, &QPushButton::clicked, window, action);
        layout->addWidget(button);
    };
    add(ControlKind::Minimize, "windowMinimize", "最小化", [window] { window->showMinimized(); });
    add(ControlKind::Maximize, "windowMaximize", "最大化 / 还原",
        [window] { window->isMaximized() ? window->showNormal() : window->showMaximized(); });
    add(ControlKind::Close, "windowClose", "关闭", [window] { window->close(); });
    controls->synchronize();
    return controls;
}

void Window::buildWindowControls() {
    setWindowFlag(Qt::FramelessWindowHint, true);
    windowButtons_ = ClientFrame::createWindowControls(this, root_);
    maximizeButton_ = windowButtons_->findChild<QPushButton *>("windowMaximize");
    auto handle = reinterpret_cast<HWND>(winId());
    auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    SetWindowLongPtrW(handle, GWL_STYLE,
                      style | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    MARGINS margins{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(handle, &margins);
    SetWindowPos(handle, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}
void Window::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    const bool wide = width() >= 1180;
    if (rail_) rail_->setVisible(railVisible_ && width() >= 1280 && stage_ != 4 && stage_ != 7);
    if (railToggle_) railToggle_->setVisible(width() >= 1280);
    if (saveState_) saveState_->setVisible(wide);
    if (runChip_) runChip_->setVisible(stage_ != 5 && width() >= 1120);
    if (connection_) connection_->setVisible(width() >= 1120);
    if (composerStatus_) composerStatus_->setVisible(width() >= 1180);
    if (windowButtons_) static_cast<WindowControls *>(windowButtons_)->synchronize();
    positionStatusToast();
}
void Window::positionStatusToast() {
    if (statusToast_)
        statusToast_->move(qMax(12, (width() - statusToast_->width()) / 2), height() - statusToast_->height() - 20);
}
void Window::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && maximizeButton_)
        maximizeButton_->setText(isMaximized() ? "❐" : "□");
    if (windowButtons_) static_cast<WindowControls *>(windowButtons_)->synchronize();
}
bool Window::nativeEvent(const QByteArray &eventType, void *message, qintptr *result) {
    if (ClientFrame::nativeEvent(this, message, result, 56,
                                 windowButtons_ ? QRect(windowButtons_->mapTo(this, QPoint()), windowButtons_->size()) : QRect(), true))
        return true;
    return QMainWindow::nativeEvent(eventType, message, result);
}
bool ClientFrame::nativeEvent(QWidget *window, void *message, qintptr *result,
                              int captionHeight, const QRect &controls, bool resizable) {
    auto msg = static_cast<MSG *>(message);
    if (msg->message == WM_NCCALCSIZE && msg->wParam) {
        *result = 0;
        return true;
    }
    if (msg->message == WM_GETMINMAXINFO) {
        auto info = reinterpret_cast<MINMAXINFO *>(msg->lParam);
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
            info->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left,
                                   monitor.rcWork.top - monitor.rcMonitor.top};
            info->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left,
                               monitor.rcWork.bottom - monitor.rcWork.top};
            auto ratio = window->devicePixelRatioF();
            auto minimum = window->minimumSize().expandedTo(window->minimumSizeHint());
            info->ptMinTrackSize = {LONG(minimum.width() * ratio), LONG(minimum.height() * ratio)};
            *result = 0;
            return true;
        }
    }
    if (msg->message == WM_NCHITTEST) {
        RECT rect;
        GetWindowRect(msg->hwnd, &rect);
        auto x = GET_X_LPARAM(msg->lParam) - rect.left, y = GET_Y_LPARAM(msg->lParam) - rect.top;
        auto w = rect.right - rect.left, h = rect.bottom - rect.top;
        const auto ratio = window->devicePixelRatioF();
        const QPoint local(qFloor(x / ratio), qFloor(y / ratio));
        if (controls.contains(local))
            return false;
        int border = qRound(6 * ratio);
        if (resizable && !window->isMaximized()) {
            bool left = x < border, right = x >= w - border, top = y < border, bottom = y >= h - border;
            if (top && left)
                *result = HTTOPLEFT;
            else if (top && right)
                *result = HTTOPRIGHT;
            else if (bottom && left)
                *result = HTBOTTOMLEFT;
            else if (bottom && right)
                *result = HTBOTTOMRIGHT;
            else if (left)
                *result = HTLEFT;
            else if (right)
                *result = HTRIGHT;
            else if (top)
                *result = HTTOP;
            else if (bottom)
                *result = HTBOTTOM;
            else
                *result = HTCLIENT;
            if (*result != HTCLIENT)
                return true;
        }
        if (x >= 0 && x < w && y >= 0 && y < qRound(captionHeight * ratio)) {
            // Never intercept clicks/hovers over interactive header controls.
            for (QWidget *hit = window->childAt(local); hit && hit != window; hit = hit->parentWidget()) {
                if (qobject_cast<QAbstractButton *>(hit) || qobject_cast<QComboBox *>(hit) ||
                    qobject_cast<QLineEdit *>(hit) || qobject_cast<QAbstractSpinBox *>(hit) ||
                    qobject_cast<QAbstractSlider *>(hit) || qobject_cast<QTabBar *>(hit) ||
                    qobject_cast<QMenuBar *>(hit) || qobject_cast<QScrollBar *>(hit)) {
                    return false;
                }
            }
            *result = HTCAPTION;
            return true;
        }
    }
    return false;
}
